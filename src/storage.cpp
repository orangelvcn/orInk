#include "storage.h"
#include <fstream>
#include <streambuf>
#include <chrono>
#include <atomic>
#include <commdlg.h>

namespace ink {
namespace {
constexpr size_t kMaxPath = 32767;
bool ValidView(float x, float y, float z, int paper) {
    return std::abs(x) <= 1e11f && std::abs(y) <= 1e11f && std::isfinite(z) &&
        z >= 1e-10f && z <= 100 && paper >= 0 && paper <= 3;
}
bool ValidStroke(const Stroke& s) {
    return !s.samples.empty() && s.samples.size() <= kMaxPoints &&
        std::isfinite(s.baseWidth) && s.baseWidth > 0 && s.baseWidth <= 10000 &&
        s.opacity >= 0 && s.opacity <= 1 &&
        std::all_of(s.samples.begin(), s.samples.end(), [](const InkSample& p) {
            return std::abs(p.x) <= 1e9f && std::abs(p.y) <= 1e9f && p.r > 0 && p.r <= 10000;
        });
}
bool ValidHeader(const Document& doc) {
    return ValidView(doc.camX,doc.camY,doc.camZ,int(doc.paper)) &&
        doc.pdfPath.find(L'\0') == std::wstring::npos &&
        doc.pdfPath.size() <= kMaxPath && doc.strokes.size() <= kMaxStrokes;
}
template<class T> void Append(std::string& bytes, const T& value) {
    bytes.append(reinterpret_cast<const char*>(&value), sizeof(value));
}
void Header(std::string& bytes,const Document& doc, const Pt* committedView, bool extended) {
    // V3 adds one source-height field per page only when V2 would lose precision.
    bool precise=std::any_of(doc.layout.begin(),doc.layout.end(),[](auto& p){return p.NeedsSourceHeight();});
    bytes.assign(precise ? "INKS0003" : extended ? "INKS0002" : "INKS0001",8);
    Append(bytes,committedView ? committedView->x : doc.camX);
    Append(bytes,committedView ? committedView->y : doc.camY);
    Append(bytes,doc.camZ);
    Append(bytes,int32_t(doc.paper));
    Append(bytes,uint32_t(doc.pdfPath.size()));
    bytes.append(reinterpret_cast<const char*>(doc.pdfPath.data()),doc.pdfPath.size()*sizeof(wchar_t));
    Append(bytes,uint32_t(doc.strokes.size()));
    if (extended) {
        Append(bytes,uint32_t(doc.layout.size()));
        for (auto& pg:doc.layout) {
            Append(bytes,pg.x); Append(bytes,pg.y); Append(bytes,pg.w); Append(bytes,pg.h);
            Append(bytes,int32_t(pg.pageIndex)); Append(bytes,uint32_t(pg.gaps.size()));
            if(precise)Append(bytes,pg.OriginalHeight());
            for(auto g:pg.gaps) Append(bytes,g);
        }
    }
}
bool AppendStroke(std::string& bytes,const Stroke& s) {
    if (!ValidStroke(s)) return false;
    Append(bytes,s.argb);
    Append(bytes,s.baseWidth);
    Append(bytes,s.opacity);
    Append(bytes,uint8_t((s.highlighter ? 1u : 0u) | (s.isSharpPoly ? 2u : 0u) |
        (s.teacher?4u:0u) | (s.dashed?8u:0u) | (s.chalk?16u:0u) | (s.image?32u:0u)));
    Append(bytes,uint32_t(s.samples.size()));
    bytes.append(reinterpret_cast<const char*>(s.samples.data()), s.samples.size()*sizeof(InkSample));
    if(s.image) {
        auto& im=*s.image;
        if(s.samples.size()!=4 || !im.w || !im.h || im.w>8192 || im.h>8192 ||
            im.pixels.size()!=4ull*im.w*im.h || im.pixels.size()>kImageBudget) return false;
        Append(bytes,im.w); Append(bytes,im.h);
        bytes.append(reinterpret_cast<const char*>(im.pixels.data()),im.pixels.size());
    }
    return true;
}
}

// Keep display paths unchanged. Win32 file operations use absolute extended paths.
std::wstring NativePath(std::wstring path) {
    if (path.starts_with(L"\\\\?\\") || path.size()<MAX_PATH-12) return path;
    std::replace(path.begin(),path.end(),L'/',L'\\');
    if (path.starts_with(L"\\\\")) return L"\\\\?\\UNC\\" + path.substr(2);
    if (path.size()>=3 && path[1]==L':' && path[2]==L'\\') return L"\\\\?\\" + path;
    return path;
}

static std::wstring Sibling(const std::wstring& path, const wchar_t* prefix, const wchar_t* extension) {
    static std::atomic<unsigned> serial{};
    return path.substr(0,path.find_last_of(L"\\/")+1) + prefix + std::to_wstring(GetCurrentProcessId()) +
        L"-" + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(++serial) + extension;
}

std::wstring RecoveryPath(const std::wstring& path) {
    return Sibling(path,L"recovered-",L".ink");
}

// The first existing slot is authoritative. A locked .bak must never cause
// recovery to silently fall back to an older file. All slots are per document.
constexpr const wchar_t* backupSuffixes[] = { L".bak.pending", L".bak.previous", L".bak" };
std::wstring PreviousVersion(const std::wstring& path) {
    for (auto suffix : backupSuffixes) {
        auto p=path+suffix;
        if (GetFileAttributesW(NativePath(p).c_str())!=INVALID_FILE_ATTRIBUTES) return p;
        auto err=GetLastError();
        if(err!=ERROR_FILE_NOT_FOUND && err!=ERROR_PATH_NOT_FOUND) return p;
    }
    return path+L".bak";
}
bool IsBackupPath(const std::wstring& path) {
    for (auto suffix:backupSuffixes) {
        std::wstring ext=std::wstring(L".ink")+suffix;
        if (path.size()>=ext.size() && !_wcsicmp(path.c_str()+path.size()-ext.size(),ext.c_str())) return true;
    }
    return false;
}

bool DocumentLock::Acquire(const std::wstring& path, HWND owner) {
    auto lock = NativePath(path + L".lock");
    file = CreateFileW(lock.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (GetLastError() == ERROR_SHARING_VIOLATION) {
            HANDLE reader = CreateFileW(lock.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (reader != INVALID_HANDLE_VALUE) {
                HWND window{};
                DWORD size{};
                wchar_t name[64]{};
                if (ReadFile(reader, &window, sizeof(window), &size, nullptr) && size == sizeof(window) &&
                    GetClassNameW(window, name, 64) && wcscmp(name, L"InkStudioMainWnd") == 0) {
                    if (IsIconic(window)) ShowWindowAsync(window, SW_RESTORE);
                    SetForegroundWindow(window);
                }
                CloseHandle(reader);
            }
            SetLastError(ERROR_SHARING_VIOLATION);
        }
        return false;
    }
    DWORD size{};
    WriteFile(file, &owner, sizeof(owner), &size, nullptr);
    return true;
}

std::wstring TemporaryFileName(const std::wstring& path) {
    return NativePath(Sibling(path,L".inkstudio-",L".tmp"));
}

std::wstring ChooseInkFile(HWND owner, bool save) {
    wchar_t buf[32768]{};
    OPENFILENAMEW ofn{sizeof(ofn)};
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = save ? L"InkStudio 板书 (*.ink)\0*.ink\0\0" :
        L"板书和备份 (*.ink, *.ink.bak)\0*.ink;*.ink.bak;*.ink.bak.previous;*.ink.bak.pending\0\0";
    ofn.lpstrFile = buf;
    ofn.lpstrDefExt = L"ink";
    ofn.nMaxFile = ARRAYSIZE(buf);
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn)) {
        if (auto ext = wcsrchr(buf, L'.'); ext && !_wcsicmp(ext, L".ink")) return buf;
        if (!save && IsBackupPath(buf)) return buf;
        MessageBoxW(owner, L"请选择 .ink 格式的板书文件。", L"InkStudio", MB_ICONWARNING);
    }
    return {};
}

