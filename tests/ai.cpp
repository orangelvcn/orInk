#include "pdf_io.h"
namespace {
POINTER_PEN_INFO packet{};
BOOL WINAPI SimPenType(UINT32,POINTER_INPUT_TYPE* type){*type=PT_PEN;return TRUE;}
BOOL WINAPI SimPenInfo(UINT32,POINTER_PEN_INFO* info){*info=packet;return TRUE;}
}
#define GetPointerType SimPenType
#define GetPointerPenInfo SimPenInfo
#include "test_app.h"
#undef GetPointerType
#undef GetPointerPenInfo
#include <wincodec.h>
#include "ai_client.h"
#include <cstdio>
#include <filesystem>
#define CHECK(...) do {if(!(__VA_ARGS__)){std::printf("[FAIL] line %d %s\n",__LINE__,#__VA_ARGS__);ai::Forget();std::exit(1);}}while(false)
#define PASS(t) std::puts("[PASS] " t)
namespace ink {
struct RendererProbe {
    static D2D1_RECT_F hint(Renderer& r){return r.m_hintRect;}
    static inline LPCWSTR preview=nullptr;
    static void capture(Renderer& r){
        auto bmp=r.m_targetBitmap.Get();
        auto sz=bmp->GetPixelSize();
        ComPtr<IWICImagingFactory2> wic;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> encoder;
        ComPtr<IWICBitmapFrameEncode> frame;
        ComPtr<IWICImageEncoder> image;
        CHECK(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory2,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic))));
        CHECK(SUCCEEDED(wic->CreateStream(&stream)));
        CHECK(SUCCEEDED(stream->InitializeFromFilename(preview,GENERIC_WRITE)));
        CHECK(SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder)));
        CHECK(SUCCEEDED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache)));
        CHECK(SUCCEEDED(encoder->CreateNewFrame(&frame,nullptr)) && SUCCEEDED(frame->Initialize(nullptr)));
        CHECK(SUCCEEDED(wic->CreateImageEncoder(r.D2DDevice(),&image)));
        WICImageParameters params{};
        params.PixelFormat=bmp->GetPixelFormat();params.DpiX=params.DpiY=96;
        params.PixelWidth=sz.width;params.PixelHeight=sz.height;
        CHECK(SUCCEEDED(image->WriteFrame(bmp,frame.Get(),&params)));
        CHECK(SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit()));
        preview=nullptr;r.onTeacherFrame=nullptr;
    }
    static void shot(Renderer& r,LPCWSTR file){preview=file;r.onTeacherFrame=capture;}
    static inline unsigned frames=0;
    static inline std::vector<unsigned char> reference;
    static void unhook(Renderer& r){r.onPublicFrame=nullptr;}
    static void hook(Renderer& r){
        r.onPublicFrame=[](Renderer& rr){
            auto bmp=rr.m_studentTarget.Get();
            auto sz=bmp->GetPixelSize();
            auto prop=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,bmp->GetPixelFormat());
            ComPtr<ID2D1Bitmap1> cpu;
            CHECK(SUCCEEDED(rr.DC()->CreateBitmap(sz,nullptr,0,&prop,&cpu)));
            CHECK(SUCCEEDED(cpu->CopyFromBitmap(nullptr,bmp,nullptr)));
            D2D1_MAPPED_RECT mapped{};CHECK(SUCCEEDED(cpu->Map(D2D1_MAP_OPTIONS_READ,&mapped)));
            std::vector<unsigned char> pixels;
            for(unsigned y=0;y<sz.height;++y){
                auto row=mapped.bits+y*mapped.pitch;
                pixels.insert(pixels.end(),row,row+4*sz.width);
            }
            if(!frames)reference=pixels;
            CHECK(reference==pixels);
            cpu->Unmap();++frames;
        };
    }
};
struct InkRegression {
    InkApp a;
    ai::Panel& p=a.m_ai;
    std::wstring root;
    void Pump(int ms){
        auto until=NowMs()+ms;
        do{
            MSG msg{};
            while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
                TranslateMessage(&msg);DispatchMessageW(&msg);
            }
            Sleep(5);
        }while(NowMs()<until);
    }
    void key(UINT k){BYTE keys[256]{};CHECK(SetKeyboardState(keys));SendMessageW(a.m_hwnd,WM_KEYDOWN,k,0);}
    void mouse(UINT m,int x,int y){SendMessageW(a.m_hwnd,m,0,MAKELPARAM(x,y));}
    void select(int x,int y,bool cancel=false){
        key('Q');CHECK(a.lesson.mode==Mode::Solve);
        mouse(WM_LBUTTONDOWN,200,200);mouse(WM_MOUSEMOVE,x,y);a.RenderNow();
        if(cancel)key(VK_ESCAPE);
        mouse(WM_LBUTTONUP,x,y);
        CHECK(a.lesson.mode==Mode::Write && !a.HasGesture());
    }
    void js(const std::wstring& script){
        p.Script(script.c_str());
        for(int i=0;i<200 && !p.TestPassed();++i)Pump(20);
        if(!p.TestPassed())std::printf("Script failed: %s\n",winrt::to_string(script).c_str());
        CHECK(p.TestPassed());
    }
    void panelShot(LPCWSTR path){
        Pump(180);p.Preview(path);
        for(int i=0;i<180 && !p.TestPassed();++i)Pump(20);
        CHECK(p.TestPassed());
    }
    void tablet(){
        auto& lesson=a.lesson;
        for(int i=0;i<8;++i){
            lesson.WheelPoint(lesson.hub+Axis(i*45.f-90)*70,1);
            CHECK(lesson.sector==i);
        }
        auto pen=[&](UINT msg,int x,int y,UINT flags){
            packet={};packet.penFlags=flags;
            packet.pointerInfo.pointerId=25;
            packet.pointerInfo.ptPixelLocation={x,y};
            ClientToScreen(a.m_hwnd,&packet.pointerInfo.ptPixelLocation);
            SendMessageW(a.m_hwnd,msg,25,0);
        };
        auto count=a.m_doc.strokes.size();
        CHECK(!a.LessonKey(VK_F7,true,false,false) && !a.LessonKey(VK_F7,false,true,false));
        key(VK_F7);CHECK(lesson.mode==Mode::Solve);
        SendMessageW(a.m_hwnd,WM_KEYDOWN,VK_F7,1<<30);
        CHECK(lesson.mode==Mode::Solve);
        pen(WM_POINTERDOWN,200,200,0);pen(WM_POINTERUPDATE,600,400,0);
        key(VK_F7);CHECK(lesson.mode==Mode::Solve && lesson.dragging);
        key(VK_ESCAPE);pen(WM_POINTERUP,600,400,0);
        CHECK(lesson.mode==Mode::Write && !a.HasGesture());
        pen(WM_POINTERUPDATE,680,380,PEN_FLAG_BARREL);
        CHECK(lesson.sideMode==Lesson::SideMode::Pending);
        Pump(Lesson::holdMs+100);CHECK(lesson.sideMode==Lesson::SideMode::Menu);
        pen(WM_POINTERUPDATE,650,310,PEN_FLAG_BARREL);
        CHECK(lesson.sector==8 && lesson.radial);
        RendererProbe::shot(a.m_renderer,L"tour-pen.png");a.RenderNow();
        pen(WM_POINTERUPDATE,650,310,0);
        CHECK(lesson.mode==Mode::Solve && !lesson.radial && !a.HasGesture());
        CHECK(a.m_doc.strokes.size()==count && !a.m_doc.dirty);
        // This is the only successful question sent before the follow-up.
        a.m_renderer.Resize(600,400,1);
        pen(WM_POINTERDOWN,200,200,0);pen(WM_POINTERUPDATE,600,400,0);pen(WM_POINTERUP,601,410,0);
        a.m_renderer.Resize(1280,800,1);
        CHECK(lesson.mode==Mode::Write && !a.HasGesture() && a.m_doc.strokes.size()==count);
        PASS("tablet F7, repeats, modifiers, Esc, barrel wheel and pen question clipped at right/bottom edges");
    }
    void shortcutTest(){
        using K=KeyMap;
        using E=ShortcutEditor;
        auto& e=a.m_editor;auto& m=a.m_keys;auto& r=a.m_renderer;
        auto chord=[&](UINT code,bool repeat=false){
            BYTE state[256]{};
            if(code&K::ctrl)state[VK_CONTROL]=128;
            if(code&K::shift)state[VK_SHIFT]=128;
            if(code&K::alt)state[VK_MENU]=128;
            CHECK(SetKeyboardState(state));
            auto keycode=code&255;
            SendMessageW(a.m_hwnd,keycode==VK_F10 || (code&K::alt)?WM_SYSKEYDOWN:WM_KEYDOWN,keycode,repeat?1<<30:0);
            memset(state,0,sizeof(state));CHECK(SetKeyboardState(state));
        };
        auto click=[&](int id){
            ShortcutLayout view(float(r.Width()),float(r.Height()),r.DpiScale());
            auto b=view.Rect(id,e.page);
            int x=int(view.x+(b.left+b.right)*view.scale/2),y=int(view.y+(b.top+b.bottom)*view.scale/2);
            CHECK(view.Hit(float(x),float(y),e)==id);
            mouse(WM_LBUTTONDOWN,x,y);mouse(WM_LBUTTONUP,x,y);
        };
        auto cell=[&](int cmd,int col=0){return E::CellStart+2*K::Index(cmd)+col;};
        auto shot=[&](LPCWSTR name){RendererProbe::shot(r,name);a.RenderNow();CHECK(!RendererProbe::preview);};
        CHECK(m.Valid() && m.Lookup('J')==K::Straight && m.Lookup('4')==K::Marker);
        auto before=CaptureDocument(a.m_doc);
        CHECK(!ImmGetContext(a.m_hwnd));
        chord(K::settings);CHECK(e.Visible());shot(L"hint-keys.png");
        click(E::TabStart+6);
        mouse(WM_LBUTTONDOWN,2,3);mouse(WM_LBUTTONUP,2,3);
        CHECK(e.InPage(e.focus));
        chord(VK_RETURN);CHECK(e.recording==e.focus);click(E::Clear);CHECK(e.InPage(e.focus));
        chord(VK_DELETE);chord(VK_BACK);chord(VK_LEFT);chord(VK_UP);CHECK(e.InPage(e.focus));
        e.focus=-1;chord(VK_RETURN);CHECK(e.InPage(e.focus)&&e.page==6);
        a.ShortcutAction(E::TabStart+19);CHECK(e.page==6);
        e.focus=-1;chord(VK_DELETE);CHECK(e.InPage(e.focus));
        click(cell(K::PanTool));chord('Q');CHECK(e.conflict>=0);
        SendMessageW(a.m_hwnd,WM_SYSKEYDOWN,'G',1<<29);
        CHECK(e.draft.Lookup(K::alt|'G')==K::PanTool && e.recording==-1);
        click(E::Cancel);
        KeyMap roundTrip;CHECK(ReadKeyDocument(KeyDocument(m),roundTrip) && roundTrip.slots==m.slots);
        CHECK(!ExportKeys(L"key-test.ink",m) && ExportKeys(L"keys-test.JSON",m));
        auto locked=CreateFileW(L"keys-test.JSON",GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        CHECK(locked!=INVALID_HANDLE_VALUE && !ExportKeys(L"keys-test.JSON",e.draft));CloseHandle(locked);
        {std::ifstream f("keys-test.JSON",std::ios::binary);
         std::string json((std::istreambuf_iterator<char>(f)),{});
         CHECK(ReadKeyDocument(std::wstring(winrt::to_hstring(json)),roundTrip) && roundTrip.slots==m.slots);}
        CHECK(ExportKeys(L"keys-test.JSON",e.draft));
        PASS("key export only accepts JSON and preserves the old file on replacement failure");
        SavedKeys old{};old.defaults.theme=2;old.entries[0]={K::Straight,VK_F11,0};
        CHECK(RegSetKeyValueW(HKEY_CURRENT_USER,shortcutPath.c_str(),L"Shortcuts",REG_BINARY,&old,sizeof(old))==ERROR_SUCCESS);
        a.LoadShortcuts();CHECK(m.Lookup(VK_F11)==K::Straight && a.lesson.theme==2 && m.Valid());
        CHECK(a.SavePreferences(KeyMap{},{}));a.lesson.theme=0;
        PASS("IME detached, keyboard after blank/clear, Alt recording, conflict retry, JSON and prior preference migration");
        chord(K::settings);
        for(int group=0;group<K::categories;++group){
            click(E::TabStart+group);CHECK(e.page==group);
            for(int i=K::First(group);i<K::First(group+1);++i){
                CHECK(K::Index(K::entries[i].id)==i);
                CHECK(i-K::First(group)<9);
                for(int col=0;col<2;++col){
                    click(E::CellStart+2*i+col);CHECK(e.recording==2*i+col);
                    key(VK_ESCAPE);CHECK(e.Visible() && e.recording<0);
                }
            }
        }
        click(E::TabStart+3);click(cell(K::Straight));chord('E');
        CHECK(e.conflict==2*K::Index(K::Rubber) && m.Lookup('E')==K::Rubber);
        shot(L"hint-key-conflict.png");click(E::Swap);
        CHECK(e.draft.Lookup('J')==K::Rubber);key(VK_ESCAPE);
        CHECK(!e.Visible() && m.Lookup('J')==K::Straight && a.m_tool==ToolKind::Pen);
        chord(K::settings);click(E::TabStart+3);click(cell(K::Straight));
        chord(K::settings);CHECK(!e.note.empty() && e.recording>=0);
        chord(K::cs|'K');CHECK(e.recording<0);click(cell(K::Straight,1));chord(VK_F13);
        click(E::TabStart);click(cell(K::ExitSpecial));chord('A');
        click(cell(K::BlackInk));click(E::Clear);CHECK(!e.draft.Lookup('1'));
        click(cell(K::Rubber,1));chord(K::alt|'E');
        click(E::TabStart+2);click(cell(K::Private));chord(VK_F12);
        click(cell(K::SolveQuestion,1));chord(VK_F15);
        shot(L"hint-key-class.png");
        click(E::Save);CHECK(!e.Visible() && m.Valid());
        m.Reset();a.LoadShortcuts();CHECK(m.Lookup(VK_F13)==K::Straight && m.Lookup('1')==0);
        CHECK(m.Label(K::SolveQuestion)==L"Q / F15");
        chord('J');chord(K::ctrl|'K');chord(K::shift|'K');CHECK(a.lesson.mode==Mode::Write);
        chord(K::cs|'K');chord(K::cs|'K',true);CHECK(a.lesson.mode==Mode::Line);
        shot(L"hint-key-line.png");
        RenderState st{};st.keys=&m;st.lesson=&a.lesson;
        CHECK(st.CurrentHint().key==L"Ctrl+Shift+K / F13" && st.CurrentHint().actionKey==L"A");
        chord('B');CHECK(a.lesson.mode==Mode::Line);chord('A');CHECK(a.lesson.mode==Mode::Write);
        chord(K::alt|'E');CHECK(a.m_tool==ToolKind::Eraser);chord('A');
        chord(VK_F10);CHECK(!a.lesson.privateInk);chord(VK_F12);CHECK(a.lesson.privateInk);chord(VK_F12);
        chord(K::settings);click(E::Reset);click(E::Swap);click(E::Save);
        CHECK(m.Valid() && m.slots==K{}.slots && CaptureDocument(a.m_doc)==before);
        a.LoadShortcuts();CHECK(m.Lookup('J')==K::Straight && !m.Lookup(VK_F15));
        RegDeleteKeyW(HKEY_CURRENT_USER,shortcutPath.c_str());
        a.m_toastUntilMs=0;
        std::printf("[PASS] %d shortcuts, two slots, conflict, cancel, clear, reserve, reload, aliases, Alt, F10 and reset\n",K::count);
    }
    void hints(){
        auto& r=a.m_renderer;
        auto shot=[&](LPCWSTR name){RendererProbe::shot(r,name);a.RenderNow();CHECK(!RendererProbe::preview);};
        RenderState state{};state.lesson=&a.lesson;
        CHECK(state.CurrentHint().name==L"黑笔" && state.CurrentHint().key==L"1");
        CHECK(state.CurrentHint().actionKey.empty() && state.CurrentHint().action==L"钢笔");
        Stroke draft;state.activeStroke=&draft;CHECK(state.CurrentHint().actionKey==L"Esc");
        state.activeStroke=nullptr;state.invertedPen=state.interacting=state.isErasing=true;
        CHECK(state.CurrentHint().actionKey==L"Esc");state={};state.lesson=&a.lesson;
        key('J');shot(L"hint-line.png");
        CHECK(state.CurrentHint().key==L"J" && state.CurrentHint().actionKey==L"B");
        auto rect=RendererProbe::hint(r);CHECK(rect.top>r.ToolbarBottom() && rect.right>150);
        CHECK(r.HitTestHud(rect.left+10,rect.top+10)==-1);
        mouse(WM_LBUTTONDOWN,60,84);mouse(WM_MOUSEMOVE,390,280);
        CHECK(a.lesson.dragging && state.CurrentHint().actionKey==L"Esc");
        shot(L"hint-cancel.png");key(VK_ESCAPE);mouse(WM_LBUTTONUP,390,280);
        CHECK(a.lesson.mode==Mode::Line && !a.HasGesture() && a.m_doc.strokes.empty());
        key('F');shot(L"hint-focus.png");CHECK(RendererProbe::hint(r).top<r.ToolbarBottom());key('F');
        key('B');CHECK(a.lesson.mode==Mode::Write && a.m_tool==ToolKind::Pen);
        r.Resize(1000,750,1.5f);key('J');shot(L"hint-dpi.png");
        a.lesson.theme=1;shot(L"hint-dark.png");
        mouse(WM_RBUTTONDOWN,500,390);mouse(WM_MOUSEMOVE,500,285);
        CHECK(a.lesson.swipe==Lesson::Swipe::Up && a.lesson.mode==Mode::Line);
        shot(L"hint-up.png");mouse(WM_RBUTTONUP,500,285);
        CHECK(a.m_tool==ToolKind::Pen && a.lesson.mode==Mode::Write);
        mouse(WM_RBUTTONDOWN,500,390);a.lesson.menuAt=0;
        SendMessageW(a.m_hwnd,WM_TIMER,kTimerSideMenu,0);shot(L"hint-menu-dark.png");
        mouse(WM_RBUTTONUP,500,390);
        a.lesson.theme=0;
        mouse(WM_RBUTTONDOWN,500,390);a.lesson.menuAt=0;
        mouse(WM_MOUSEMOVE,435,267);CHECK(a.lesson.sector==8);shot(L"hint-menu.png");
        key(VK_ESCAPE);mouse(WM_RBUTTONUP,435,267);
        mouse(WM_RBUTTONDOWN,500,390);mouse(WM_MOUSEMOVE,350,390);
        shot(L"hint-swipe.png");
        mouse(WM_LBUTTONDOWN,350,390);mouse(WM_RBUTTONUP,350,390);
        CHECK(a.lesson.AwaitingLift() && !a.HasGesture());
        SendMessageW(a.m_hwnd,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(700,460));shot(L"hint-lift.png");
        mouse(WM_LBUTTONUP,700,460);
        CHECK(!a.lesson.AwaitingLift() && a.m_doc.strokes.empty());
        mouse(WM_RBUTTONDOWN,80,110);shot(L"hint-pending.png");
        mouse(WM_MOUSEMOVE,205,110);shot(L"hint-edge.png");
        key(VK_ESCAPE);mouse(WM_RBUTTONUP,205,110);
        r.Resize(1280,800,1);
        CHECK(!a.m_doc.dirty && !a.HasGesture());
        PASS("tool hint B/Esc, ink through hint, swipe preview, menu cancellation, focus, dark and high DPI");
    }
    void tutorial(){
        CHECK(!SeenGuide() && a.m_tour.Visible());
        auto& r=a.m_renderer;
        auto shot=[&](LPCWSTR name){RendererProbe::shot(r,name);a.RenderNow();CHECK(!RendererProbe::preview);};
        CHECK(a.m_tour.page==0);
        auto tool=a.m_tool;auto z=a.m_doc.camZ;
        key('Q');key(VK_F7);key('E');key('F');key(VK_DELETE);
        SendMessageW(a.m_hwnd,WM_SYSKEYDOWN,VK_F10,0);
        SendMessageW(a.m_hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),MAKELPARAM(410,350));
        mouse(WM_LBUTTONDOWN,100,200);mouse(WM_MOUSEMOVE,190,300);mouse(WM_LBUTTONUP,190,300);
        CHECK(a.m_tool==tool && !a.m_focusMode && !a.HasGesture() && a.m_doc.camZ==z);
        CHECK(!a.lesson.privateInk && a.lesson.mode==Mode::Write && !a.m_doc.dirty && a.m_doc.strokes.empty());
        CHECK(a.m_tour.page==0 && !SeenGuide());
        shot(L"tour-1.png");
        TutorialLayout layout(1280,800,1);
        int x=int(layout.x+layout.next.left+10),y=int(layout.y+layout.next.top+16);
        mouse(WM_LBUTTONDOWN,x,y);mouse(WM_LBUTTONUP,120,120);CHECK(!a.m_tour.page);
        mouse(WM_LBUTTONDOWN,x,y);SendMessageW(a.m_hwnd,WM_SIZE,0,MAKELPARAM(1280,800));
        mouse(WM_LBUTTONUP,x,y);CHECK(!a.m_tour.page && !a.m_tour.Captured());
        r.Resize(1280,800,1);
        mouse(WM_LBUTTONDOWN,x,y);mouse(WM_LBUTTONUP,x,y);CHECK(a.m_tour.page==1);
        key(VK_LEFT);CHECK(!a.m_tour.page);
        key(VK_RIGHT);shot(L"tour-2.png");
        key(VK_SPACE);shot(L"tour-3.png");
        key(VK_NEXT);CHECK(a.m_tour.page==3 && !SeenGuide());shot(L"tour-4.png");
        key(VK_TAB);key(VK_RETURN);CHECK(!a.m_tour.Visible() && SeenGuide());
        a.OpenTutorial(true);CHECK(!a.m_tour.Visible());
        shot(L"tour-tools.png");
        a.lesson.theme=1;r.MarkDryDirty();shot(L"tour-dark.png");
        a.lesson.theme=0;r.MarkDryDirty();
        r.Resize(1000,740,1.25f);shot(L"tour-wrap.png");
        r.Resize(660,670,1.5f);key(VK_F1);CHECK(!a.m_tour.page);
        shot(L"tour-small.png");key(VK_ESCAPE);CHECK(!a.m_tour.Visible());
        RegDeleteKeyW(HKEY_CURRENT_USER,guideKey.c_str());a.OpenTutorial(true);
        TutorialLayout compact(660,670,1.5f);
        x=int(compact.x+compact.scale*(compact.skip.left+15));
        y=int(compact.y+compact.scale*(compact.skip.top+15));
        mouse(WM_LBUTTONDOWN,x,y);mouse(WM_LBUTTONUP,x,y);
        CHECK(!a.m_tour.Visible() && SeenGuide() && !a.m_doc.dirty);
        RegDeleteKeyW(HKEY_CURRENT_USER,guideKey.c_str());
        r.Resize(1280,800,1);
        PASS("tour first use, completion, skip, replay, no input leakage, resize cancellation and compact DPI");
    }
    void agentTest(){
        auto& r=a.m_renderer;auto& preview=a.m_proposal;
        auto click=[&](int id){
            CHECK(preview.Visible());a.RenderNow();
            AgentLayout layout(float(r.Width()),float(r.Height()),r.DpiScale(),preview);
            auto rect=layout.Button(id);
            int x=int(layout.x+layout.scale*(rect.left+10)),y=int(layout.y+layout.scale*(rect.top+10));
            mouse(WM_LBUTTONDOWN,x,y);mouse(WM_LBUTTONUP,x,y);
        };
        auto send=[&](std::wstring text){
            COPYDATASTRUCT cd{AgentPreview::tag,DWORD(2*text.size()),text.data()};
            return SendMessageW(a.m_hwnd,WM_COPYDATA,0,LPARAM(&cd));
        };
        const auto before=CaptureDocument(a.m_doc);
        auto request=LR"({"action":"write","text":"计算 ∫₀¹ x² dx。" })";
        CHECK(send(request)==0 && !preview.Visible());
        a.m_agentEnabled=true;
        for(auto json:{LR"({"action":"delete"})",LR"({"action":"configure","key":"no"})",
            LR"({"action":"configure","theme":true})",LR"({"action":"configure","shortcuts":{"直线工具":"Q"}})",
            LR"({"action":"configure","shortcuts":{"直线工具":"Alt+F4"}})",LR"({"action":"configure","width":61})",
            LR"({"action":"write","text":" "})",LR"({"action":"write","text":"test","privateInk":false})",L"{"})
            CHECK(send(json)==2 && !preview.Visible());
        a.OpenShortcuts();CHECK(send(request)==2);key(VK_ESCAPE);
        CHECK(!a.m_agentEnabled);a.m_agentEnabled=true;
        CHECK(send(request)==1 && preview.Visible() && preview.external && send(request)==2);
        a.lesson.repaintStudent=true;a.RenderNow();
        key('J');CHECK(a.lesson.mode==Mode::Write);key(VK_ESCAPE);
        CHECK(!preview.Visible() && before==CaptureDocument(a.m_doc));
        a.DoCommand(InkApp::Private);
        CHECK(send(request)==1);click(AgentPreview::Apply);
        CHECK(a.m_doc.strokes.size()==4 && a.m_doc.strokes.back().teacher && a.m_selected.size()==1);
        a.Undo();a.DoCommand(InkApp::Private);a.m_agentEnabled=false;
        PASS("local agent opt-in, restricted fields, conflicts, duplicate, student pixels, private insertion and undo");
        p.TestSize(442,900);
        js(LR"js(
        $('write').click();$('input').value='出一道求最值的题';$('ask').click()
        let waitCard=setInterval(()=>{if(!busy&&document.querySelector('.proposal textarea')){clearInterval(waitCard);post('pass')}},50)
        )js");
        js(L"document.querySelector('.proposal input').value='二次函数 · 区间最值';post('pass')");
        panelShot(L"hint-agent-panel.png");
        js(L"document.querySelector('.proposal button').click();post('pass')");Pump(150);
        CHECK(preview.Visible() && !preview.external && preview.write && a.m_doc.strokes.size()==3);
        RendererProbe::shot(r,L"hint-agent-write.png");a.RenderNow();
        click(AgentPreview::Apply);
        CHECK(a.m_doc.strokes.size()==4 && !a.m_doc.strokes.back().teacher && a.m_selected.size()==1);
        auto card=a.m_doc.strokes.back().image;CHECK(card && card->w==1280 && card->h>200);
        a.Undo();CHECK(a.m_doc.strokes.size()==3);p.Show(a.m_hwnd);Pump(100);
        js(LR"js(
        $('configure').click();$('input').value='钢笔改紫色，宽度 4.5，开启参考线，框题备用键 F15';$('ask').click()
        let waitConfig=setInterval(()=>{if(!busy&&document.querySelectorAll('.proposal button').length===2){clearInterval(waitConfig);post('pass')}},50)
        )js");
        p.TestSize(324,480);Pump(120);
        js(L"if(document.body.scrollWidth<=innerWidth && $('scroll').scrollWidth<=$('scroll').clientWidth)post('pass')");
        p.TestSize(442,900);Pump(120);
        js(L"document.querySelectorAll('.proposal button')[1].click();post('pass')");Pump(100);
        CHECK(preview.Visible() && !preview.write);
        RendererProbe::shot(r,L"hint-agent-settings.png");a.RenderNow();
        key(VK_ESCAPE);CHECK(!preview.Visible() && a.m_defaults==PenDefaults{});
        auto oldColor=a.m_doc.strokes[0].argb;a.m_selected.insert(0);
        js(L"document.querySelectorAll('.proposal button')[1].click();post('pass')");Pump(100);
        click(AgentPreview::Apply);
        CHECK(a.m_activePreset==1 && a.lesson.guide && a.m_currentWidth==4.5f && a.m_doc.strokes[0].argb==oldColor);
        CHECK(!a.m_keys.Lookup(VK_F7) && a.m_keys.Lookup(VK_F15)==KeyMap::SolveQuestion);
        a.SelectPreset(0);a.lesson.guide=false;a.m_keys.Reset();a.LoadShortcuts();
        CHECK(a.m_activePreset==1 && a.lesson.guide && a.m_currentWidth==4.5f && a.m_keys.Lookup(VK_F15)==KeyMap::SolveQuestion);
        p.Show(a.m_hwnd);Pump(100);
        js(L"if($('pickKeys').textContent==='Q / F15')post('pass')");
        CHECK(a.SavePreferences(KeyMap{},{}));RegDeleteKeyW(HKEY_CURRENT_USER,shortcutPath.c_str());
        a.SelectPreset(0);a.lesson.guide=false;
        PASS("AI write and configure: independent text requests, editable preview, cancel, commit, selected ink preserved, persisted preferences and panel key sync");
    }
    void writerTest(){
        auto& d=a.m_doc;
        auto initial=d.strokes.size();
        CHECK(agent::Key(L"PageUp")==VK_PRIOR && agent::Key(L"Delete")==VK_DELETE);
        CHECK(agent::Key(L"Ctrl+Left")==(KeyMap::ctrl|VK_LEFT));
        ++a.m_agentRun;a.m_agentEnabled=true;
        std::vector<unsigned char> image;
        auto available=[&](const std::wstring& json){
            try{a.BoardOperation(json,image,true);return true;}catch(...){return false;}
        };
        auto checkView=[&](int theme){
            a.lesson.theme=theme;CHECK(available(LR"({"action":"inspect"})"));
            auto data=std::string(reinterpret_cast<char*>(image.data()),image.size());auto im=DecodePng(data);
            CHECK(im && im->pixels[0]<100);
            const auto v=a.m_view;
            auto offset=[&](float y){return (size_t((y-v.y)*im->h/v.h)*im->w+size_t((300-v.x)*im->w/v.w))*4;};
            CHECK(im->pixels.at(offset(250))>200 && im->pixels.at(offset(300))<100);
        };
        checkView(1);checkView(2);a.lesson.theme=0;
        auto sample=LR"json({"answers":[{"box":[150,100,930,500],"text":"𝑥\t + 3"},{"box":[300,510,950,980],"text":"e^{-\\frac{x^2}{2}}_{i}","formula":true}],"paths":null})json";
        auto plan=handwriting::Compose(handwriting::J::Parse(sample),a.ViewNow());CHECK(!plan.empty());
        plan.front().baseWidth=10001;CHECK(!a.CheckEdit({},plan).empty());
        CHECK(available(LR"({"action":"inspect"})"));
        auto north=a.m_viewId;
        CHECK(available(L"{\"action\":\"navigate\",\"page\":null,\"dx\":null,\"view\":\""+north+L"\"}"));
        auto prev=d.strokes[1].samples[0].y;
        a.SpaceAt(280,30,false,true);CHECK(d.strokes[1].samples[0].y==prev && d.strokes[2].samples[0].y==480);
        a.Undo();CHECK(d.strokes[2].samples[0].y==450);
        auto save=a.m_defaults;
        CHECK(a.PreviewAgent(LR"({"action":"configure","color":"荧光笔","width":null})",true).empty());
        a.AgentAction(AgentPreview::Apply);CHECK(a.m_activePreset==3);
        CHECK(a.PreviewAgent(LR"({"action":"configure","pen":"粉笔","shortcuts":{"AI 框选解题":""}})",true).empty());
        a.AgentAction(AgentPreview::Apply);a.LoadShortcuts();
        CHECK(a.lesson.pen==2 && a.m_activePreset==0 && a.m_keys.Label(KeyMap::SolveQuestion).empty());
        CHECK(a.SavePreferences(KeyMap{},save));a.lesson.pen=0;RegDeleteKeyW(HKEY_CURRENT_USER,shortcutPath.c_str());
        PASS("dark board contrast and private pixel isolation, private gap, null fields, math UTF-16 and preferences reload");
        auto& r=a.m_renderer;RendererProbe::unhook(r);
        a.ToggleProject();a.RenderNow();
        ++a.m_agentRun;a.m_agentEnabled=true;
        std::ofstream("mcp.start")<<GetCurrentProcessId();
        for(int i=0;i<700 && !std::filesystem::exists("mcp.done");++i)Pump(20);
        CHECK(std::filesystem::exists("mcp.done") && !a.m_agentEnabled && d.strokes.size()==initial);
        PASS("external MCP screenshot, overlay, write, stale view rejection, undo, settings and stop");
        js(L"$('autonomous').click();$('input').value='写出最值解答';$('ask').click();post('pass')");
        for(int i=0;i<200 && !a.m_task.empty();++i)Pump(30);
        Pump(150);
        CHECK(a.m_round==2 && a.m_task.empty() && d.strokes.size()>initial+15 && !d.strokes.back().image);
        auto n=d.strokes.size();
        RendererProbe::shot(r,L"hint-handwriting.png");a.RenderNow();
        auto revision=a.m_revision;
        a.ToggleProject(false);a.lesson.frozen=true;
        key(VK_F11);CHECK(a.m_play.Active() && a.m_play.paused);a.RenderNow();
        key(VK_SPACE);CHECK(a.m_play.paused);
        key(VK_RIGHT);CHECK(!a.m_play.position);
        key(VK_F9);CHECK(a.m_play.Active() && !a.m_play.paused && !a.lesson.frozen);a.RenderNow();
        key(VK_SPACE);CHECK(a.m_play.paused);Pump(100);CHECK(!a.m_play.position);
        key(VK_RIGHT);CHECK(a.m_play.position==1);key(VK_LEFT);CHECK(a.m_play.position==0);
        BYTE ctrl[256]{};ctrl[VK_CONTROL]=128;SetKeyboardState(ctrl);
        SendMessageW(a.m_hwnd,WM_KEYDOWN,VK_SPACE,0);CHECK(a.m_play.paused);
        SendMessageW(a.m_hwnd,WM_KEYDOWN,VK_UP,0);CHECK(a.m_playSpeed==1);
        a.ReplayStep(true,true);CHECK(a.m_play.position>1);a.ReplayStep(false,true);CHECK(!a.m_play.position);
        key(VK_UP);CHECK(a.m_playSpeed==2);key(VK_SPACE);Pump(550);CHECK(a.m_play.position>0);
        key(VK_ESCAPE);CHECK(!a.m_play.Active() && a.m_revision==revision && d.strokes.size()==n);
        a.ToggleProject();
        a.lesson.covers={{0,0,10,10}};CHECK(!a.AgentAvailable());a.lesson.covers.clear();
        a.lesson.privateInk=true;CHECK(!a.AgentAvailable());a.lesson.privateInk=false;
        a.UndoRun();CHECK(d.strokes.size()==initial);
        PASS("vision loop: native strokes, normalized placement, re-observation and replay without mutation");
        js(L"$('input').value='延迟写入';$('ask').click();post('pass')");Pump(140);
        CHECK(!a.m_task.empty());key(VK_ESCAPE);Pump(900);
        CHECK(a.m_task.empty() && !a.m_writer && d.strokes.size()==initial);
        js(L"$('chat').click();post('pass')");
        PASS("takeover cancels delayed answer");
        js(L"$('autonomous').click();$('zones').checked=true;$('autoPlay').checked=true;$('input').value='限定测试';$('ask').click();post('pass')");
        Pump(120);CHECK(a.lesson.pickingArea==1);
        mouse(WM_LBUTTONDOWN,200,200);mouse(WM_MOUSEMOVE,400,360);mouse(WM_LBUTTONUP,400,360);
        CHECK(a.lesson.pickingArea==2 && !a.m_writer);a.RenderNow();
        mouse(WM_LBUTTONDOWN,700,200);mouse(WM_MOUSEMOVE,1100,500);mouse(WM_LBUTTONUP,1100,500);
        CHECK(!a.lesson.pickingArea && a.m_allowed);
        for(int i=0;i<220 && !a.m_task.empty();++i)Pump(20);
        CHECK(a.m_task.empty() && a.m_round==3 && d.strokes.size()>initial && a.m_play.Active());
        for(size_t i=initial;i<d.strokes.size();++i)CHECK(d.strokes[i].bounds.left>=700 && d.strokes[i].bounds.right<=1100);
        key(VK_ESCAPE);a.UndoRun();CHECK(d.strokes.size()==initial);
        p.Show(a.m_hwnd);Pump(80);js(L"$('chat').click();post('pass')");
        PASS("two-region redaction, out-of-bounds rejected, automatic repair, replay on completion and undo");
    }
    void run(){
        RegDeleteKeyW(HKEY_CURRENT_USER,guideKey.c_str());
        CHECK(a.Init(GetModuleHandleW(nullptr),SW_SHOWNOACTIVATE));
        ShowWindow(a.m_hwnd,SW_HIDE);
        a.m_renderer.Resize(1280,800,1);
        a.m_doc={};tutorial();shortcutTest();hints();
        auto& d=a.m_doc;d={};d.paper=PaperKind::Plain;
        d.strokes.push_back(Line({240,250},{560,250},10,0xff000000));
        d.strokes.push_back(Line({240,300},{560,300},10,0xffff0000));
        d.strokes.back().teacher=true;
        d.strokes.push_back(Line({240,450},{560,450},10,0xff000000));
        a.m_renderer.MarkDryDirty();a.RenderNow();
        std::wstring error;std::vector<unsigned char> png;
        CHECK(CaptureQuestionPng(a.m_renderer,d,{200,200,600,400},png,error));
        auto encoded=ai::Encode(png);
        CHECK(!encoded.empty() && !CaptureQuestionPng(a.m_renderer,d,{200,280,600,330},png,error));
        PASS("in-memory PNG, private-only area rejected");
        ai::Settings s;s.model=L"mock-vision";s.key=L"secret-test-key";
        for(auto url:{L"http://example.org/v1",L"https://u:p@example.org",L"https://example.org?key=1",L"file:///bad"}){
            s.base=url;CHECK(!ai::Validate(s).empty());
        }
        s.base=root;
        CHECK(ai::Save(s));ai::Settings saved;CHECK(ai::Load(saved) && s.key==saved.key && s.base==saved.base);
        CHECK(ai::Forget() && !ai::Load(saved));
        PASS("DPAPI round trip, clear, reject credentials in URL and remote HTTP");
        for(auto api:{L"chat",L"responses",L"gemini",L"claude"})for(bool stream:{false,true}){
            s.api=api;s.stream=stream;s.base=root;
            if(s.api==L"chat")s.base+=L"/chat/completions";
            auto task=ai::Ask(s,encoded,{{L"原题",L"答案"}},L"核对");
            bool partial=false;
            for(int i=0;i<1000;++i){
                auto res=task->Read();
                if(res.done)break;
                if(!res.text.empty())partial=true;
                Sleep(10);
            }
            auto res=task->Read();
            if(!res.error.empty())std::printf("Error: %s\n",winrt::to_string(res.error).c_str());
            CHECK(res.done && res.error.empty() && res.text.starts_with(L"答案") && (!stream || partial));
            std::printf("[PASS] %ls %s with image and history\n",api,stream?"UTF-8 SSE":"JSON");
        }
        s.api=L"chat";s.base=root+L"/text";
        auto text=ai::Ask(s,{}, {},L"画图");
        for(int i=0;i<500 && !text->Read().done;++i)Sleep(10);
        CHECK(text->Read().text==L"Text OK");
        PASS("standalone text request contains no image, null error handled");

        for(auto path:{L"/invalid",L"/redirect"}){
            s.base=root+path;auto task=ai::Ask(s,encoded,{},L"test");
            for(int i=0;i<500 && !task->Read().done;++i)Sleep(10);
            auto e=task->Read().error;
            CHECK(e.starts_with(L"HTTP ") && e.find(s.key)==std::wstring::npos);
        }
        for(auto path:{L"/diagnostic/http",L"/diagnostic/json"}){
            s.base=root+path;auto task=ai::Ask(s,{}, {},L"test");
            for(int i=0;i<500 && !task->Read().done;++i)Sleep(10);
            auto e=task->Read().error;
            CHECK(e.find(L"思考")!=std::wstring::npos && e.find(s.key)==std::wstring::npos &&
                  e.find(L"private-input")==std::wstring::npos);
        }
        PASS("HTTP and JSON diagnostics classify reasoning settings without echoing credentials or input");
        for(auto what:{L"nulls",L"max",L"safety"}){
            s.base=root+L"/edge/"+what;auto task=ai::Ask(s,{}, {},L"test");
            for(int i=0;i<500 && !task->Read().done;++i)Sleep(10);
            auto result=task->Read();CHECK(result.done);
            if(what==std::wstring(L"nulls"))CHECK(result.text==L"ok!." && result.error.empty());
            else if(what==std::wstring(L"max"))CHECK(result.text==L"ok" && result.error.find(L"长度")!=std::wstring::npos);
            else CHECK(result.error.find(L"安全")!=std::wstring::npos);
        }
        PASS("SSE null slots, nullable reasoning, wrong parts type, Gemini MAX_TOKENS and SAFETY");
        PASS("HTTP 401 and redirect rejection, no raw server error or key");
        CHECK(!a.LessonKey('Q',true,true,false) && !a.LessonKey('Q',false,true,false));
        CHECK(a.LessonKey('Q',false,false,true) && a.lesson.mode==Mode::Write);
        key('Q');CHECK(a.lesson.mode==Mode::Write);
        for(int i=0;i<800 && !p.Ready();++i)Pump(20);
        CHECK(p.Ready());
        js(L"$('deepseek').click();if($('model').value==='deepseek-flash'&&$('base').value==='https://api.deepseek.com')post('pass')");
        p.TestSize(324,480);Pump(140);
        js(L"if($('setup').scrollWidth<=$('setup').clientWidth && $('deepseek').getAttribute('aria-pressed')==='true')post('pass')");
        p.TestSize(442,940);panelShot(L"tour-ai-setup.png");
        js(L"if(!$('setup').hidden&&!$('key').value){$('base').value='"+root+
           L"/ui';$('key').value='secret-test-key';$('model').value='mock-vision';$('save').click();post('pass')}");
        Pump(150);CHECK(ai::Load(saved) && saved.base==root+L"/ui");
        js(L"if($('setup').hidden&&!$('key').value&&!config.key){$('mode').value='启发提示';$('limit').value='初中几何';prefs();post('pass')}");
        Pump(150);CHECK(ai::Load(saved) && saved.mode==L"启发提示" && saved.limit==L"初中几何");
        p.TestSize(324,480);Pump(140);
        js(L"if($('scroll').scrollWidth<=$('scroll').clientWidth && document.body.scrollWidth<=innerWidth)post('pass')");
        p.TestSize(442,810);panelShot(L"tour-ai.png");
        js(L"$('input').focus();$('input').dispatchEvent(new KeyboardEvent('keydown',{key:'F7',bubbles:true}));post('pass')");
        Pump(60);CHECK(a.lesson.mode==Mode::Write);
        js(L"document.body.dispatchEvent(new KeyboardEvent('keydown',{key:'F7',bubbles:true}));post('pass')");
        Pump(80);CHECK(a.lesson.mode==Mode::Solve);key(VK_ESCAPE);
        p.Show(a.m_hwnd);Pump(100);
        PASS("tablet F7 works in assistant outside text fields and is isolated from typing");
          CHECK(!a.lesson.privateInk);
          js(LR"js(
            for(let [node,flags] of [[$('input'),{}],[$('mode'),{}],[document.body,{ctrlKey:true}],
                [document.body,{repeat:true}],[document.body,{isComposing:true}]])
              node.dispatchEvent(new KeyboardEvent('keydown',{key:'F10',bubbles:true,...flags}))
            post('pass')
          )js");
          Pump(50);CHECK(!a.lesson.privateInk);
          auto panelF10=[&]{js(L"document.body.dispatchEvent(new KeyboardEvent('keydown',{key:'F10',bubbles:true}));post('pass')");Pump(60);};
          panelF10();CHECK(a.lesson.privateInk);panelF10();CHECK(!a.lesson.privateInk);
          SendMessageW(a.m_hwnd,ai::ClassKeyMessage,'J',0);CHECK(a.lesson.mode==Mode::Write);
          PASS("panel classroom whitelist, text, select, modifiers, IME composition, repeat and native check");
        PASS("WebView2 setup, no key echo, modes and solver constraints");
        js(LR"js(
         (()=>{
           const body=document.createElement('div')
           format(body,'### 求 $f(x)$ 极值\n**导数 ' + '\\(x*3\\)**',true)
           if(body.querySelectorAll('strong math').length!==2)return
           format(body,'甲 $50，乙 $80。公式 \\(x^3\\)\\n```inkplot\n{"title":',false)
           if(body.querySelectorAll("math").length!==1||body.textContent.includes("title"))return
           format(body,'```inkplot\n{}\n```\n最后一段 \\(x^2\\)',true)
           if(!body.querySelector("math")||!body.textContent.includes("最后一段"))return
           post('pass')
         })()
        )js");
        PASS("currency, MathML in headings and bold text, partial formulas, incomplete plot block and trailing prose");
        std::ifstream file("plot_cases.json",std::ios::binary);
        std::string cases(std::istreambuf_iterator<char>(file),{});
        CHECK(!cases.empty());
        js(L"(()=>{const cases="+std::wstring(winrt::to_hstring(cases))+LR"js(;
         for(const [name,spec] of Object.entries(cases)){
           const chart=document.createElement('canvas')
           const times=[]
           for(let j=0;j<21;j++){
             const start=performance.now()
             drawPlot(chart,spec)
             chart.getContext('2d').getImageData(0,0,chart.width,chart.height)
             times.push(performance.now()-start)
           }
           const cold=times.shift();times.sort((a,b)=>a-b)
           const start=performance.now(),png=chart.toDataURL().split(',')[1]
           post('bench',{name,cold,median:times[10],p95:times[18],encode:performance.now()-start,png})
         }
         post('pass')
        })())js");
        PASS("WebView2 plotted four real parameter sets plus cardioid and ellipse");
        a.ToggleProject(false);RendererProbe::hook(a.m_renderer);a.RenderNow();
        auto before=RendererProbe::frames;
        key('J');a.RenderNow();
        mouse(WM_RBUTTONDOWN,520,340);mouse(WM_MOUSEMOVE,455,340);a.RenderNow();
        mouse(WM_LBUTTONDOWN,455,340);mouse(WM_RBUTTONUP,520,340);
        CHECK(a.lesson.AwaitingLift());a.RenderNow();
        mouse(WM_LBUTTONUP,520,340);mouse(WM_RBUTTONDOWN,520,340);
        a.lesson.menuAt=0;SendMessageW(a.m_hwnd,WM_TIMER,kTimerSideMenu,0);a.RenderNow();
        mouse(WM_RBUTTONUP,520,340);key('B');
        CHECK(RendererProbe::frames==before);
        // Force a public repaint while the menu is visible for pixel isolation.
        mouse(WM_RBUTTONDOWN,520,340);a.lesson.menuAt=0;
        SendMessageW(a.m_hwnd,WM_TIMER,kTimerSideMenu,0);
        a.lesson.repaintStudent=true;a.RenderNow();mouse(WM_RBUTTONUP,520,340);
        CHECK(RendererProbe::frames==before+1);
        PASS("swipe, lift guard, tool hint and side menu invisible to student, pixel comparison passed");
        auto frames=RendererProbe::frames;
        key(VK_F1);CHECK(a.m_tour.Visible());a.RenderNow();
        CHECK(RendererProbe::frames==frames && !d.dirty);
        a.lesson.repaintStudent=true;a.RenderNow();CHECK(RendererProbe::frames==frames+1);
        key(VK_ESCAPE);CHECK(!a.m_tour.Visible());RegDeleteKeyW(HKEY_CURRENT_USER,guideKey.c_str());
        js(L"if($('limit').value==='初中几何'&&!$('board').hidden)post('pass')");
        key('Q');CHECK(a.lesson.mode==Mode::Solve);
        key(VK_F1);key(VK_ESCAPE);CHECK(a.lesson.mode==Mode::Write);
        RegDeleteKeyW(HKEY_CURRENT_USER,guideKey.c_str());
        PASS("tutorial disarms send-on-release, preserves AI constraints and fits narrow panel");
        PASS("tutorial is invisible to students, projector pixels unchanged");
        select(205,204);select(600,400,true);key('Q');mouse(WM_LBUTTONDOWN,1450,200);mouse(WM_LBUTTONUP,1600,400);
        a.lesson.covers={{210,230,300,340}};
        key('Q');mouse(WM_LBUTTONDOWN,200,200);mouse(WM_LBUTTONUP,600,400);
        a.lesson.covers.clear();
        CHECK(RendererProbe::frames && !d.dirty);
        PASS("shortcut chords, repeat, Esc, tiny, off-board and covered selections, no projector overlay");
        tablet();
        js(L"let waitAnswer=setInterval(()=>{if(!busy&&document.querySelector('math')&&!document.querySelector('.body i')&&$('preview').naturalWidth===800){clearInterval(waitAnswer);post('pass')}},50)");
        a.RenderNow();CHECK(!d.dirty);p.TestSize(442,920);panelShot(L"tour-ai-answer.png");
        js(L"$('input').value='核对';$('ask').click();let waitFollow=setInterval(()=>{if(document.querySelectorAll('math').length==2){clearInterval(waitFollow);post('pass')}},50)");
        PASS("Q drag sends exactly one public crop, real panel rendered MathML and treated markup literally, follow-up");
        js(LR"js(
         const canvas=document.querySelector('canvas')
         let safe=false;try{expression('window.alert(1)','x')}catch{safe=true}
         const reverse=document.createElement('canvas')
         drawPlot(reverse,{x:[-1,2],y:[-1,2],regions:[{var:'y',range:[0,1],low:'y',high:'sqrt(y)'}]})
         if(canvas && canvas.width===1280&&safe&&expression('-x^2+2*sqrt(x)','x')(4)===-12&&
          !$('thread').textContent.includes('internal')&&reverse.width===1280)post('pass')
        )js");
        js(LR"js(
         (()=>{
           const original=document.execCommand
           let copied=''
           try{
             document.execCommand=cmd=>{copied=document.activeElement.value;return cmd==='copy'}
             document.querySelector('.answer .plain').click()
           }finally{document.execCommand=original}
           if(copied.includes('答案')&&!copied.includes('inkplot'))post('pass')
         })()
        )js");
        PASS("copy action supplies plain answer without plot code (mock clipboard)");
        mouse(WM_LBUTTONDOWN,800,350);CHECK(a.HasGesture());
        js(L"document.querySelector('.plot .primary').click();post('pass')");Pump(100);
        CHECK(d.strokes.size()==3 && a.m_toastText.find(L"手势")!=std::wstring::npos);
        key(VK_ESCAPE);CHECK(!a.HasGesture());
        js(L"if(!$('notice').hidden&&document.querySelector('.plot .primary'))post('pass')");
        PASS("busy gesture refused insertion with feedback, plot available for retry");
        a.DoCommand(InkApp::Private);
        js(L"document.querySelector('.plot .primary').click();post('pass')");
        Pump(180);CHECK(d.strokes.size()==4 && d.strokes.back().teacher && d.strokes.back().image && a.m_selected.size()==1);
        a.RenderNow();a.Undo();CHECK(d.strokes.size()==3);
        a.DoCommand(InkApp::Private);p.Show(a.m_hwnd);Pump(80);
        js(L"document.querySelector('.plot .primary').click();post('pass')");
        Pump(180);CHECK(d.strokes.size()==4 && !d.strokes.back().teacher && d.strokes.back().image);
        a.Undo();CHECK(d.strokes.size()==3);
        PASS("integral plot, reverse slicing, math parser, private and public insertion, selection, undo");
        p.Show(a.m_hwnd);Pump(80);
        agentTest();writerTest();
        CHECK(!p.Submit(a.m_hwnd,{}));
        js(L"window.oldGeneration=generation;post('pass')");
        p.ChangeDocument();CHECK(p.Ready());p.Show(a.m_hwnd);Pump(100);
        js(L"if(!$('thread').childElementCount&&!$('preview').hasAttribute('src')&&$('input').value==='')post('pass')");
        js(L"post('insert',{generation:window.oldGeneration,png:canvas.toDataURL().split(',')[1]});post('pass')");
        Pump(80);CHECK(d.strokes.size()==3);
        PASS("warm document transition removed teacher screenshot and conversation");
        js(L"$('settings').click();setTimeout(()=>{$('base').value='https://example.invalid/v1';$('save').click();post('pass')},100)");
        Pump(200);CHECK(ai::Load(saved) && saved.base==root+L"/ui");
        PASS("changed host cannot reuse previous key");
        js(L"$('slot').value='1';$('slot').onchange();post('pass')");Pump(120);
        js(L"if(!$('key').value&&!config.hasKey){$('qwen').click();if($('model').value==='qwen-vl-plus'){$('gemini').click();if($('api').value==='gemini')post('pass')}}");
        js(L"$('deepseek').click();$('effort').value='high';$('key').value='fake';$('save').click();post('pass')");Pump(150);
        ai::Profiles profiles;CHECK(ai::ReadProfiles(profiles) && profiles.active==1 && profiles.slots[1]->effort==L"high" && profiles.slots[0]->base==root+L"/ui");
        js(L"$('settings').click();post('pass')");Pump(120);
        js(L"$('slot').value='0';$('slot').onchange();post('pass')");Pump(120);
        js(L"if(!$('key').value&&config.hasKey){$('save').click();post('pass')}");Pump(150);
        CHECK(ai::Load(saved) && saved.key==L"secret-test-key" && saved.base==root+L"/ui");
        PASS("5 profile slots, preset buttons, effort persistence and no cross-profile key reuse");
        p.Reset();s.base=root+L"/slow";CHECK(ai::Save(s));
        select(600,400);
        p.Show(a.m_hwnd,true);
        for(int i=0;i<600 && !std::filesystem::exists("started");++i)Pump(20);
        CHECK(std::filesystem::exists("started"));
        PASS("settings during cold start does not swallow pending image");
        ai::testCancelDelayMs=850;
        double start=NowMs();key(VK_ESCAPE);CHECK(!p.Cancel() && NowMs()-start<200);
        auto elapsed=NowMs()-start;
        for(int i=0;i<100 && !ai::testInCleanup;++i)Pump(5);
        CHECK(ai::testInCleanup);ai::testCancelDelayMs=0;
        key('J');a.RenderNow();CHECK(a.lesson.mode==Mode::Line && ai::testInCleanup);key('B');
        std::printf("[PASS] Cancel %.2f ms, canvas responsive during 850ms worker cleanup\n",elapsed);
        Pump(150);js(L"if(!busy&&document.querySelector('.byline').textContent==='已停止')post('pass')");
        start=NowMs();p.Reset();CHECK(NowMs()-start<700);
        PASS("slow request cancelled from canvas and panel disposed without waiting");
        std::filesystem::remove("started");
        select(600,400);
        for(int i=0;i<600 && !std::filesystem::exists("started");++i)Pump(20);
        CHECK(std::filesystem::exists("started"));
        start=NowMs();SendMessageW(a.m_hwnd,WM_CLOSE,0,0);
        CHECK(!IsWindow(a.m_hwnd) && NowMs()-start<1500);
        std::printf("[PASS] direct close during active request returned in %.1f ms\n",NowMs()-start);
        CHECK(ai::Forget());
    }
};
}
int wmain(int argc,wchar_t** argv){
    if(argc!=2)return 2;
    setvbuf(stdout,nullptr,_IONBF,0);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    ink::InkRegression test;test.root=std::wstring(L"http://127.0.0.1:")+argv[1];test.run();
}
