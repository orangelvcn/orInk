// Built as a console test in a separate directory by build.bat test.
#include "test_app.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed line %d: %s\n", __LINE__, #expr); std::exit(1); } } while (false)

namespace ink {
struct RendererProbe {
    static uint32_t Pixel(Renderer& r,UINT x,UINT y) {
        auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            r.m_dryBitmap->GetPixelFormat());
        ComPtr<ID2D1Bitmap1> one;
        CHECK(SUCCEEDED(r.DC()->CreateBitmap(D2D1::SizeU(1,1),nullptr,0,&props,&one)));
        auto rect=D2D1::RectU(x,y,x+1,y+1);
        CHECK(SUCCEEDED(one->CopyFromBitmap(nullptr,r.m_dryBitmap.Get(),&rect)));
        D2D1_MAPPED_RECT map{};
        CHECK(SUCCEEDED(one->Map(D2D1_MAP_OPTIONS_READ,&map)));
        uint32_t pixel;
        memcpy(&pixel,map.bits,4);
        one->Unmap();
        return pixel;
    }
};
struct InkRegression {
    static void StorageCases(InkApp& a) {
        auto path = GetExeDir() + L"\\boundary.ink";
        Document doc, check;
        doc.strokes.resize(1);
        for (size_t n : {100000, 100001}) {
            doc.strokes.front().samples.resize(n, {1,2,1});
            CHECK(SaveDocumentBinary(doc,path));
            CHECK(LoadDocumentBinary(a.m_renderer,check,path));
            CHECK(check.strokes.front().samples.size() == n);
        }
        doc = {};
        Stroke dot;
        dot.samples.push_back({2,3,1});
        for (size_t n : {200000, 200001}) {
            doc.strokes.resize(n, dot);
            CHECK(SaveDocumentBinary(doc,path));
            CHECK(LoadDocumentBinary(a.m_renderer,check,path));
            CHECK(check.strokes.size() == n);
        }
        doc.strokes.back().samples.clear();
        CHECK(!SaveDocumentBinary(doc,path));
        CHECK(LoadDocumentBinary(a.m_renderer, check, path) && check.strokes.size() == 200001);
        CHECK(LoadDocumentBinary(a.m_renderer, check, path + L".bak") && check.strokes.size() == 200000);
        auto exe = GetExeDir() + L"\\InkStudio.exe";
        auto args = L"\"" + exe + L"\" --lock-test";
        STARTUPINFOW start{sizeof(start)};
        PROCESS_INFORMATION child{};
        CHECK(CreateProcessW(exe.c_str(), args.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
            nullptr, nullptr, &start, &child));
        CHECK(WaitForSingleObject(child.hProcess, 10000) == WAIT_OBJECT_0);
        DWORD code = 1;
        CHECK(GetExitCodeProcess(child.hProcess, &code) && code == 0);
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
        std::puts("Storage boundaries, backup and second process lock passed");
    }
    static void DocumentCases(InkApp& a) {
        using Action = InkApp::FileAction;
        auto dir = GetExeDir() + L"\\";
        auto one = dir + L"第一份.ink", two = dir + L"第二份.ink", three = dir + L"第三份.ink";
        auto damaged = dir + L"bad.ink";
        auto& d = a.m_doc;
        a.SwitchToFile(Action::New, one);
        CHECK(a.m_autosavePath == one && d.strokes.empty());
        Stroke s;
        s.samples = {{123,456,1}};
        s.UpdateBounds();
        d.strokes.push_back(s);
        d.camY = 140;
        a.ScheduleAutoSave();
        a.BeginAutoSave();
        CHECK(a.m_saveTask.valid());
        d.camY = 200;
        a.ScheduleAutoSave();
        a.CompleteSave(true);
        Document early;
        CHECK(d.dirty && ReadDocumentBinary(early, one) && early.camY == 140);
        CHECK(a.FlushDocument());
        d.camY = 230;
        a.ScheduleAutoSave();
        a.SwitchToFile(Action::SaveAs, two);
        CHECK(a.m_autosavePath == two && d.camY == 230);
        a.ClearAllStrokes();
        a.SwitchToFile(Action::Open, one);
        CHECK(d.camY == 200 && d.strokes.size() == 1 && d.undoStack.empty());
        a.SwitchToFile(Action::Open, two);
        CHECK(d.camY == 230 && d.strokes.empty());
        a.SwitchToFile(Action::Recover, three);
        CHECK(a.m_autosavePath == three && d.camY == 230 && d.strokes.size() == 1);
        std::ofstream(damaged, std::ios::binary) << "INKS0001";
        a.SwitchToFile(Action::Open, damaged);
        CHECK(a.m_autosavePath == three && d.strokes.size() == 1);
        Document intact;
        CHECK(ReadDocumentBinary(intact, two) && intact.strokes.empty());
        CHECK(ReadDocumentBinary(intact, one) && intact.strokes.size() == 1 && intact.camY == 200);
        std::puts("Independent documents, save as, backup recovery and failed open passed");
    }

