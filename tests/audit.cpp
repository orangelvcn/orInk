// Adapted from the supplied InkStudio follow-up audit. Use build.bat audit.
// Test data is synthetic. Each run needs a new folder for the test executable.
#include "../src/pdf_io.h"
#include <fstream>
#include <filesystem>
namespace {
std::wstring auditPng;
int auditChoice=0;
int menuCalls=0, tracks=0;
POINT menuLocation{};
BOOL WINAPI AuditPickMenu(HMENU,UINT,int x,int y,int,HWND,const RECT*) {
    menuLocation={x,y};
    ++menuCalls;
    return auditChoice;
}
BOOL WINAPI AuditTrackMouse(TRACKMOUSEEVENT* request) {
    ++tracks;
    return TrackMouseEvent(request);
}
bool batchPicker=false;
std::wstring AuditPickPng(HWND,size_t pages) {
    batchPicker=pages!=0;
    if(ink::BatchConflict(auditPng,pages))return {};
    return auditPng;
}
// Simulate another writer between the application's batch preflight and installation.
bool AuditExport(ink::Renderer& r,ink::Document& d,const std::wstring& path,
                 std::wstring& error,ink::PngOptions opt={}) {
    if (auditChoice==3 && opt.page==0) {
        auto second=auditPng.substr(0,auditPng.size()-4)+L"-2.png";
        std::ofstream(second,std::ios::binary)<<"other writer";
    }
    return ink::ExportDocumentToPng(r,d,path,error,opt);
}
}
// Stub the two modal choices, count leave tracking calls and inject the second writer.
#define TrackMouseEvent AuditTrackMouse
#define TrackPopupMenu AuditPickMenu
#define SavePngDialog AuditPickPng
#define ExportDocumentToPng AuditExport
#include "test_app.h"
#undef ExportDocumentToPng
#undef SavePngDialog
#undef TrackPopupMenu
#undef TrackMouseEvent
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "Setup failed at line %d: %s\n",__LINE__,#x); std::exit(2); } } while (false)

namespace ink {
struct InkRegression {
    static void CreateLecture(const std::wstring& path) {
        std::ofstream file(path, std::ios::binary);
        file << "%PDF-1.4\n";
        std::vector<std::streamoff> offsets;
        auto obj = [&](std::string s) {
            offsets.push_back(file.tellp());
            file << offsets.size() << " 0 obj\n" << s << "\nendobj\n";
        };
        const int count = 400;
        obj("<< /Type /Catalog /Pages 2 0 R >>");
        std::string pages;
        for (int i=0; i<count; ++i) pages += std::to_string(i+3) + " 0 R ";
        obj("<< /Type /Pages /Count 400 /Kids ["+pages+"] >>");
        for (int i=0; i<count; ++i)
            obj("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << >> /Contents "+
                 std::to_string(count+3+i%2)+" 0 R >>");
        for (std::string c : {"1 0 0","0 0 1"}) {
            auto data = c + " rg 210 310 170 220 re f\n";
            obj("<< /Length "+std::to_string(data.size())+" >>\nstream\n"+data+"endstream");
        }
        auto end=file.tellp();
        file<<"xref\n0 "<<offsets.size()+1<<"\n0000000000 65535 f \n";
        for (auto at : offsets) file<<std::setfill('0')<<std::setw(10)<<at<<" 00000 n \n";
        file<<"trailer\n<< /Size "<<offsets.size()+1<<" /Root 1 0 R >>\nstartxref\n"<<end<<"\n%%EOF\n";
        file.close();
        REQUIRE(file);
    }