std::string CaptureDocument(const Document& doc) try {
    if (!ValidHeader(doc)) return {};
    size_t points = 0;
    std::string bytes;
    bytes.reserve(32+doc.strokes.size()*29);
    Header(bytes,doc,nullptr,!doc.layout.empty() ||
        std::any_of(doc.strokes.begin(),doc.strokes.end(),[](const Stroke& s){return s.Extended();}));
    size_t images=0;
    for (auto& s : doc.strokes) {
        if (s.image && (images+=s.image->pixels.size())>kImageBudget) return {};
        points+=s.samples.size();
        if (points>kTotalPoints || !AppendStroke(bytes,s)) return {};
    }
    return bytes;
} catch (const std::bad_alloc&) { return {}; }

std::string Snapshot::Flatten() const {
    size_t size=header.size();
    for (auto& part:parts) size+=part->size();
    std::string bytes;
    bytes.reserve(size);
    bytes.append(header);
    for (auto& part:parts) bytes.append(*part);
    return bytes;
}

CaptureStatus CollectSnapshot(Document& doc, Snapshot& snap, bool timed, const Pt* committedView) try {
    auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(2);
    auto& index=doc.index;
    index.Sync(doc.strokes);
    if (!ValidHeader(doc) || index.points>kTotalPoints) return CaptureStatus::Invalid;
    snap.parts.clear();
    if(index.imageBytes>kImageBudget) return CaptureStatus::Invalid;
    Header(snap.header,doc,committedView,index.extended || !doc.layout.empty());
    snap.parts.reserve(index.blocks.size());
    size_t first=0;
    for (auto& block:index.blocks) {
        size_t end=std::min(first+StrokeIndex::stride,index.count);
        if (!block.bytes) {
            auto bytes=std::make_shared<std::string>();
            bytes->reserve(17*(end-first)+sizeof(InkSample)*block.points);
            for (size_t i=first;i<end;++i)
                if (!AppendStroke(*bytes,doc.strokes[i])) return CaptureStatus::Invalid;
            block.bytes=std::move(bytes);
            if (timed && end<index.count && std::chrono::steady_clock::now()>=deadline)
                return CaptureStatus::Continue;
        }
        snap.parts.push_back(block.bytes);
        first=end;
    }
    return CaptureStatus::Ready;
} catch (const std::bad_alloc&) { return CaptureStatus::Invalid; }