    static void BatchCases(InkApp& a) {
        auto& d = a.m_doc;
        d = {};
        for (int i=0; i<10000; ++i) {
            Stroke dot;
            dot.samples = {{float(i),0,1}};
            dot.UpdateBounds();
            d.strokes.push_back(std::move(dot));
            if (i%2) a.m_selected.insert(i);
        }
        a.DeleteSelection();
        CHECK(d.strokes.size()==5000);
        a.Undo();
        for (size_t i=0; i<10000; ++i) CHECK(d.strokes[i].samples.front().x==i);
        a.Redo();
        for (size_t i=0; i<5000; ++i) CHECK(d.strokes[i].samples.front().x==2*i);
        a.SelectTool(ToolKind::Eraser);
        auto sweep = [&] {
            a.m_mouseButton = WM_LBUTTONDOWN;
            a.BeginInput(9800,0,false,0,false,false,0);
            for (int x : {9000,6000,5020,1700,300}) a.ContinueInput(float(x),0,0,1);
        };
        sweep(); a.FinishGesture(true);
        CHECK(d.strokes.size()==5000);
        for (size_t i=0; i<5000; ++i) CHECK(d.strokes[i].samples.front().x==2*i);
        sweep(); a.FinishGesture();
        size_t left=d.strokes.size();
        CHECK(left<500 && left>100);
        for (int repeat=0; repeat<3; ++repeat) {
            a.Undo();
            CHECK(d.strokes.size()==5000);
            for (size_t i=0; i<5000; ++i) CHECK(d.strokes[i].samples.front().x==2*i);
            a.Redo();
            CHECK(d.strokes.size()==left);
        }
        std::puts("Bulk deletion, reverse sweeps and repeated undo/redo passed");
    }

    static void RecoveryCases(InkApp& a) {
        // Simulate two launches in disposable folders without touching the default save.
        for (bool backup : {false,true}) {
            std::wstring dir=GetExeDir()+(backup ? L"\\with-backup" : L"\\no-backup");
            CHECK(CreateDirectoryW(dir.c_str(),nullptr));
            auto path=dir+L"\\autosave.ink";
            std::ofstream(path,std::ios::binary) << "INKS0001";
            Document saved;
            Stroke s;
            s.samples={{15,26,1}};
            saved.strokes.push_back(s);
            if (backup) CHECK(SaveDocumentBinary(saved,path+L".bak"));
            DocumentLock old;
            old.Swap(a.m_lock);
            a.m_doc={};
            CHECK(a.RestoreAtStartup(dir));
            CHECK(a.m_autosavePath.starts_with(dir+L"\\recovered-"));
            CHECK(a.m_doc.strokes.size()==(backup ? 1 : 0));
            a.m_doc.strokes.push_back(s);
            a.ScheduleAutoSave();
            CHECK(a.FlushDocument());
            Document check;
            CHECK(ReadDocumentBinary(check,a.m_autosavePath) && check.strokes.size()==(backup ? 2 : 1));
            CHECK(!ReadDocumentBinary(check,path));
            std::ifstream original(path,std::ios::binary);
            std::string contents(std::istreambuf_iterator<char>(original),{});
            CHECK(contents=="INKS0001");
        }
        std::puts("Damaged autosave with and without a backup preserved the original");
    }

