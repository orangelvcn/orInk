// Derived from the supplied review harness. Run via build.bat review in an isolated folder.
#include "pdf_io.h"
#include <fstream>
#include <iomanip>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <wincodec.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
namespace {
UINT timerPeriod[16]{};
UINT_PTR WINAPI RecordTimer(HWND h,UINT_PTR k,UINT ms,TIMERPROC proc) {
    auto ok=SetTimer(h,k,ms,proc);
    if (ok && k<16) timerPeriod[k]=ms;
    return ok;
}
BOOL WINAPI RecordKill(HWND h,UINT_PTR k) {
    if(k<16) timerPeriod[k]=0;
    return KillTimer(h,k);
}
std::atomic_bool slow{false},inPage{false};
std::atomic_int exported{0};
std::atomic_bool diskFull{false};
bool WriteProbe(const ink::Snapshot& snap,const std::wstring& path,bool exclusive=false) {
    if (diskFull) { SetLastError(ERROR_DISK_FULL); return false; }
    return ink::WriteSnapshot(snap,path,exclusive);
}
int command=2;
bool ExportProbe(ink::Renderer& r,ink::Document& d,const std::wstring& path,
                 std::wstring& err,ink::PngOptions opt={}) {
    if(opt.exclusive && slow) { inPage=true; Sleep(350); }
    bool ok=ink::ExportDocumentToPng(r,d,path,err,opt);
    if(opt.exclusive && ok) ++exported;
    return ok;
}
std::wstring picked;
std::function<void()> onDialog;
BOOL WINAPI PickCurrent(HMENU, UINT,int,int,int,HWND,const RECT*) { return command; }
std::wstring PickName(HWND,size_t) { if (onDialog) onDialog(); return picked; }
}
#define TrackPopupMenu PickCurrent
#define SavePngDialog PickName
#define SetTimer RecordTimer
#define KillTimer RecordKill
#define ExportDocumentToPng ExportProbe
#define WriteSnapshot WriteProbe
#include "test_app.h"
#undef SetTimer
#undef KillTimer
#undef ExportDocumentToPng
#undef WriteSnapshot
namespace ink {
struct RendererProbe {
    static void lose(Renderer& r) { r.m_d3dDevice.Reset(); }
    static uint64_t builds(const Renderer& r) { return r.m_dryBuilds; }
};
}
#undef SavePngDialog
#undef TrackPopupMenu