    static Stroke Dot(float x, float y) {
        Stroke s;
        s.samples={{x,y,1.8f}};
        s.UpdateBounds();
        return s;
    }
    static void Run() {
        auto dir = GetExeDir()+L"\\";
        REQUIRE(GetFileAttributesW((dir+L"autosave.ink").c_str()) == INVALID_FILE_ATTRIBUTES);
        REQUIRE(GetFileAttributesW((dir+L"autosave.ink.bak").c_str()) == INVALID_FILE_ATTRIBUTES);
        REQUIRE(CreateDirectoryW((dir+L"audit-data").c_str(),nullptr));
        dir += L"audit-data\\";
        InkApp a;
        REQUIRE(a.Init(GetModuleHandleW(nullptr), SW_HIDE));
        auto& d=a.m_doc;
        auto& r=a.m_renderer;
        r.Resize(1280,800,1);
        using Action=InkApp::FileAction;
        a.SwitchToFile(Action::New,dir+L"scratch.ink");
        REQUIRE(a.m_autosavePath==dir+L"scratch.ink");
        a.RenderNow();
        auto mouse=[&](UINT msg,int x,int y){SendMessageW(a.m_hwnd,msg,0,MAKELPARAM(x,y));};
        auto key=[&](WPARAM k){SendMessageW(a.m_hwnd,WM_KEYDOWN,k,0);};
        auto reset=[&] {
            a.CompleteSave(true);
            a.ClearSelection();
            a.MarkSaved();
            d={};
            a.SelectPreset(0);
            r.MarkDryDirty();
        };
        {
            auto path=dir+L"locked.ink";
            Document v;
            auto save=[&](int n) { v.strokes.resize(n,Dot(5,5)); return SaveDocumentBinary(v,path); };
            auto read=[&](const std::wstring& p) {
                Document data;
                REQUIRE(ReadDocumentBinary(data,p));
                return int(data.strokes.size());
            };
            REQUIRE(save(1) && save(2));
            REQUIRE(read(path)==2 && read(path+L".bak")==1);
            HANDLE blocker=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                                       nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            REQUIRE(blocker!=INVALID_HANDLE_VALUE);
            bool result=save(3);
            CloseHandle(blocker);
            REQUIRE(!result && read(path)==2 && read(path+L".bak")==1);
            std::printf("B1 failed save: success=%d, primary 2->%d, backup 1->%d strokes\n",
                        result,read(path),read(path+L".bak"));
        }
        {
            reset();
            auto path=dir+L"limit.ink";
            for(int n : {10000,100000,1000000}) {
                d.strokes.resize(n,Dot(40,500));
                double times[7]{};
                size_t bytes=0;
                for(auto& ms:times) {
                    auto start=NowMs();
                    auto snap=CaptureDocument(d);
                    ms=NowMs()-start;
                    REQUIRE(!snap.empty());
                    bytes=snap.size();
                }
                std::sort(times,times+7);
                Snapshot snapshot;
                REQUIRE(CollectSnapshot(d,snapshot)==CaptureStatus::Ready);
                REQUIRE(snapshot.Flatten()==CaptureDocument(d));
                double start=NowMs();
                for(int i=0;i<30;++i) {
                    Snapshot next;
                    REQUIRE(CollectSnapshot(d,next)==CaptureStatus::Ready);
                }
                double warm=(NowMs()-start)/30;
                a.m_eraseFrom={600,600};
                start=NowMs();
                for(int i=0;i<30;++i) a.EraseAtWorld(601.f+i,600);
                std::printf("Indexed %d dots: cached snapshot %.4f ms; missed sweep %.4f ms\n",n,warm,(NowMs()-start)/30);

                double time=NowMs();
                size_t hits=0;
                for(int i=0;i<30;++i) {
                    float x=float(i)+600;
                    for(auto& s:d.strokes) hits+=HitTestSweep(s,{x,600},{x+1,600},14);
                }
                double sweep=(NowMs()-time)/30;
                std::printf("Perf: %d dots, %zu bytes, snapshot median of 7=%.3f ms, 30 misses avg=%.3f ms/sweep, hits=%zu\n",
                            n,bytes,times[3],sweep,hits);
            }
            mouse(WM_LBUTTONDOWN,440,400);
            mouse(WM_LBUTTONUP,440,400);
            a.BeginAutoSave();
            a.CompleteSave(true);
            bool dirty=d.dirty;
            auto count=d.strokes.size();
            a.SwitchToFile(Action::SaveAs,path);
            bool savedAs=a.m_autosavePath==path;
            a.Undo();
            REQUIRE(count==kMaxStrokes && !dirty && savedAs);
            std::printf("B2 count=%zu, dirty after autosave=%d, Save As succeeded=%d, serializable after undo=%d\n",
                        count,dirty,savedAs,!CaptureDocument(d).empty());
        }
        reset();
        auto pdf=dir+L"lecture.pdf";
        CreateLecture(pdf);
        a.DoImportPdf(pdf);
        double deadline=NowMs()+30000;
        while(a.m_pdfTask.valid() && NowMs()<deadline) { Sleep(1); a.CompleteImport(); }
        REQUIRE(!a.m_pdfTask.valid() && d.pdfPages.size()==400);
        {
            float z=d.camZ,y=d.camY;
            d.camY=0;d.camZ=.055f;
            REQUIRE(PreparePdfPages(r,d,false));
            auto kept=d.pdfPages[1].bitmap;
            d.camZ*=1.14f;
            REQUIRE(kept && PreparePdfPages(r,d,false) && d.pdfPages[1].bitmap.Get()==kept.Get());
            d.camZ=.05f;
            REQUIRE(PreparePdfPages(r,d,false) && d.pdfPages[1].bitmap.Get()!=kept.Get());
            d.camZ=z;d.camY=y;r.MarkDryDirty();
            std::puts("[PASS] PDF overview keeps the same page texture within one zoom tier");
        }
        a.RenderNow();
        {
            key(VK_NEXT);
            a.RenderNow();
            REQUIRE(a.CurrentPage()==1);
            float y=d.camY;
            float bar=r.ToolbarBottom();
            auditChoice=2;
            auditPng=dir+L"before.png";
            a.DoExportPng(true);
            REQUIRE(GetFileAttributesW(auditPng.c_str())!=INVALID_FILE_ATTRIBUTES);
            key('F');
            a.RenderNow();
            int focused=a.CurrentPage();
            REQUIRE(focused==1);
            auditPng=dir+L"after.png";
            a.DoExportPng(true);
            REQUIRE(GetFileAttributesW(auditPng.c_str())!=INVALID_FILE_ATTRIBUTES);
            auditChoice=0;
            std::printf("B3 page 2 -> focus: toolbar %.1f->%.1f, camera Y %.2f->%.2f, selected export page %d\n",
                        bar,r.ToolbarBottom(),y,d.camY,focused+1);
            key(VK_NEXT);
            REQUIRE(a.CurrentPage()==2);
            std::printf("B3 next after focus: page %d, expected 3\n",a.CurrentPage()+1);
            key('F');
            a.RenderNow();
        }
        {
            a.JumpPdfPage(-500);
            for(int expected=2;expected<=400;++expected) {
                key(VK_NEXT);
                int actual=a.CurrentPage()+1;
                if(actual!=expected) {
                    auto y=d.camY;
                    key(VK_NEXT);
                    std::printf("B4 zoom=%.8f, first wrong target=%d, detected=%d, next=%d, same Y=%d\n",
                                d.camZ,expected,actual,a.CurrentPage()+1,d.camY==y);
                    REQUIRE(actual==expected);
                }
                if (expected==400) std::puts("B4 all 400 pages OK");
            }
        }
        {
            // The first two pages are enough to exercise DoExportPng's batch mode.
            d.pdfPages.resize(2);
            auditPng=dir+L"batch.png";
            auditChoice=3;
            std::ofstream(auditPng,std::ios::binary)<<"not an output";
            a.DoExportPng(true);
            REQUIRE(batchPicker && std::filesystem::file_size(auditPng)==13);
            REQUIRE(a.m_exportTask.valid());
            a.m_exportTask.wait();
            a.CompleteBatch();
            REQUIRE(GetFileAttributesW((dir+L"batch-1.png").c_str())!=INVALID_FILE_ATTRIBUTES);
            a.DoExportPng(true);
            REQUIRE(!a.m_exportTask.valid());
            std::puts("B10 prefix.png preserved, existing numbered page rejected before starting a worker");
            auditChoice=0;
            std::ifstream second(dir+L"batch-2.png",std::ios::binary);
            std::string data(std::istreambuf_iterator<char>(second),{});
            REQUIRE(data=="other writer");
            std::printf("B10 new file after preflight: other writer preserved=%d, changed to PNG=%d\n",
                        data=="other writer",data.substr(1,3)=="PNG");
        }
        {
            reset();
            REQUIRE(a.m_mouseButton==0);
            mouse(WM_MBUTTONDOWN,400,400);
            mouse(WM_MOUSEMOVE,560,460);
            key(VK_ESCAPE);
            mouse(WM_MBUTTONUP,560,460);
            REQUIRE(d.camX==0 && d.camY==0 && !d.dirty);
            std::printf("B5 Esc during pan: (0,0)->(%.1f,%.1f) dirty=%d\n",d.camX,d.camY,d.dirty);
            reset();
            d.strokes.push_back(Dot(200,300));
            a.ScheduleAutoSave();
            mouse(WM_MBUTTONDOWN,400,400);
            mouse(WM_MOUSEMOVE,560,460);
            SendMessageW(a.m_hwnd,WM_TIMER,kTimerAutoSave,0);
            a.CompleteSave(true);
            key(VK_ESCAPE);
            Document disk;
            REQUIRE(ReadDocumentBinary(disk,a.m_autosavePath));
            REQUIRE(disk.camX==0 && disk.camY==0);
            std::printf("B5 saved during pan, Esc: disk camera=(%.1f,%.1f)\n",disk.camX,disk.camY);
        }
        {
            reset();
            d.camZ=10;
            d.strokes.push_back(Dot(30,30));
            a.SelectTool(ToolKind::Lasso);
            a.m_selected.insert(0);
            a.UpdateSelectionBounds();
            mouse(WM_LBUTTONDOWN,300,300);
            mouse(WM_MOUSEMOVE,304,300);
            float preview=a.m_dragDx*d.camZ;
            mouse(WM_LBUTTONUP,304,300);
            REQUIRE(std::abs((d.strokes[0].samples[0].x-30)*d.camZ-preview)<.001 && d.undoStack.size()==1);
            std::printf("B6 10x preview=%.1f px, commit=%.1f px, undo steps=%zu\n",preview,
                (d.strokes[0].samples[0].x-30)*d.camZ,d.undoStack.size());
        }
        {
            reset();
            auto bad=dir+L"damaged.ink";
            Document good;
            good.strokes.resize(4,Dot(240,350));
            REQUIRE(SaveDocumentBinary(good,bad+L".bak"));
            std::ofstream(bad,std::ios::binary)<<"INKS0001";
            auto original=a.m_autosavePath;
            a.SwitchToFile(Action::Open,bad);
            bool stayed=original==a.m_autosavePath;
            REQUIRE(!stayed && d.strokes.size()==4 && a.m_autosavePath.starts_with(dir+L"recovered-"));
            Document restored;
            REQUIRE(!ReadDocumentBinary(restored,bad));
            REQUIRE(ReadDocumentBinary(restored,bad+L".bak") && restored.strokes.size()==4);
            std::printf("O1 damaged user file: stayed in old file=%d, Recover chose %zu strokes, damaged file backup has 4\n",
                stayed,d.strokes.size());
        }
        {
            reset();
            a.RenderNow();
            for(int i=0;i<9;++i) {
                a.SelectPreset(i==8 ? 2 : 0);
                int x=i==7 ? 500 : 300;
                mouse(WM_LBUTTONDOWN,x,300);
                mouse(WM_LBUTTONUP,x,300);
            }
            a.SelectTool(ToolKind::Lasso);
            mouse(WM_LBUTTONDOWN,250,250);
            mouse(WM_MOUSEMOVE,350,250);
            mouse(WM_MOUSEMOVE,350,350);
            mouse(WM_MOUSEMOVE,250,350);
            mouse(WM_LBUTTONUP,250,250);
            REQUIRE(a.m_selected.size()==8);
            mouse(WM_LBUTTONDOWN,300,300);
            mouse(WM_MOUSEMOVE,340,300);
            a.RenderNow();
            REQUIRE(a.m_draggingSel);
            mouse(WM_LBUTTONUP,340,300);
            a.RenderNow();
            REQUIRE(d.strokes[8].argb==kPresets[2].argb && d.strokes[8].samples[0].x==340);
            std::puts("B7 ordered move passed, Direct2D pixel check runs in handwriting.cpp");
        }
        {
            reset();
            BYTE previous[256]{}, state[256]{};
            REQUIRE(GetKeyboardState(previous));
            state[VK_CONTROL]=0x80;
            REQUIRE(SetKeyboardState(state));
            auto wheel=[&](int delta) {
                SendMessageW(a.m_hwnd,WM_MOUSEWHEEL,MAKEWPARAM(MK_CONTROL,delta),MAKELPARAM(500,500));
            };
            wheel(120);
            float one=d.camZ;
            reset();
            for(int i=0;i<4;++i) wheel(30);
            float four=d.camZ;
            reset();
            wheel(240);
            float two=d.camZ;
            REQUIRE(SetKeyboardState(previous));
            REQUIRE(std::abs(one-four)<.00001f && std::abs(two-one*one)<.00001f);
            std::printf("B8 Ctrl+wheel: 120=%.5fx, 4x30=%.5fx, 240=%.5fx\n",one,four,two);
        }
        {
            reset();
            if (dir.size()<230) {
                const auto path=dir+std::wstring(248-dir.size()-4,L'x')+L".ink";
                auto bytes=CaptureDocument(d);
                std::ofstream f(path,std::ios::binary);
                f.write(bytes.data(),bytes.size());
                f.close();
                REQUIRE(f);
                a.SwitchToFile(Action::Open,path);
                bool opened=a.m_autosavePath==path;
                mouse(WM_LBUTTONDOWN,340,300);
                mouse(WM_LBUTTONUP,340,300);
                size_t tempLen=TemporaryFileName(path).size();
                bool written=a.FlushDocument();
                auto shortPath=dir+L"short.ink";
                a.SwitchToFile(Action::SaveAs,shortPath);
                REQUIRE(opened && written && a.m_autosavePath==shortPath);
                std::printf("B9 path length %zu, opened=%d, temp length %zu, flush=%d, short Save As=%d\n",
                    path.size(),opened,tempLen,written,a.m_autosavePath==shortPath);
            } else std::puts("B9 skipped: temp folder too long");
        }
        {
            reset();
            auto path=dir+L"no-op.ink";
            a.SwitchToFile(Action::New,path);
            REQUIRE(a.m_autosavePath==path);
            mouse(WM_LBUTTONDOWN,500,500);
            mouse(WM_LBUTTONUP,500,500);
            REQUIRE(a.FlushDocument() && d.strokes.size()==1);
            a.ClearAllStrokes();
            REQUIRE(a.FlushDocument());
            Document before,after;
            REQUIRE(ReadDocumentBinary(before,path+L".bak") && before.strokes.size()==1);
            auto prev=CaptureDocument(d);
            mouse(WM_MBUTTONDOWN,500,500);
            mouse(WM_MBUTTONUP,500,500);
            auto changed=prev!=CaptureDocument(d);
            auto dirty=d.dirty;
            a.BeginAutoSave();
            a.CompleteSave(true);
            REQUIRE(ReadDocumentBinary(after,path+L".bak"));
            REQUIRE(!changed && !dirty && after.strokes.size()==1);
            std::printf("B11 middle click without moving: content changed=%d, dirty=%d, previous backup strokes 1->%zu\n",
                changed,dirty,after.strokes.size());
        }
        {
            reset();
            a.RenderNow();
            const auto* fileButton=r.GetHudButton(0);
            REQUIRE(fileButton && fileButton->action==HudAction::FileMenu);
            int x=int((fileButton->rect.left+fileButton->rect.right)/2);
            int y=int((fileButton->rect.top+fileButton->rect.bottom)/2);
            POINT origin{x,y};
            ClientToScreen(a.m_hwnd,&origin);
            menuCalls=0;
            mouse(WM_LBUTTONDOWN,x,y);
            REQUIRE(menuCalls==0);
            mouse(WM_LBUTTONUP,x,y);
            REQUIRE(menuCalls==1 && menuLocation.y>origin.y);
            std::printf("R1 on release: calls=%d, offset y=%ld\n",menuCalls,menuLocation.y-origin.y);
        }
        {
            reset();
            BYTE ctrl[256]{}, normal[256]{};
            ctrl[VK_CONTROL]=0x80;
            REQUIRE(SetKeyboardState(ctrl));
            a.SelectTool(ToolKind::Lasso);
            key('V');
            bool hand=a.m_tool==ToolKind::Hand;
            key('B');
            bool pen=a.m_tool==ToolKind::Pen;
            key('F');
            bool focus=a.m_focusMode;
            a.m_focusMode=false;
            auto dot=Dot(300,350);
            dot.argb=kPresets[2].argb;
            d.strokes.push_back(dot);
            a.SelectTool(ToolKind::Lasso);
            a.m_selected.insert(0);
            a.UpdateSelectionBounds();
            key('1');
            REQUIRE(!hand && !pen && !focus && d.strokes[0].argb==kPresets[2].argb && !d.dirty);
            std::printf("R3 Ctrl+V hand=%d, Ctrl+B pen=%d, Ctrl+F focus=%d, Ctrl+1 red to black=%d, dirty=%d\n",
                hand,pen,focus,d.strokes[0].argb==kPresets[0].argb,d.dirty);
            REQUIRE(SetKeyboardState(normal));
        }
        {
            reset();
            for(auto tool:{ToolKind::Lasso,ToolKind::Hand}) {
                a.SelectTool(tool);
                a.m_hoveredBtn=-1;
                a.m_hoverEraser=true;
                a.m_needRender=false;
                a.ContinueInput(420,420,0,5);
                a.ContinueInput(450,440,0,6);
                REQUIRE(a.m_needRender);
                std::printf("R4 simulated eraser hover, tool=%s, x=%.1f, redraw=%d\n",
                    tool==ToolKind::Lasso?"lasso":"hand",a.m_hoverX,a.m_needRender);
            }
            a.m_hoverEraser=false;
        }
        {
            reset();
            mouse(WM_LBUTTONDOWN,250,250);
            mouse(WM_MOUSEMOVE,410,250);
            mouse(WM_MOUSEMOVE,410,410);
            mouse(WM_MOUSEMOVE,250,410);
            mouse(WM_MOUSEMOVE,250,250);
            SendMessageW(a.m_hwnd,WM_TIMER,kTimerShapeHold,0);
            REQUIRE(a.m_input && a.m_input->Snapped() && !a.m_input->AimingLine());
            a.m_needRender=false;
            mouse(WM_LBUTTONUP,180,185);
            std::printf("R5 unsnap on button up: raw stroke=%d, redraw=%d, end X=%.1f\n",
                !d.strokes.back().isSharpPoly,a.m_needRender,d.strokes.back().samples.back().x);
        }
        {
            reset();
            a.m_hoverVisible=false;
            tracks=0;
            a.ContinueInput(300,350,0,5);
            mouse(WM_MOUSEMOVE,310,350);
            int afterPen=tracks;
            a.m_hoverVisible=false;
            mouse(WM_MOUSEMOVE,320,350);
            REQUIRE(afterPen==1 && tracks==2);
            std::printf("R6 TrackMouseEvent calls after pen hover=%d, clean entry=%d\n",afterPen,tracks-afterPen);
        }
        {
            reset();
            auto path=dir+L"retry.ink";
            a.SwitchToFile(Action::New,path);
            REQUIRE(a.m_autosavePath==path);
            HANDLE held=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                                     nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            REQUIRE(held!=INVALID_HANDLE_VALUE);
            MSG msg{};
            while(PeekMessageW(&msg,a.m_hwnd,WM_TIMER,WM_TIMER,PM_REMOVE)) {}
            double start=NowMs();
            d.strokes.push_back(Dot(200,350));
            a.ScheduleAutoSave();
            int attempts=0;
            double last=0;
            while(NowMs()-start<8300 && attempts<3) {
                if(!PeekMessageW(&msg,a.m_hwnd,WM_TIMER,WM_TIMER,PM_REMOVE)) {Sleep(3);continue;}
                bool saving=a.m_saveTask.valid();
                DispatchMessageW(&msg);
                if(!saving && a.m_saveTask.valid()) {
                    if (attempts) REQUIRE(NowMs()-last>=2990);
                    last=NowMs();
                    ++attempts;
                    std::printf("R9 attempt %d, timer=%s, %.0f ms since edit\n",attempts,
                           msg.wParam==kTimerCheckpoint?"checkpoint":"autosave",NowMs()-start);
                }
            }
            a.CompleteSave(true);
            CloseHandle(held);
            REQUIRE(attempts==3);
        }
        {
            reset();
            r.Resize(400,300,1.5f);
            a.RenderNow();
            int pressure=0,shape=0,paper=0,clear=0;
            for(int i=0; const auto* b=r.GetHudButton(i); ++i) {
                pressure+=b->action==HudAction::TogglePressure;
                shape+=b->action==HudAction::ToggleShapeHold;
                paper+=b->action==HudAction::TogglePaper;
                clear+=b->action==HudAction::ClearAll;
            }
            auditChoice=7; a.ShowFileMenu(); REQUIRE(!a.m_pressureEnabled);
            auditChoice=8; a.ShowFileMenu(); REQUIRE(!a.m_shapeHoldEnabled);
            auditChoice=9; a.ShowFileMenu(); REQUIRE(d.paper==PaperKind::Lines);
            d.strokes.push_back(Dot(2,2));
            auditChoice=10; a.ShowFileMenu(); REQUIRE(d.strokes.empty());
            auditChoice=0;
            std::puts("O2 compact menu: pressure, shape, paper and clear passed");
            std::printf("O2 400x300 dpi=1.5 buttons: pressure=%d,shape=%d,paper=%d,clear=%d\n",
                        pressure,shape,paper,clear);
        }
        reset();
        a.DoImportPdf(pdf);
        REQUIRE(a.m_pdfTask.valid());
        auto stopped=a.m_pdfStop;
        key(VK_ESCAPE);
        bool canceled=*stopped;
        a.DoImportPdf(pdf);
        REQUIRE(canceled && a.m_pdfStop!=stopped && a.m_pdfTask.valid());
        std::printf("R2 after Esc: stop flag=%d, immediate new import started=%d, task pending=%d\n",
            canceled,a.m_pdfStop!=stopped,a.m_pdfTask.valid());
        auto until=NowMs()+10000;
        while(a.m_pdfTask.valid() && NowMs()<until) { Sleep(1); a.CompleteImport(); }
        REQUIRE(!a.m_pdfTask.valid());
        // Model a pending PDF operation that cannot observe cancellation until it returns.
        a.m_pdfStop=std::make_shared<std::atomic_bool>(false);
        auto gate=std::make_shared<std::promise<void>>();
        std::packaged_task<PdfLoad()> pending([gate]{
            gate->get_future().wait();
            Sleep(250);
            return PdfLoad{};
        });
        a.m_pdfTask=pending.get_future();
        std::thread(std::move(pending)).detach();
        auto closeStop=a.m_pdfStop;
        double startWait=NowMs();
        PostMessageW(a.m_hwnd,WM_CLOSE,0,0);
        REQUIRE(a.Run()==0);
        REQUIRE(*closeStop);
        REQUIRE(!a.m_pdfTask.valid());
        std::printf("R2 simulated pending task: closed in %.1f ms, stop=%d\n",NowMs()-startWait,bool(*closeStop));
        gate->set_value();
    }
};
}

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    BYTE clean[256]{};
    REQUIRE(SetKeyboardState(clean));
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    ink::InkRegression::Run();
}