    static void ShortcutCases(InkApp& a) {
        BYTE original[256]{};
        CHECK(GetKeyboardState(original));
        auto& d = a.m_doc;
        d = {};
        Stroke s;
        s.argb = kPresets[2].argb;
        s.samples = {{30,30,1}};
        s.UpdateBounds();
        d.strokes.push_back(s);
        a.SelectTool(ToolKind::Lasso);
        a.m_selected.insert(0);
        a.UpdateSelectionBounds();
        auto key = [&](int k) { SendMessageW(a.m_hwnd,WM_KEYDOWN,k,0); };
        for (int mod : {VK_CONTROL,VK_SHIFT,VK_MENU,VK_LWIN,VK_RWIN}) {
            BYTE state[256]{};
            state[mod]=0x80;
            CHECK(SetKeyboardState(state));
            for (int k : {49,50,51,52,66,69,70,72,86,VK_DELETE,VK_BACK,VK_OEM_4,VK_OEM_6,VK_SPACE,VK_NEXT}) {
                key(k);
                CHECK(a.m_tool==ToolKind::Lasso && a.m_selected.size()==1 && d.strokes.size()==1);
                CHECK(d.strokes.front().argb==s.argb && !d.dirty && !a.m_focusMode && !a.m_spaceDown);
            }
        }
        BYTE normal[256]{};
        CHECK(SetKeyboardState(normal));
        key('1');
        CHECK(d.dirty && d.strokes.front().argb==kPresets[0].argb);
        normal[VK_CONTROL]=0x80;
        CHECK(SetKeyboardState(normal));
        key('Z');
        CHECK(d.strokes.front().argb==s.argb);
        normal[VK_SHIFT]=0x80;
        CHECK(SetKeyboardState(normal));
        key('Z');
        CHECK(d.strokes.front().argb==kPresets[0].argb);
        CHECK(SetKeyboardState(original));
        a.ClearSelection();
        a.MarkSaved();
        d={};
        a.SelectPreset(0);
        std::puts("Modifier isolation, selection color, undo and redo passed");
    }

    static void InteractionCases(InkApp& a) {
        auto& d=a.m_doc;
        auto& r=a.m_renderer;
        d={};
        d.camZ=10;
        d.paper=PaperKind::Plain;
        for (int i=0;i<9;++i) {
            Stroke dot;
            dot.samples={{30,30,1}};
            dot.argb=kPresets[i==8 ? 2 : 0].argb;
            dot.UpdateBounds();
            d.strokes.push_back(dot);
        }
        a.SelectTool(ToolKind::Lasso);
        for (size_t i=0;i<9;++i) if (i!=7) a.m_selected.insert(i);
        a.UpdateSelectionBounds();
        auto mouse=[&](UINT msg,int x,int y){ SendMessageW(a.m_hwnd,msg,0,MAKELPARAM(x,y)); };
        auto match=[&] {
            Snapshot snap;
            CHECK(CollectSnapshot(d,snap)==CaptureStatus::Ready);
            CHECK(snap.Flatten()==CaptureDocument(d));
        };
        match();
        mouse(WM_LBUTTONDOWN,300,300);
        mouse(WM_MOUSEMOVE,304,300);
        a.RenderNow();
        uint32_t preview=RendererProbe::Pixel(r,304,300);
        mouse(WM_LBUTTONUP,304,300);
        a.RenderNow();
        CHECK(preview==kPresets[2].argb && RendererProbe::Pixel(r,304,300)==preview);
        CHECK(std::abs(d.strokes[0].samples[0].x-30.4f)<.001f);
        match();
        a.RecolorSelection(kPresets[1].argb);
        match();
        a.DeleteSelection();
        match();
        a.Undo(); match();
        a.Redo(); match();
        a.Undo(); a.Undo(); a.Undo(); match();
        a.MarkSaved();
        mouse(WM_MBUTTONDOWN,400,400);
        mouse(WM_MBUTTONUP,400,400);
        CHECK(!d.dirty);
        mouse(WM_MBUTTONDOWN,400,400);
        mouse(WM_MOUSEMOVE,560,460);
        CHECK(d.camX==160 && d.camY==60);
        SendMessageW(a.m_hwnd,WM_KEYDOWN,VK_ESCAPE,0);
        CHECK(!d.dirty && d.camX==0 && d.camY==0);
        BYTE old[256]{}, keys[256]{};
        CHECK(GetKeyboardState(old));
        keys[VK_CONTROL]=0x80;
        CHECK(SetKeyboardState(keys));
        auto wheel = [&](int amount) {
            SendMessageW(a.m_hwnd,WM_MOUSEWHEEL,MAKEWPARAM(MK_CONTROL,amount),MAKELPARAM(500,500));
        };
        d.camZ=1; wheel(120);
        float one=d.camZ;
        d.camZ=1;
        for (int i=0;i<4;++i) wheel(30);
        CHECK(std::abs(d.camZ-one)<1.e-5f);
        d.camZ=1; wheel(240);
        CHECK(std::abs(d.camZ-one*one)<1.e-5f);
        CHECK(SetKeyboardState(old));
        a.MarkSaved();
        a.SelectPreset(0);
        d={};
        std::puts("Direct2D drag pixels, snapshot consistency, cancelled pan and fractional zoom passed");
    }