#define CHECK(...) do { if (!(__VA_ARGS__)) { std::fprintf(stderr, "Precondition failed at %d: %s\n", __LINE__, #__VA_ARGS__); std::exit(2); } } while (0)
namespace ink {
namespace fs=std::filesystem;
struct InkRegression {
    using Action = InkApp::FileAction;
    InkApp a;
    Document& d=a.m_doc;
    Renderer& r=a.m_renderer;
    std::wstring root=GetExeDir()+L"\\";
    int failures=0;
    void test(const char* name,bool ok) {
        std::printf("[%s] %s\n",ok?"PASS":"FAIL",name);
        if (!ok) ++failures;
        std::fflush(stdout);
    }
    std::wstring folder(const wchar_t* name) {
        auto dir=root+name;
        CHECK(CreateDirectoryW(dir.c_str(),nullptr));
        return dir+L"\\";
    }
    static Stroke dot(float x,float y) {
        Stroke s;
        s.samples={{x,y,1.8f}};
        s.UpdateBounds();
        return s;
    }
    static int count(const std::wstring& path) {
        Document copy;
        return ReadDocumentBinary(copy,path) ? int(copy.strokes.size()) : -1;
    }
    void message(UINT m, int x, int y) {
        SendMessageW(a.m_hwnd,m,0,MAKELPARAM(x,y));
    }
    void tap(int x,int y) {message(WM_LBUTTONDOWN,x,y);message(WM_LBUTTONUP,x,y);}
    void fresh(const std::wstring& path) {
        a.ClearSelection();
        a.SelectPreset(0);
        a.m_focusMode=false;
        r.Resize(1280,800,1);
        a.RenderNow();
        a.SwitchToFile(Action::New,path);
        CHECK(a.m_autosavePath==path && d.strokes.empty());
        a.RenderNow();
    }
    void waitPdf() {
        double deadline=NowMs()+20000;
        while(a.m_pdfTask.valid() && NowMs()<deadline) { Sleep(1); a.CompleteImport(); }
        CHECK(!a.m_pdfTask.valid() && !d.pdfPages.empty());
    }
    static HANDLE hold(const std::wstring& path) {
        auto file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                              nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        CHECK(file!=INVALID_HANDLE_VALUE);
        return file;
    }
    void recoverFailed() {
        auto dir=folder(L"failed-copy"), main=dir+L"notes.ink", dest=dir+L"copy.ink", bak=main+L".bak";
        fresh(main);
        tap(751,302); CHECK(a.FlushDocument());
        // Load version 1 and move to a completely different state in version 2.
        a.SwitchToFile(Action::New,dir+L"other.ink");
        a.SwitchToFile(Action::Open,main);
        CHECK(d.strokes.size()==1 && d.strokes[0].samples[0].x==111 && d.strokes[0].samples[0].y==222);
        a.ClearAllStrokes();
        tap(400,310); tap(450,310);
        CHECK(a.FlushDocument() && count(bak)==1 && count(main)==2);
        // Simulate a later session so the original stroke is absent from undo.
        a.SwitchToFile(Action::Open,dir+L"other.ink");
        a.SwitchToFile(Action::Open,main);
        tap(500,310);
        CHECK(d.dirty && d.strokes.size()==3);
        CHECK(SaveDocumentBinary(Document{},dest));
        auto h=hold(dest);
        a.SwitchToFile(Action::Recover,dest);
        CloseHandle(h);
        int found=0;
        for (auto& file:fs::directory_iterator(dir)) {
            Document check;
            if (!ReadDocumentBinary(check,file.path().wstring())) continue;
            for (auto& s:check.strokes) if(s.samples[0].x==111 && s.samples[0].y==222) ++found;
        }
        std::printf("R1 main=2->%d backup=1->%d target=0->%d active=%zu files_with_original_dot=%d\n",
            count(main),count(bak),count(dest),d.strokes.size(),found);
        test("R1 Keep requested version when writing recovered copy fails",found>0);
        const auto pinned=a.m_recoveryCopy;
        CHECK(d.dirty && count(pinned)==1 && count(dest)==0 && count(main)==2 && count(bak)==1);
        a.BeginAutoSave(); a.CompleteSave(true);
        test("R1 Pinned history survives subsequent autosave",count(main)==3 && count(bak)==2 && count(pinned)==1);
        tap(600,310);
        auto held=hold(main);
        auto safe=dir+L"saved-copy.ink";
        a.SwitchToFile(Action::Recover,safe);
        CloseHandle(held);
        test("R1 Current file locked after recovery target commits",
            a.m_autosavePath==main && d.dirty && d.strokes.size()==4 && count(safe)==2 && count(main)==3);
        CHECK(a.FlushDocument() && count(main)==4 && count(safe)==2);
        tap(650,310);
        a.BeginAutoSave();
        CHECK(a.m_saveTask.valid());
        tap(700,310);
        a.SwitchToFile(Action::Recover,dir+L"after-background.ink");
        test("R1 Background save finishes before protected version is chosen",
            count(main)==6 && count(bak)==5 && d.strokes.size()==4 && !a.m_saveTask.valid());
    }
    void fullDisk() {
        auto dir=folder(L"disk-full"),main=dir+L"board.ink",dest=dir+L"copy.ink";
        fresh(main);
        tap(500,300); CHECK(a.FlushDocument());
        tap(520,330); CHECK(a.FlushDocument());
        tap(540,360);
        diskFull=true;
        a.SwitchToFile(Action::Recover,dest);
        a.BeginAutoSave();
        bool blocked=!a.FlushDocument();
        diskFull=false;
        test("R1 Simulated disk full blocks both history rotation and overwriting the target",
            blocked && d.dirty && d.strokes.size()==3 && count(main)==2 &&
            count(PreviousVersion(main))==1 && !fs::exists(dest));
        CHECK(a.FlushDocument());
        test("R1 Save resumes after pinning old history when space returns",
            count(a.m_recoveryCopy)==1 && count(main)==3 && count(PreviousVersion(main))==2);
    }
    void lockedBackup() {
        auto dir=folder(L"locked-backup"), main=dir+L"notes.ink", dest=dir+L"copy.ink", bak=main+L".bak";
        fresh(main);
        tap(320,310); CHECK(a.FlushDocument());
        tap(350,310); CHECK(a.FlushDocument() && count(bak)==1 && count(main)==2);
        auto h=hold(bak);
        tap(380,310);
        bool saved=a.FlushDocument();
        CloseHandle(h);
        int prev=count(PreviousVersion(main));
        fresh(dir+L"other.ink");
        tap(500,360); CHECK(a.FlushDocument());
        auto other=dir+L"other.ink";
        auto heldOther=hold(other+L".bak");
        tap(510,360); CHECK(a.FlushDocument());
        CloseHandle(heldOther);
        CHECK(count(PreviousVersion(other))==1);
        a.SwitchToFile(Action::Open,main);
        CHECK(d.strokes.size()==3 && count(PreviousVersion(main))==2);
        a.SwitchToFile(Action::Recover,dest);
        std::printf("R2 saved=%d main=%d backup=%d fallback=%d Recover=%d expected=2\n",
            int(saved),count(main),count(bak),prev,count(dest));
        test("R2 Reopen two documents with locked backups; restore the correct previous version",saved && count(dest)==2 && prev==2);
    }
    void dirtyRecover() {
        auto dir=folder(L"recover"),main=dir+L"book.ink",dest=dir+L"result.ink";
        fresh(main);
        tap(210,305); a.SwitchToFile(Action::Recover,dir+L"first.ink");
        std::printf("T2 no .bak: recovery_output=%d current_dirty=%d\n",count(dir+L"first.ink"),int(d.dirty));
        CHECK(a.m_autosavePath==main && d.dirty && !fs::exists(dir+L"first.ink"));
        a.SwitchToFile(Action::LastSaved,dir+L"saved.ink");
        CHECK(count(dir+L"saved.ink")==0 && count(main)==1);
        a.SwitchToFile(Action::Open,main);
        CHECK(a.FlushDocument());
        tap(250,305); CHECK(a.FlushDocument());
        tap(300,305);
        CHECK(count(main)==2 && count(main+L".bak")==1 && d.strokes.size()==3 && d.dirty);
        a.SwitchToFile(Action::Recover,dest);
        std::printf("T2 dirty=3 before(main=2,bak=1) after(main=%d,bak=%d,recover=%d)\n",count(main),count(main+L".bak"),count(dest));
        test("T2 Last saved and previous backup are distinct",count(dest)==1 && count(main)==3 && count(main+L".bak")==2);
    }
    void noopColor() {
        fresh(folder(L"color")+L"notes.ink");
        tap(310,300); tap(610,300);
        a.Undo();
        CHECK(d.redoStack.size()==1 && a.FlushDocument());
        a.SelectTool(ToolKind::Lasso);
        message(WM_LBUTTONDOWN,270,260); message(WM_MOUSEMOVE,350,260);
        message(WM_MOUSEMOVE,350,340); message(WM_MOUSEMOVE,270,340); message(WM_LBUTTONUP,270,260);
        CHECK(a.m_selected.size()==1 && d.strokes[0].argb==kPresets[0].argb);
        auto bytes=CaptureDocument(d);
        auto before=d.undoStack.size();
        a.SelectPreset(0);
        std::printf("R3 bytes_unchanged=%d dirty=%d undo=%zu->%zu redo=1->%zu\n",
            int(bytes==CaptureDocument(d)),int(d.dirty),before,d.undoStack.size(),d.redoStack.size());
        a.Redo();
        test("R3 Same-color action preserves redo",d.strokes.size()==2);
    }
    // Generated fixture adapted from InkStudio tests/audit.cpp.
    static void CreateLecture(const std::wstring& path, bool swap=false, int count=400) {
        std::ofstream file(path, std::ios::binary);
        file << "%PDF-1.4\n";
        std::vector<std::streamoff> offsets;
        auto obj = [&](std::string s) {
            offsets.push_back(file.tellp());
            file << offsets.size() << " 0 obj\n" << s << "\nendobj\n";
        };
        obj("<< /Type /Catalog /Pages 2 0 R >>");
        std::string pages;
        for (int i=0; i<count; ++i) pages += std::to_string(i+3) + " 0 R ";
        obj("<< /Type /Pages /Count "+std::to_string(count)+" /Kids ["+pages+"] >>");
        for (int i=0; i<count; ++i)
            obj("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << >> /Contents "+
                 std::to_string(count+3+(i+int(swap))%2)+" 0 R >>");
        for (std::string c : {"1 0 0","0 0 1"}) {
            auto data = c + " rg 210 310 170 220 re f\n";
            obj("<< /Length "+std::to_string(data.size())+" >>\nstream\n"+data+"endstream");
        }
        auto end=file.tellp();
        file<<"xref\n0 "<<offsets.size()+1<<"\n0000000000 65535 f \n";
        for (auto at : offsets) file<<std::setfill('0')<<std::setw(10)<<at<<" 00000 n \n";
        file<<"trailer\n<< /Size "<<offsets.size()+1<<" /Root 1 0 R >>\nstartxref\n"<<end<<"\n%%EOF\n";
        file.close();
        CHECK(file);
    }
    static std::vector<unsigned char> pixels(const std::wstring& path) {
        ComPtr<IWICImagingFactory> fac;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> fmt;
        CHECK(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&fac))));
        CHECK(SUCCEEDED(fac->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder)));
        CHECK(SUCCEEDED(decoder->GetFrame(0,&frame)));
        CHECK(SUCCEEDED(fac->CreateFormatConverter(&fmt)));
        CHECK(SUCCEEDED(fmt->Initialize(frame.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)));
        UINT w=0,h=0;
        CHECK(SUCCEEDED(fmt->GetSize(&w,&h)));
        std::vector<unsigned char> data(size_t(w)*h*4);
        CHECK(SUCCEEDED(fmt->CopyPixels(nullptr,4*w,UINT(data.size()),data.data())));
        return data;
    }
    char center(const std::wstring& path) {
        auto p=pixels(path);
        CHECK(p.size()==1100*1557*4);
        auto i=4*(778*1100+550);
        return (p[i]>200 && p[i+2]<50)?'R':(p[i]<50 && p[i+2]>200)?'B':'?';
    }
    void pdfCases() {
        auto dir=folder(L"pages"),book=dir+L"first.pdf",other=dir+L"second.pdf";
        CreateLecture(book); CreateLecture(other,true);
        fresh(dir+L"slides.ink");
        a.DoImportPdf(book); waitPdf(); a.RenderNow();
        a.JumpPdfPage(1); a.RenderNow();
        CHECK(a.CurrentPage()==1);
        picked=dir+L"aligned.png";
        a.DoExportPng(true);
        auto before=center(picked);
        CHECK(before=='B');
        message(WM_MBUTTONDOWN,500,400);
        message(WM_MOUSEMOVE,500,401);
        message(WM_MBUTTONUP,500,401);
        a.RenderNow();
        int now=a.CurrentPage()+1;
        float start=d.camY+d.camZ*d.pdfPages[1].y;
        float end=d.camY+d.camZ*(d.pdfPages[0].y+d.pdfPages[0].h);
        picked=dir+L"pan.png"; a.DoExportPng(true);
        auto after=center(picked);
        a.JumpPdfPage(1);
        std::printf("R4 bar_bottom=%.1f page1_bottom=%.1f page2_top=%.1f after_1px=%d PNG=%c->%c next=%d\n",
            r.ToolbarBottom(),end,start,now,before,after,a.CurrentPage()+1);
        test("R4 Current page after one-pixel pan and PageDown",now==2 && after=='B' && a.CurrentPage()==2);
        a.JumpPdfPage(1-a.CurrentPage()); a.RenderNow();
        CHECK(a.CurrentPage()==1);
        message(WM_MBUTTONDOWN,500,400);
        message(WM_MBUTTONUP,500,399);
        CHECK(a.CurrentPage()==1);
        SendMessageW(a.m_hwnd,WM_KEYDOWN,'F',0); a.RenderNow();
        CHECK(a.CurrentPage()==1);
        SendMessageW(a.m_hwnd,WM_KEYDOWN,'F',0); a.RenderNow();
        CHECK(a.CurrentPage()==1);
        a.JumpPdfPage(0);
        r.Resize(540,800,1.5f); a.RenderNow();
        a.JumpPdfPage(1-a.CurrentPage()); a.RenderNow();
        message(WM_MBUTTONDOWN,240,500);
        message(WM_MBUTTONUP,240,501);
        r.Resize(1280,800,1); a.RenderNow();
        std::printf("R4 wrapped 150%% DPI to 100%% after 1px: page=%d\n",a.CurrentPage()+1);
        picked=dir+L"reflow.png"; a.DoExportPng(true);
        test("R4 Keep aligned page across a small pan and toolbar reflow",a.CurrentPage()==1 && center(picked)=='B');
        message(WM_MBUTTONDOWN,500,400);
        message(WM_MBUTTONUP,500,700);
        test("R4 A deliberate pan still reaches the previous page",a.CurrentPage()==0);
        a.JumpPdfPage(1-a.CurrentPage());
        auto warm=pixels(dir+L"aligned.png");
        a.JumpPdfPage(5); a.RenderNow();
        CHECK(!d.pdfPages[1].bitmap);
        a.JumpPdfPage(-5);
        // Export a page before the renderer has filled the cache for it.
        picked=dir+L"cold.png"; a.DoExportPng(true);
        auto cold=pixels(picked);
        CHECK(cold.size()==warm.size());
        size_t diff=0;
        for(size_t i=0;i<warm.size();i+=4) if(memcmp(&warm[i],&cold[i],4)) ++diff;
        std::printf("R5 1x warm_vs_cold changed_pixels=%zu/%zu\n",diff,warm.size()/4);
        test("R5 Export same page identically with or without screen cache",diff==0);
        a.RenderNow();
        a.DoImportPdf(other);
        CHECK(a.m_pdfTask.valid());
        picked=dir+L"replaced.png";
        onDialog=[&]{
            // Reproduce a modal dialog pumping the real timer queue.
            MSG m{};
            double until=NowMs()+5000;
            while(a.m_pdfTask.valid() && NowMs()<until) {
                while(PeekMessageW(&m,a.m_hwnd,WM_TIMER,WM_TIMER,PM_REMOVE)) DispatchMessageW(&m);
                Sleep(1);
            }
            CHECK(!a.m_pdfTask.valid());
        };
        a.DoExportPng(true);
        auto actual=fs::exists(picked)?center(picked):'-';
        std::printf("R6 chose=PDF-A-page2(B) after_dialog=%c new_pdf_loaded=%d\n",actual,int(d.pdfPath==other));
        test("R6 Avoid exporting a different PDF if pending import completes in dialog",actual=='B' || actual=='-');
        a.FitToContent();
        auto t=NowMs();
        a.RenderNow();
        auto duration=NowMs()-t;
        size_t n=0;
        for(auto& p:d.pdfPages) if(p.bitmap) ++n;
        std::printf("P1 fit=%.5f%% rendered_pages=%zu single_RenderNow=%.2fms\n",d.camZ*100,n,duration);
        size_t frames=1;
        while (r.PdfPending() && frames<500) {
            CHECK(a.m_needRender);
            a.m_needRender=false;
            a.RenderNow();
            ++frames;
        }
        size_t total=0;
        uint64_t bytes=0;
        for (auto& page:d.pdfPages) if(page.bitmap) {
            ++total;
            auto size=page.bitmap->GetPixelSize();
            bytes+=4ull*size.width*size.height;
        }
        std::printf("P1 full overview=%zu pages, %zu frames, %.1f ms, %.1f MiB\n",total,frames,NowMs()-t,bytes/1048576.);
        test("P1 Overview finishes in slices within page budget",n>0 && n<=12 && total==400 && bytes<=96ull*1024*1024);
        a.JumpPdfPage(1);
        auto shortBook=dir+L"single.pdf";
        CreateLecture(shortBook,false,1);
        a.DoImportPdf(shortBook);
        picked=dir+L"replaced-short.png";
        a.DoExportPng(true);
        onDialog={};
        test("R6 Reject the export if a shorter PDF loads in the dialog",
             d.pdfPath==shortBook && d.pdfPages.size()==1 && !fs::exists(picked));
        auto deep=dir+std::wstring(140,L'd');
        CHECK(CreateDirectoryW(NativePath(deep).c_str(),nullptr));
        deep+=L"\\"+std::wstring(130,L'e');
        CHECK(CreateDirectoryW(NativePath(deep).c_str(),nullptr));
        auto path=deep+L"\\lecture.pdf";
        CHECK(CopyFileW(book.c_str(),NativePath(path).c_str(),TRUE));
        int loaded=0;
        std::thread worker([&]{
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            for (auto& file:{book,path,NativePath(path)}) {
                auto result=ReadPdf(file);
                if (result.path==file && result.pages.size()==400 && result.source) ++loaded;
                long hr=0;
                try { winrt::Windows::Storage::StorageFile::GetFileFromPathAsync(file).get(); }
                catch (const winrt::hresult_error& e) { hr=e.code().value; }
                std::printf("T7 direct length=%zu pages=%zu StorageFile_hresult=0x%08lX\n",file.size(),result.pages.size(),(unsigned long)hr);
            }
            winrt::uninit_apartment();
        });
        worker.join();
        test("T7 Normal, long and extended paths read all 400 pages",loaded==3);
        a.DoImportPdf(path);
        waitPdf();
        std::printf("T7 chars=%zu path_matched=%d\n",path.size(),int(d.pdfPath==path));
        test("T7 Import PDF with a path longer than MAX_PATH",d.pdfPath==path);
    }
    int find(HudAction act,int* x=nullptr,int* y=nullptr) {
        for (int i=0;;++i) { auto* btn=r.GetHudButton(i); if(!btn) break;
            if(btn->action==act) {
                if (x) *x=int((btn->rect.left+btn->rect.right)*.5f);
                if (y) *y=int((btn->rect.top+btn->rect.bottom)*.5f);
                return i;
            }
        }
        return -1;
    }
    void buttons() {
        fresh(folder(L"buttons")+L"notes.ink");
        int x=0,y=0;
        int id=find(HudAction::Undo,&x,&y); CHECK(id>=0);
        a.m_needRender=false;
        message(WM_LBUTTONDOWN,x,y);
        bool press=a.m_needRender;
        a.m_needRender=false;
        message(WM_MOUSEMOVE,430,310);
        bool drag=a.m_needRender;
        int hover=a.m_hoveredBtn;
        message(WM_LBUTTONUP,430,310);
        std::printf("T5 press_redraw=%d out_redraw=%d hovered_outside=%d pressed=%d\n",int(press),int(drag),hover,id);
        test("T5 Refresh press and drag-out states",press && drag && hover!=id);
        CreateLecture(root+L"buttons\\test.pdf");
        a.DoImportPdf(root+L"buttons\\test.pdf"); waitPdf(); a.RenderNow();
        tap(480,320); CHECK(d.strokes.size()==1);
        r.Resize(500,190,1); a.RenderNow();
        int down=find(HudAction::ZoomOut,&x,&y);
        CHECK(down>=0);
        message(WM_LBUTTONDOWN,x,y);
        r.Resize(1280,800,1); a.RenderNow();
        int up=find(HudAction::ClearAll,&x,&y);
        CHECK(up>=0);
        message(WM_LBUTTONUP,x,y);
        std::printf("R7 resized while pressed: zoom-out id=%d clear id=%d stroke_count=1->%zu\n",down,up,d.strokes.size());
        test("R7 Do not activate another action after HUD reflow",d.strokes.size()==1);
        message(WM_LBUTTONDOWN,x,y);
        r.Resize(1280,800,1.5f);
        message(WM_LBUTTONUP,x,y);
        test("R7 Cancel clear on DPI change before first redraw",d.strokes.size()==1);
        r.Resize(1280,800,1); a.RenderNow();
        auto at=d.camX;
        a.SelectTool(ToolKind::Hand);
        a.m_activePointerId=17;
        a.BeginInput(480,320,true,0.7f,true,false,NowMs());
        a.ContinueInput(500,320,0.7f,NowMs()+10.0);
        std::printf("R8 inverted_pen+hand: eraser_cursor=%d erasing=%d panning=%d camera_displacement=%.1f\n",
            int(a.m_hoverEraser),int(a.m_isErasing),int(a.m_isPanning),d.camX-at);
        test("R8 Match inverted-pen cursor to action while using hand tool",a.m_hoverEraser && a.m_isErasing && !a.m_isPanning && d.camX==at && d.strokes.empty());
        a.FinishGesture(true);
    }
    void timersAndDrag() {
        auto dir=folder(L"timers");
        fresh(dir+L"notes.ink");
        tap(300,350);
        a.SelectTool(ToolKind::Eraser);
        message(WM_LBUTTONDOWN,750,450); a.BeginAutoSave();
        message(WM_LBUTTONUP,750,450);
        a.BeginAutoSave();
        CHECK(a.m_saveTask.valid());
        std::printf("T3a autosave period at write start after empty erase=%u ms\n",timerPeriod[kTimerAutoSave]);
        test("T3a End fast timer when launching save after erasing",timerPeriod[kTimerAutoSave]==0 && timerPeriod[kTimerCheckpoint]==0);
        a.CompleteSave(true);
        a.SelectPreset(0);
        d.strokes.resize(kMaxStrokes,dot(50000,50000));
        d.index.Sync(d.strokes);
        r.MarkDryDirty();
        a.RenderNow();
        CHECK(d.strokes.size()==1000000);
        a.ScheduleAutoSave();
        int n=0;
        do { a.BeginAutoSave(); ++n; } while(!a.m_saveTask.valid() && n<500);
        CHECK(a.m_saveTask.valid());
        auto ms=timerPeriod[kTimerAutoSave];
        a.ScheduleAutoSave();
        std::printf("T3b phases=%d timer_at_write=%u ms next_edit=%u ms\n",n,ms,timerPeriod[kTimerAutoSave]);
        test("T3b End slice timer when launching save",ms==0 && timerPeriod[kTimerAutoSave]==800);
        a.CompleteSave(true); CHECK(a.FlushDocument());
        int x=0,y=0;
        int undo=find(HudAction::Undo,&x,&y);
        CHECK(undo>=0);
        message(WM_LBUTTONDOWN,310,400);
        a.m_needRender=false;
        message(WM_MOUSEMOVE,x,y);
        bool captured=a.HasGesture(), hover=a.m_hoveredBtn==undo;
        std::printf("T8 gesture=%d input=%d hovered_undo=%d redraw=%d\n",int(captured),int(bool(a.m_input)),int(hover),int(a.m_needRender));
        message(WM_LBUTTONUP,x,y);
        test("T8 Ignore hover while rejecting stroke at maximum",captured && !hover && !a.HasGesture() && !a.m_rejected);
        for (auto msg : { WM_KILLFOCUS, WM_KEYDOWN }) {
            message(WM_LBUTTONDOWN,310,400);
            CHECK(a.m_rejected);
            SendMessageW(a.m_hwnd,msg,VK_ESCAPE,0);
            CHECK(!a.HasGesture() && !a.m_rejected && d.strokes.size()==kMaxStrokes);
        }
        a.SelectTool(ToolKind::Lasso);
        a.m_selected.insert(0); a.UpdateSelectionBounds();
        r.MarkDryDirty();
        a.RenderNow();
        auto sample=[&] {
            std::vector<double> times;
            for(int i=0;i<9;++i) {
                if(r.FrameReady()) WaitForSingleObject(r.FrameReady(),150);
                auto start=NowMs();
                a.RenderNow();
                times.push_back(NowMs()-start);
            }
            std::sort(times.begin(),times.end());
            return times[4];
        };
        auto idle=sample();
        message(WM_LBUTTONDOWN,300,350); CHECK(a.m_draggingSel);
        auto builds=RendererProbe::builds(r);
        auto still=sample();
        auto stationary=RendererProbe::builds(r)-builds;
        message(WM_MOUSEMOVE,315,350); a.RenderNow();
        auto moved=RendererProbe::builds(r);
        message(WM_MOUSEMOVE,315,350); a.RenderNow();
        test("T4 Stable drag reuses cache, movement rebuilds once",stationary==0 && moved==builds+1 && RendererProbe::builds(r)==moved);
        message(WM_LBUTTONUP,300,350);
        std::printf("T4 1M strokes (1 visible) median_RenderNow_9: idle=%.3f ms stationary_drag=%.3f ms\n",idle,still);
    }
    void loss() {
        fresh(folder(L"device")+L"notes.ink");
        CHECK(r.RestoreDevice(d));
        auto signal=r.FrameReady();
        DWORD first=WAIT_FAILED,second=WAIT_FAILED;
        if(signal) first=WaitForSingleObject(signal,1000);
        RendererProbe::lose(r);
        r.Resize(1500,880,1.5f);
        r.RenderFrame(d,{});
        auto start=NowMs();
        test("T6 Do not wait on a lost swap chain",r.FrameReady()==nullptr);
        if (HANDLE live=r.FrameReady()) second=WaitForSingleObject(live,100);
        auto delta=NowMs()-start;
        CHECK(r.RestoreDevice(d));
        std::printf("T6 requested_dpi=1.5 restored_dpi=%.2f first_wait=%lu wait_skipped=%d (%.2f ms)\n",
            r.DpiScale(),first,int(second==WAIT_FAILED),delta);
        test("T6 Retain new DPI when device is unavailable",r.DpiScale()==1.5f);
    }
    void batch() {
        auto dir=folder(L"batch");
        fresh(dir+L"notes.ink");
        a.DoImportPdf(root+L"pages\\first.pdf");
        waitPdf();
        d.pdfPages.resize(6);
        command=3;
        for(int i=0;i<3;++i) {
            picked=dir+L"round"+std::to_wstring(i)+L".png";
            a.DoExportPng(true);
            CHECK(a.m_exportTask.valid());
            int n=0;
            while(a.m_exportTask.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready && n<150) {
                a.JumpPdfPage(n%6-a.CurrentPage());
                a.RenderNow(); ++n;
            }
            a.m_exportTask.wait();
            a.CompleteBatch();
            std::printf("T1 round=%d UI_page_changes=%d exported_total=%d\n",i+1,n,exported.load());
        }
        int good=0;
        for(int i=0;i<3;++i) for(int j=1;j<=6;++j) {
            auto file=dir+L"round"+std::to_wstring(i)+L"-"+std::to_wstring(j)+L".png";
            if (fs::exists(file) && center(file)==(j%2?'R':'B')) ++good;
        }
        std::printf("T1 correctly colored pages=%d/18\n",good);
        test("T1 Batch runs during foreground page changes",exported==18 && good==18);
        if(good==18) {
            auto warm=pixels(root+L"pages\\aligned.png");
            auto batchImage=pixels(dir+L"round0-2.png");
            size_t diff=0;
            CHECK(warm.size()==batchImage.size());
            for(size_t i=0;i<warm.size();i+=4) if(memcmp(&warm[i],&batchImage[i],4)) ++diff;
            std::printf("R5 single_vs_batch same_page_1x changed_pixels=%zu/%zu\n",diff,warm.size()/4);
            test("R5 Identical single and batch pixels",diff==0);
        }
        picked=dir+L"slow.png";
        slow=true;
        a.DoExportPng(true);
        double until=NowMs()+5000;
        while(!inPage && NowMs()<until) Sleep(1);
        CHECK(inPage);
        auto t=NowMs();
        SendMessageW(a.m_hwnd,WM_CLOSE,0,0);
        std::printf("T1 simulated page delay=350 ms WM_CLOSE=%.1f ms\n",NowMs()-t);
    }
    int run() {
        CHECK(!fs::exists(root+L"autosave.ink") && !fs::exists(root+L"autosave.ink.bak"));
        CHECK(a.Init(GetModuleHandleW(nullptr),SW_HIDE));
        recoverFailed(); fullDisk(); lockedBackup(); dirtyRecover(); noopColor(); buttons(); timersAndDrag(); loss(); pdfCases();
        CHECK(a.FlushDocument());
        batch();
        std::printf("Failed checks: %d\n",failures);
        return failures?1:0;
    }
};
}
int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    BYTE state[256]{};
    CHECK(SetKeyboardState(state));
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    auto instance=std::make_unique<ink::InkRegression>();
    int result=instance->run();
    auto t=ink::NowMs();
    instance.reset();
    double elapsed=ink::NowMs()-t;
    std::printf("T1 destructor=%.1f ms\n",elapsed);
    CHECK(elapsed<300);
    return result;
}