bool SaveDocumentBinary(const Document& doc, const std::wstring& filePath) {
    return WriteSnapshot({CaptureDocument(doc),{}},filePath);
}

bool WriteSnapshot(const Snapshot& snapshot,const std::wstring& filePath,bool exclusive) try {
    if (snapshot.header.empty()) return false;
    const auto target=NativePath(filePath);
    const auto pending=NativePath(filePath+backupSuffixes[0]);
    const auto previous=NativePath(filePath+backupSuffixes[1]);
    const auto backup=NativePath(filePath+backupSuffixes[2]);
    const auto tmpPath=TemporaryFileName(filePath);
    bool exists=GetFileAttributesW(target.c_str())!=INVALID_FILE_ATTRIBUTES;
    if ((!exists && GetLastError()!=ERROR_FILE_NOT_FOUND) || (exclusive && exists)) return false;
    auto chunks=[&](auto visit) {
        if (!visit(snapshot.header)) return false;
        for (const auto& part:snapshot.parts) if (!visit(*part)) return false;
        return true;
    };
    if (exists) {
        std::ifstream old(target,std::ios::binary | std::ios::ate);
        if (!old) return false;
        size_t size=snapshot.header.size();
        for (auto& part:snapshot.parts) size+=part->size();
        if (old.tellg()==std::streamoff(size)) {
            old.seekg(0);
            char block[16384];
            bool identical=chunks([&](const std::string& bytes){
                for (size_t pos=0;pos<bytes.size();) {
                    size_t n=std::min(sizeof(block),bytes.size()-pos);
                    if (!old.read(block,n) || memcmp(block,bytes.data()+pos,n)) return false;
                    pos+=n;
                }
                return true;
            });
            if (!old) return false;
            if (identical) return true;
        }
    }
    HANDLE file=CreateFileW(tmpPath.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (file==INVALID_HANDLE_VALUE) return false;
    bool ok=chunks([&](const std::string& bytes) {
        DWORD written=0;
        return WriteFile(file,bytes.data(),DWORD(bytes.size()),&written,nullptr) && written==bytes.size();
    }) && FlushFileBuffers(file);
    if (!CloseHandle(file)) ok=false;
    constexpr DWORD flags=MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH;
    if (ok && exists) {
        // Recover an interrupted promotion before reusing the staging slot.
        if (GetFileAttributesW(pending.c_str())!=INVALID_FILE_ATTRIBUTES)
            ok=MoveFileExW(pending.c_str(),previous.c_str(),flags)!=FALSE;
        else ok=GetLastError()==ERROR_FILE_NOT_FOUND;
        if (ok && ReplaceFileW(target.c_str(),tmpPath.c_str(),pending.c_str(),0,nullptr,nullptr)) {
            // Readers can find the prior version even between these two renames.
            if (MoveFileExW(pending.c_str(),previous.c_str(),flags))
                MoveFileExW(previous.c_str(),backup.c_str(),flags);
            return true;
        }
        if (ok && GetFileAttributesW(target.c_str())==INVALID_FILE_ATTRIBUTES && GetLastError()==ERROR_FILE_NOT_FOUND)
            MoveFileExW(pending.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH);
    } else if (ok && MoveFileExW(tmpPath.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(tmpPath.c_str());
    return false;
} catch (const std::bad_alloc&) { return false; }

static bool ReadStream(Document& doc, std::istream& ifs, std::streamoff size) try {
    if (!ifs) return false;

    char magic[8]{};
    ifs.read(magic, 8);
    bool precise=!memcmp(magic,"INKS0003",8);
    bool v2=precise || !memcmp(magic,"INKS0002",8);
    if (!ifs || (!v2 && memcmp(magic, "INKS0001", 8) != 0)) return false;

    float cx = 0, cy = 0, cz = 1;
    int32_t paper = 0;
    ifs.read(reinterpret_cast<char*>(&cx), sizeof(float));
    ifs.read(reinterpret_cast<char*>(&cy), sizeof(float));
    ifs.read(reinterpret_cast<char*>(&cz), sizeof(float));
    ifs.read(reinterpret_cast<char*>(&paper), sizeof(paper));

    uint32_t pdfLen = 0;
    ifs.read(reinterpret_cast<char*>(&pdfLen), sizeof(pdfLen));
    if (!ifs || pdfLen > kMaxPath || !ValidView(cx, cy, cz, paper)) return false;
    std::wstring pdfPath(pdfLen, L'\0');
    if (pdfLen) ifs.read(reinterpret_cast<char*>(pdfPath.data()), pdfLen * sizeof(wchar_t));

    uint32_t scount = 0;
    ifs.read(reinterpret_cast<char*>(&scount), sizeof(scount));
    if (!ifs || scount > kMaxStrokes || pdfPath.find(L'\0') != std::wstring::npos) return false;
    // Reject truncated files before allocating based on the declared stroke count.
    std::streamoff left = size - 32 - std::streamoff(pdfLen)*std::streamoff(sizeof(wchar_t));
    if (left < std::streamoff(scount)*(17+std::streamoff(sizeof(InkSample)))) return false;

    std::vector<PdfPageItem> layout;
    auto take=[&](auto& v) {
        left-=std::streamoff(sizeof(v));
        return left>=0 && bool(ifs.read(reinterpret_cast<char*>(&v),sizeof(v)));
    };
    if(v2) {
        uint32_t n;
        if(!take(n) || n>100000 || left<(precise?28LL:24LL)*n || (n && pdfPath.empty())) return false;
        int next=0;
        size_t gaps=0;
        for(uint32_t i=0;i<n;++i) {
            PdfPageItem pg;
            uint32_t k;
            if(!take(pg.x)||!take(pg.y)||!take(pg.w)||!take(pg.h)||!take(pg.pageIndex)||!take(k)||
               (gaps+=k)>100000 || !(std::abs(pg.x)<=1e9f && std::abs(pg.y)<=1e9f && pg.w>0 &&
               pg.w<=1e7f && pg.h>0 && pg.h<=1e8f) || (pg.pageIndex!=-1 && pg.pageIndex!=next++) ||
               (i && pg.y<layout.back().y+layout.back().h)) return false;
            if(precise && (!take(pg.sourceHeight) || !(pg.sourceHeight>0 && pg.sourceHeight<=pg.h)))return false;
            for(uint32_t j=0;j<k;++j) {
                Gap g;
                if(!take(g) || !(g.y>=0 && g.height>0 && g.height<=pg.h) ||
                   (j && g.y<pg.gaps.back().y)) return false;
                pg.gaps.push_back(g);
            }
            if(precise && float(pg.sourceHeight+pg.GapHeight())!=pg.h)return false;
            if (!(pg.OriginalHeight()>0) || (k && pg.gaps.back().y>pg.OriginalHeight()+.1f)) return false;
            layout.push_back(std::move(pg));
        }
        if (left < std::streamoff(scount)*(17+std::streamoff(sizeof(InkSample)))) return false;
    }
    size_t count=0,images=0;
    std::vector<Stroke> loaded;
    loaded.reserve(scount);
    for (uint32_t i = 0; i < scount; ++i) {
        Stroke s;
        uint8_t flags = 0;
        uint32_t pcount = 0;
        ifs.read(reinterpret_cast<char*>(&s.argb), sizeof(uint32_t));
        ifs.read(reinterpret_cast<char*>(&s.baseWidth), sizeof(float));
        ifs.read(reinterpret_cast<char*>(&s.opacity), sizeof(float));
        ifs.read(reinterpret_cast<char*>(&flags), sizeof(uint8_t));
        ifs.read(reinterpret_cast<char*>(&pcount), sizeof(pcount));
        count += pcount;
        if (!ifs || !pcount || pcount > kMaxPoints || count > kTotalPoints || flags > (v2?63:3)) return false;
        left -= 17+std::streamoff(pcount)*std::streamoff(sizeof(InkSample));
        if (left<0) return false;
        s.highlighter = (flags & 1u) != 0;
        s.isSharpPoly = (flags & 2u) != 0;
        s.samples.resize(pcount);
        if (pcount) ifs.read(reinterpret_cast<char*>(s.samples.data()), pcount * sizeof(InkSample));
        if (!ifs || !ValidStroke(s)) return false;
        s.teacher=(flags&4)!=0; s.dashed=(flags&8)!=0; s.chalk=(flags&16)!=0;
        if(flags&32) {
            auto im=std::make_shared<BoardImage>();
            if(pcount!=4 || !take(im->w) || !take(im->h) || !im->w || !im->h ||
                im->w>8192 || im->h>8192) return false;
            auto len=4ull*im->w*im->h;
            if((images+=len)>kImageBudget || (left-=std::streamoff(len))<0) return false;
            im->pixels.resize(len);
            if(!ifs.read(reinterpret_cast<char*>(im->pixels.data()),len)) return false;
            s.image=std::move(im);
        }
        s.UpdateBounds();
        loaded.push_back(std::move(s));
    }

    if (!ifs || left!=0) return false;
    Document restored;
    restored.camX = cx;
    restored.camY = cy;
    restored.camZ = cz;
    restored.paper = PaperKind(paper);
    restored.strokes = std::move(loaded);
    restored.layout=std::move(layout);
    restored.pdfPath = std::move(pdfPath);
    restored.index.Sync(restored.strokes);
    doc = std::move(restored);
    return true;
} catch (const std::bad_alloc&) {
    return false;
}

bool ReadDocumentBinary(Document& doc, const std::wstring& filePath) {
    std::ifstream file(NativePath(filePath),std::ios::binary | std::ios::ate);
    if (!file) return false;
    auto size=file.tellg();
    file.seekg(0);
    return ReadStream(doc,file,size);
}

// Read immutable blocks directly. No flattened document-sized allocation.
class SnapshotBuffer final : public std::streambuf {
    const Snapshot& snap;
    size_t part=0;
    void view(const std::string& bytes) {
        auto* start=const_cast<char*>(bytes.data());
        setg(start,start,start+bytes.size());
    }
    int_type underflow() override {
        if (part==snap.parts.size()) return traits_type::eof();
        view(*snap.parts[part++]);
        return traits_type::to_int_type(*gptr());
    }
public:
    explicit SnapshotBuffer(const Snapshot& s) : snap(s) { view(snap.header); }
};

bool ReadSnapshot(Document& doc, const Snapshot& snap) {
    SnapshotBuffer buffer(snap);
    std::istream stream(&buffer);
    size_t size=snap.header.size();
    for (auto& part:snap.parts) size+=part->size();
    return ReadStream(doc,stream,std::streamoff(size));
}

} // namespace ink