    static void WriteCases(InkApp& a) {
        auto dir=GetExeDir()+L"\\";
        const auto path=dir+L"protected.ink";
        Document test,read;
        Stroke s;
        s.samples={{200,300,1}};
        s.UpdateBounds();
        test.strokes.push_back(s);
        CHECK(SaveDocumentBinary(test,path));
        test.strokes.push_back(s);
        CHECK(SaveDocumentBinary(test,path));
        HANDLE held=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
            nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        CHECK(held!=INVALID_HANDLE_VALUE);
        test.strokes.push_back(s);
        CHECK(!SaveDocumentBinary(test,path));
        CHECK(CloseHandle(held));
        CHECK(ReadDocumentBinary(read,path) && read.strokes.size()==2);
        CHECK(SaveDocumentBinary(read,path));
        CHECK(ReadDocumentBinary(read,path+L".bak") && read.strokes.size()==1);
        auto folder=dir+std::wstring(110,L'a');
        CHECK(CreateDirectoryW(folder.c_str(),nullptr));
        folder+=L"\\"+std::wstring(110,L'b');
        CHECK(CreateDirectoryW(NativePath(folder).c_str(),nullptr));
        auto longPath=folder+L"\\长路径测试.ink";
        CHECK(longPath.size()>MAX_PATH);
        DocumentLock lock;
        CHECK(lock.Acquire(longPath,a.m_hwnd));
        CHECK(SaveDocumentBinary(test,longPath));
        CHECK(SaveDocumentBinary(read,longPath));
        CHECK(ReadDocumentBinary(test,longPath) && test.strokes.size()==1);
        CHECK(ReadDocumentBinary(test,longPath+L".bak") && test.strokes.size()==3);
        std::puts("Failed replacement preserves backup, identical save and extended paths passed");
    }

    static void GeometryCases(InkApp& a) {
        Stroke s;
        s.samples = {{0,0,1.8f},{200,100,1.8f},{400,100,1.8f},{600,0,1.8f}};
        s.UpdateBounds();
        CHECK(s.bounds.bottom > 112);
        CHECK(HitTestSweep(s,{300,111.18f},{300,111.18f},2));
        CHECK(!HitTestSweep(s,{300,100},{300,100},2));
        std::vector<Pt> middle = {{10,-10},{90,-10},{90,10},{10,10}};
        std::vector<Pt> tip = {{-1,-10},{1,-10},{1,10},{-1,10}};
        for (int step : {1,10,100}) {
            s.isSharpPoly = step == 100;
            s.samples.clear();
            for (int x=0; x<=100; x+=step) s.samples.push_back({float(x),0,2});
            s.UpdateBounds();
            for (int i=0; i<2; ++i) {
                CHECK(StrokeInLasso(s,middle) && !StrokeInLasso(s,tip));
                std::reverse(s.samples.begin(),s.samples.end());
            }
        }
        auto& r = a.m_renderer;
        r.Resize(1280,800,1);
        a.m_doc = {};
        a.RenderNow();
        s.samples = {{400,100,1}};
        s.UpdateBounds();
        a.m_doc.strokes = {s};
        a.FitToContent();
        auto& d = a.m_doc;
        CHECK(std::abs(d.camX + 400*d.camZ - 640)<.1f && std::abs(d.camY + 100*d.camZ - 415)<.1f);
        d.strokes.front().samples.push_back({400,12100,1});
        d.strokes.front().UpdateBounds();
        a.FitToContent();
        CHECK(d.camY + d.camZ*100 > 0 && d.camY + d.camZ*12100 < 800);
        a.RenderNow();
        ComPtr<ID2D1Image> held;
        r.DC()->GetTarget(&held);
        CHECK(held);
        r.Resize(1281,800,1);
        CHECK(!r.Ready());
        held.Reset();
        r.Resize(1281,800,1);
        a.RenderNow();
        CHECK(r.Ready());
        CHECK(r.RestoreDevice(d));
        a.RenderNow();
        CHECK(r.Ready() && d.strokes.size()==1);
        d = {};
        d.pdfPages.resize(1);
        for (auto [w,h,dpi] : {std::tuple{500u,300u,1.5f}, {400u,300u,1.5f}, {320u,520u,1.f}}) {
            r.Resize(w,h,dpi);
            a.RenderNow();
            for (int i=0; const auto* b=r.GetHudButton(i); ++i) {
                auto box=b->rect;
                CHECK(box.left>=0 && box.right<=w && box.top>=0 && box.bottom<=h);
                for (float x : {box.left,(box.left+box.right)/2,box.right})
                    for (float y : {box.top,(box.top+box.bottom)/2,box.bottom})
                        CHECK(r.HitTestHud(x,y)==i);
            }
        }
        d = {};
        r.Resize(1280,800,1);
        a.RenderNow();
        std::puts("Curved eraser, lasso, viewport, layout and render retry passed");
    }

    static void PdfCases(InkApp& a) {
        // A synthetic, local-only 100-page A4 file. Every page has a vector rectangle.
        const auto folder = GetExeDir()+L"\\";
        const auto path = folder+L"lecture.pdf";
        std::ofstream out(path,std::ios::binary);
        out << "%PDF-1.4\n";
        std::vector<std::streamoff> offsets;
        auto obj = [&](std::string data) {
            offsets.push_back(out.tellp());
            out << offsets.size() << " 0 obj\n" << data << "\nendobj\n";
        };
        obj("<< /Type /Catalog /Pages 2 0 R >>");
        std::string kids;
        for (int i=0;i<100;++i) kids+=std::to_string(i+3)+" 0 R ";
        obj("<< /Type /Pages /Count 100 /Kids ["+kids+"] >>");
        for (int i=0; i<100; ++i)
            obj("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << >> /Contents 103 0 R >>");
        std::string data="1 0 0 rg 100 100 90 40 re f\n";
        obj("<< /Length "+std::to_string(data.size())+" >>\nstream\n"+data+"endstream");
        auto end=out.tellp();
        out<<"xref\n0 104\n0000000000 65535 f \n";
        for (auto at : offsets) out<<std::setfill('0')<<std::setw(10)<<at<<" 00000 n \n";
        out<<"trailer\n<< /Size 104 /Root 1 0 R >>\nstartxref\n"<<end<<"\n%%EOF\n";
        out.close();
        auto& doc=a.m_doc;
        auto& r=a.m_renderer;
        auto awaitImport = [&] {
            double limit = NowMs()+20000;
            while (a.m_pdfTask.valid() && NowMs()<limit) { Sleep(1); a.CompleteImport(); }
            CHECK(!a.m_pdfTask.valid());
        };
        a.DoImportPdf(path);
        SendMessageW(a.m_hwnd,WM_KEYDOWN,VK_ESCAPE,0);
        CHECK(!a.m_pdfTask.valid());
        CHECK(doc.pdfPages.empty() && doc.pdfPath.empty());
        double start=NowMs();
        a.DoImportPdf(path);
        awaitImport();
        CHECK(doc.pdfPages.size()==100 && doc.pdfPages[0].bitmap && !doc.pdfPages[99].bitmap);
        a.RenderNow();
        double elapsed=NowMs()-start;
        auto original=doc.pdfSource;
        a.DoImportPdf(folder+L"missing.pdf");
        awaitImport();
        CHECK(original==doc.pdfSource && doc.pdfPages.size()==100 && doc.pdfPath==path);
        original.reset();
        auto& pg=doc.pdfPages[0];
        pg.bitmap.Reset();
        pg.pageIndex=150;
        r.MarkDryDirty();
        a.RenderNow();
        CHECK(r.PdfIncomplete() && !pg.bitmap);
        pg.pageIndex=0;
        SendMessageW(a.m_hwnd,WM_TIMER,kTimerPdfRetry,0);
        a.RenderNow();
        CHECK(!r.PdfIncomplete() && pg.bitmap);
        CHECK(r.RestoreDevice(doc));
        a.RenderNow();
        CHECK(r.Ready() && pg.bitmap);
        uint64_t peak=0;
        auto verify=[&] {
            CHECK(PreparePdfPages(r,doc,true));
            uint64_t used=0;
            for (auto& p:doc.pdfPages) if (p.bitmap) {
                auto size=p.bitmap->GetPixelSize();
                used+=uint64_t(size.width)*size.height*4;
            }
            peak=std::max(peak,used);
            CHECK(used>0 && used<=96ull*1024*1024);
        };
        verify();
        doc.camY-=858;
        CHECK(a.CurrentPage()==0);
        a.JumpPdfPage(1);
        CHECK(a.CurrentPage()==1);
        a.RenderNow(); verify();
        SendMessageW(a.m_hwnd,WM_KEYDOWN,'F',0);
        a.RenderNow();
        CHECK(a.CurrentPage()==1);
        SendMessageW(a.m_hwnd,WM_KEYDOWN,'F',0);
        a.RenderNow();
        a.JumpPdfPage(98);
        CHECK(a.CurrentPage()==99);
        a.RenderNow(); verify();
        CHECK(doc.pdfPages.back().bitmap && !doc.pdfPages.front().bitmap);
        CHECK(a.FlushDocument());
        Document view;
        CHECK(LoadDocumentBinary(r,view,a.m_autosavePath));
        CHECK(view.camY==doc.camY && view.camZ==doc.camZ);
        view={};
        a.FitToContent();
        a.RenderNow(); verify();
        std::wstring err;
        CHECK(ExportDocumentToPng(r,doc,folder+L"last.png",err,{1,99}));
        doc.pdfPages.resize(2);
        a.BeginBatch(folder+L"batch",1);
        CHECK(a.m_exportTask.valid());
        CHECK(a.m_exportTask.wait_for(std::chrono::seconds(20))==std::future_status::ready);
        a.CompleteBatch();
        CHECK(GetFileAttributesW((folder+L"batch-1.png").c_str())!=INVALID_FILE_ATTRIBUTES);
        CHECK(GetFileAttributesW((folder+L"batch-2.png").c_str())!=INVALID_FILE_ATTRIBUTES);
        auto collision=folder+L"other.png";
        std::ofstream(collision,std::ios::binary)<<"retained";
        CHECK(!ExportDocumentToPng(r,doc,collision,err,{1,1,nullptr,true}));
        std::ifstream retained(collision,std::ios::binary);
        std::string text;
        retained>>text;
        CHECK(text=="retained");
        doc={};
        CHECK(MoveFileW(path.c_str(),(path+L".off").c_str()));
        CHECK(LoadDocumentBinary(r,doc,a.m_autosavePath));
        CHECK(doc.pdfPages.empty() && doc.pdfPath==path);
        CHECK(!ExportDocumentToPng(r,doc,folder+L"last.png",err));
        CHECK(GetFileAttributesW((folder+L"last.png").c_str())!=INVALID_FILE_ATTRIBUTES);
        CHECK(SaveDocumentBinary(doc,a.m_autosavePath));
        CHECK(MoveFileW((path+L".off").c_str(),path.c_str()));
        CHECK(LoadDocumentBinary(r,doc,a.m_autosavePath));
        CHECK(doc.pdfPages.size()==100);
        std::printf("100-page PDF, first frame submitted %.1f ms, max sampled cache %.1f MiB, reconnect passed\n",
            elapsed,double(peak)/1048576);
    }

    static void Run() {
        // Identical movements on screen should feel the same at different zooms.
        auto write = [](float z) {
            StrokeInput input(kPresets[0], true, true, z, {0,0}, .3f, 0);
            for (int i = 1; i < 50; ++i)
                input.Add({i * 2 / z, i * 1.0f / z}, .7f, i * 4.0);
            input.Add({102 / z, 51 / z}, 0, 201, true);
            return std::move(input).Finish();
        };
        auto zoomedOut = write(.25f), zoomedIn = write(8);
        CHECK(zoomedOut.samples.size() == zoomedIn.samples.size());
        for (size_t i = 0; i < zoomedOut.samples.size(); ++i)
            CHECK(std::abs(zoomedOut.samples[i].r - zoomedIn.samples[i].r) < .001f);
        StrokeInput dot(kPresets[0], true, true, 1, {10,10}, .05f, 0);
        dot.Add({10,10}, .9f, 32);
        CHECK(dot.Preview().samples.size() == 1 && dot.Preview().samples[0].r > 1);
        InkApp a;
        CHECK(a.Init(GetModuleHandleW(nullptr), SW_HIDE));
        StorageCases(a);
        ShortcutCases(a);
        WriteCases(a);
        InteractionCases(a);
        a.m_doc = {};
        a.m_autosavePath = GetExeDir() + L"\\test.ink";
        auto& st = a.m_doc.strokes;
        auto mouse = [&](UINT msg, int x, int y) { SendMessageW(a.m_hwnd, msg, 0, MAKELPARAM(x, y)); };
        auto down = [&](int x, int y) { mouse(WM_LBUTTONDOWN, x, y); };
        auto move = [&](int x, int y) { mouse(WM_MOUSEMOVE, x, y); };
        auto up = [&](int x, int y) { mouse(WM_LBUTTONUP, x, y); };
        auto key = [&](WPARAM k) { SendMessageW(a.m_hwnd, WM_KEYDOWN, k, 0); };
        auto hold = [&] { SendMessageW(a.m_hwnd, WM_TIMER, kTimerShapeHold, 0); };
        auto reset = [&] { a.m_doc = {}; a.m_renderer.MarkDryDirty(); a.SelectPreset(0); };
        auto& doc = a.m_doc;
        a.RenderNow();
        down(200, 220); move(250, 220); up(275, 220);
        CHECK(st.size() == 1 && st.back().samples.back().x == 275);
        down(250, 320); up(270, 320);
        CHECK(st.back().samples.back().x == 270);
        down(280, 300); move(310, 300); key(VK_ESCAPE); up(330, 300);
        CHECK(st.size() == 2);
        down(240, 320); move(270, 320); SendMessageW(a.m_hwnd, WM_KILLFOCUS, 0, 0);
        CHECK(!a.HasGesture() && !a.m_input && st.size() == 3);
        move(600, 400); up(600, 400);
        CHECK(st.back().samples.back().x == 270);
        doc.camZ = 10;
        down(300, 300); move(303, 306); move(306, 300); up(306, 300);
        CHECK(st.back().samples.size() >= 3 && st.back().samples[1].y > 30.2f);
        std::puts("Stroke tips, zoom, focus loss and cancellation passed");

        reset();
        a.SelectPreset(1); a.AdjustWidth(5);
        a.SelectPreset(3); key('B');
        CHECK(a.m_activePreset == 1 && std::abs(a.m_currentWidth - 8.8f) < .01f);
        key('E'); a.AdjustWidth(1);
        CHECK(a.m_eraserWidth == 30 && std::abs(a.m_currentWidth - 8.8f) < .01f);
        key('B');
        for (int x : { 280, 360, 440, 520 }) { down(x, 330); up(x, 330); }
        key('E');
        down(230, 330); move(400, 330); up(470, 330);
        CHECK(st.size() == 1 && st.front().samples.front().x == 520);
        a.Undo();
        CHECK(st.size() == 4);
        for (int i = 0; i < 4; ++i) CHECK(st[i].samples[0].x == 280 + i * 80);
        a.Redo(); CHECK(st.size() == 1); a.Undo();
        down(550, 330); move(240, 330); CHECK(st.empty());
        key(VK_ESCAPE); up(240, 330);
        CHECK(st.size() == 4 && doc.undoStack.size() == 4);
        a.Redo(); CHECK(st.size()==1);
        a.Undo(); CHECK(st.size()==4 && st.front().samples[0].x==280);
        a.ClearAllStrokes(); CHECK(st.empty());
        a.Undo(); a.Redo(); a.Undo();
        CHECK(st.size()==4);
        History history;
        for (int i=0; i<5000; ++i) history.push_back(UndoEntry{});
        CHECK(history.size()==4096);
        Stroke vertical;
        vertical.samples = {{ 100, 0, 2 }, { 100, 200, 2 }};
        vertical.UpdateBounds();
        CHECK(HitTestSweep(vertical, {0,100}, {200,100}, 4));
        CHECK(!HitTestSweep(vertical, {0,207}, {200,207}, 4));
        std::puts("Tool widths, swept erasure, undo, redo and cancel passed");

        reset();
        down(120, 220);
        for (int x = 130; x <= 310; x += 10) move(x, 220);
        hold(); CHECK(a.m_input->AimingLine());
        up(380, 221);
        CHECK(st.back().isSharpPoly && st.back().samples.back().x == 380 && st.back().samples.back().y == 220);
        down(250, 250); move(410, 250); move(410, 410); move(250, 410); move(250, 250);
        hold(); CHECK(a.m_input->Snapped() && !a.m_input->AimingLine());
        move(190, 200); up(180, 190);
        CHECK(!st.back().isSharpPoly && st.back().samples.back().x == 180);
        key('H'); down(100, 350); move(210, 350); up(214, 350);
        CHECK(st.back().highlighter && st.back().samples.back().r == 13);
        key('B');
        a.m_activePointerId = 12;
        a.BeginInput(140, 410, true, .1f, false, false, 100);
        for (int i = 1; i <= 120; ++i) a.ContinueInput(140 + i * 3.0f, 410, i / 120.0f, 100 + 4 * i);
        a.RenderNow();
        a.FinishGesture();
        CHECK(st.back().samples[90].r > st.back().samples[10].r);
        CHECK(st.back().samples.size() >= 121 && st.back().samples.back().x == 500);
        CHECK(st.back().d2dInk && st.back().d2dInk->GetSegmentCount() == st.back().samples.size() - 1);
        a.RenderNow();
        std::puts("Shape hold, highlighter, simulated pressure and Direct2D passed");

        SendMessageW(a.m_hwnd, WM_TIMER, kTimerAutoSave, 0);
        a.CompleteSave(true);
        Document copy;
        CHECK(!doc.dirty && LoadDocumentBinary(a.m_renderer, copy, a.m_autosavePath));
        CHECK(copy.strokes.size() == st.size() && copy.strokes.back().samples.size() == st.back().samples.size());
        std::wstring error;
        CHECK(ExportDocumentToPng(a.m_renderer, copy, GetExeDir() + L"\\render.png", error));
        std::unordered_set<size_t> selection{0};
        auto selected = GetExeDir() + L"\\selected.png";
        CHECK(ExportDocumentToPng(a.m_renderer, copy, selected, error, {2,-1,&selection}));
        Renderer unavailable;
        CHECK(!ExportDocumentToPng(unavailable,copy,selected,error) && !error.empty());
        CHECK(GetFileAttributesW(selected.c_str())!=INVALID_FILE_ATTRIBUTES);
        std::puts("Save, restore, selection PNG and failed export passed");
        a.m_renderer.Resize(1120, 820, 1.75f);
        a.RenderNow();
        CHECK(a.m_renderer.ToolbarBottom() > 120);
        for (int i = 0; const HudButton* b = a.m_renderer.GetHudButton(i); ++i) {
            CHECK(b->rect.left >= 0 && b->rect.right <= 1120);
            CHECK(a.m_renderer.HitTestHud((b->rect.left + b->rect.right) / 2, (b->rect.top + b->rect.bottom) / 2) == i);
        }
        std::puts("High DPI toolbar passed");
        BatchCases(a);
        GeometryCases(a);
        PdfCases(a);
        DocumentCases(a);
        RecoveryCases(a);
        PostMessageW(a.m_hwnd, WM_CLOSE, 0, 0);
        CHECK(a.Run() == 0);
    }
};
}
int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--lock-test") {
        ink::DocumentLock lock;
        return !lock.Acquire(ink::GetExeDir() + L"\\autosave.ink", nullptr) &&
            GetLastError() == ERROR_SHARING_VIOLATION ? 0 : 1;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    ink::InkRegression::Run();
}
