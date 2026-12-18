#include "pdf_io.h"
#include <unordered_map>
#include <cstdio>
#include <filesystem>
#include <commdlg.h>
#include <atomic>
// Exercise native clipboard encoding and key dispatch without changing the system clipboard.
namespace {
std::unordered_map<UINT,HANDLE> fake;
POINTER_PEN_INFO penPacket{};
BOOL WINAPI QueryType(UINT32,POINTER_INPUT_TYPE* type){*type=PT_PEN;return TRUE;}
BOOL WINAPI QueryPen(UINT32,POINTER_PEN_INFO* info){*info=penPacket;return TRUE;}
int reply=IDNO,confirmations=0;
int WINAPI Confirm(HWND,LPCWSTR,LPCWSTR,UINT){++confirmations;return reply;}
std::wstring outputName;
BOOL WINAPI PdfDialog(OPENFILENAMEW* dlg){
    return !outputName.empty() && !wcscpy_s(dlg->lpstrFile,dlg->nMaxFile,outputName.c_str());
}
std::atomic_bool started{};
HANDLE helper=nullptr;
std::vector<std::wstring> scratch;

BOOL WINAPI StartClip(HWND){return TRUE;}
BOOL WINAPI EndClip(){return TRUE;}
BOOL WINAPI ClearClip(){for(auto item:fake)GlobalFree(item.second);fake.clear();return TRUE;}
HANDLE WINAPI PutClip(UINT t,HANDLE h){return fake[t]=h;}
HANDLE WINAPI GetClip(UINT t){return fake.contains(t)?fake[t]:nullptr;}
BOOL WINAPI CheckClip(UINT t){return fake.contains(t);}
}
#define OpenClipboard StartClip
#define CloseClipboard EndClip
#define EmptyClipboard ClearClip
#define SetClipboardData PutClip
#define GetClipboardData GetClip
#define IsClipboardFormatAvailable CheckClip
#define GetPointerType QueryType
#define GetPointerPenInfo QueryPen
#define MessageBoxW Confirm
#define GetSaveFileNameW PdfDialog
#include "test_app.h"
#undef GetSaveFileNameW
#undef MessageBoxW
#undef GetPointerType
#undef GetPointerPenInfo
#define OK(...) do {if(!(__VA_ARGS__)){std::printf("[FAIL] line %d %s\n",__LINE__,#__VA_ARGS__);std::exit(1);}}while(false)
#define PASS(t) std::puts("[PASS] " t)
namespace ink {
struct RendererProbe {
    static inline unsigned count=0,frozen=0;
    static inline uint32_t px=0;
    static uint32_t sample(Renderer& r,ID2D1Bitmap1* bmp,UINT x,UINT y) {
        auto prop=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,bmp->GetPixelFormat());
        ComPtr<ID2D1Bitmap1> cpu;
        OK(SUCCEEDED(r.DC()->CreateBitmap(D2D1::SizeU(1,1),nullptr,0,&prop,&cpu)));
        auto area=D2D1::RectU(x,y,x+1,y+1);
        OK(SUCCEEDED(cpu->CopyFromBitmap(nullptr,bmp,&area)));
        D2D1_MAPPED_RECT mapped{};OK(SUCCEEDED(cpu->Map(D2D1_MAP_OPTIONS_READ,&mapped)));
        uint32_t c;memcpy(&c,mapped.bits,4);cpu->Unmap();return c&0xffffff;
    }
    static void hook(Renderer& r){
        r.onFrozenFrame=[](Renderer& renderer){
            auto target=renderer.m_studentTarget.Get();auto size=target->GetPixelSize();
            px=sample(renderer,target,size.width/2,size.height/2);++frozen;
            if(size.height>size.width)OK(sample(renderer,target,size.width/2,1)!=0xffffff);
        };
        r.onPublicFrame=[](Renderer& renderer){
            auto target=renderer.m_studentTarget.Get();auto size=target->GetPixelSize();
            px=sample(renderer,target,size.width/2,size.height/2);++count;
        };
    }
    static int activeTools(Renderer& r){
        return int(std::count_if(r.m_buttons.begin(),r.m_buttons.end(),[](auto b){
            return b.active && (b.action==HudAction::SelectPreset || b.action==HudAction::SelectTool);
        }));
    }
    static std::pair<unsigned,unsigned> teacherStats(Renderer& r){
        return {r.teacherComposites,r.teacherPresents};
    }
    static uint32_t dry(Renderer& r){return sample(r,r.m_dryBitmap.Get(),640,400);}
};
struct InkRegression {
    InkApp a;Document& d=a.m_doc;Lesson& l=a.lesson;Renderer& r=a.m_renderer;
    using A=InkApp;
    void mouse(UINT msg,int x,int y){SendMessageW(a.m_hwnd,msg,0,MAKELPARAM(x,y));}
    void drag(int x,int y,int u,int v) {
        mouse(WM_LBUTTONDOWN,x,y);mouse(WM_MOUSEMOVE,u,v);mouse(WM_LBUTTONUP,u,v);OK(!a.HasGesture());
    }
    void key(UINT k,bool ctrl=false,bool shift=false) {
        BYTE keys[256]{};if(ctrl)keys[VK_CONTROL]=128;if(shift)keys[VK_SHIFT]=128;
        OK(SetKeyboardState(keys));SendMessageW(a.m_hwnd,WM_KEYDOWN,k,0);
        memset(keys,0,256);OK(SetKeyboardState(keys));
    }
    void reset() {
        a.ClearSelection();a.CancelImport();a.CompleteSave(true);a.MarkSaved();d={};l.ResetTransient();
        d.paper=PaperKind::Plain;l.theme=0;l.pen=0;l.dash=false;l.arrows=0;l.ruler=false;
        a.SelectPreset(0);r.MarkDryDirty();a.RenderNow();
    }
    void live() {
        key('L');drag(200,280,500,280);OK(!d.dirty && d.undoStack.empty() && l.beams.size()==1);
        a.RenderNow();l.Tick(NowMs()+1801);OK(l.beams.empty());key('B');
        a.ToggleProject(false);OK(l.student);RendererProbe::hook(r);a.RenderNow();
        OK(RendererProbe::count && RendererProbe::px==0xffffff);
        auto still=RendererProbe::count;
        a.ShowToast(L"教师提示");
        for(int j=0;j<20;++j){mouse(WM_MOUSEMOVE,240+j,300);a.RenderNow();}
        OK(RendererProbe::count==still);
        key(VK_F10);OK(l.privateInk);
        mouse(WM_LBUTTONDOWN,550,400);mouse(WM_MOUSEMOVE,700,400);a.RenderNow();
        OK(RendererProbe::px==0xffffff);mouse(WM_LBUTTONUP,700,400);a.RenderNow();
        OK(d.strokes.back().teacher && RendererProbe::px==0xffffff && RendererProbe::dry(r)==0xffffff);
        OK(RendererProbe::count==still);
        PASS("20 hover/toast frames and a private pen stroke produced zero extra student presents");
        a.DoCommand(A::HideNotes);OK(!l.showPrivate && !l.privateInk);
        a.RenderNow();OK(RendererProbe::px==0xffffff);
        a.DoCommand(A::HideNotes);OK(l.showPrivate);
        key(VK_F9);auto old=RendererProbe::count;
        key('J');drag(550,400,700,400);a.RenderNow();OK(l.frozen && RendererProbe::count==old);
        OK(SendMessageW(l.student,WM_ERASEBKGND,0,0)==1);
        OK(SetWindowPos(l.student,nullptr,0,0,440,680,SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOZORDER));
        a.RenderNow();OK(RendererProbe::frozen && RendererProbe::px==0xffffff);
        auto framesBefore=RendererProbe::frozen;
        OK(r.RestoreDevice(d));a.RenderNow();OK(RendererProbe::count==old);
        OK(RendererProbe::frozen>framesBefore && RendererProbe::px==0xffffff);
        PASS("Frozen public pixels survive resize and device restore, with aspect-preserving letterboxing");
        key(VK_F9);a.RenderNow();OK(RendererProbe::count>old && RendererProbe::px!=0xffffff);
        PASS("Laser is transient. Live pen, private ink and freeze survive device rebuild without a public frame leak");
        key('M');drag(540,300,750,500);a.RenderNow();
        OK(l.covers.size()==1 && RendererProbe::px==0x34344e);drag(640,400,640,400);OK(l.covers.empty());
        key('G');a.DoCommand(A::Minutes+5);a.RenderNow();OK(l.endTime>NowMs()+290000);
        a.DoCommand(A::FinishTime);key('B');a.ClearAllStrokes();OK(d.strokes.size()==1 && d.strokes[0].teacher);
        a.Undo();OK(d.strokes.size()==2);
        key(VK_F9);
        auto frames=RendererProbe::count;
        a.SwitchToFile(A::FileAction::New,GetExeDir()+L"\\student2.ink");
        a.RenderNow();OK(l.frozen && RendererProbe::count==frames && d.strokes.empty());
        std::printf("New grid paper pixel=%06x, frozen=%d\n",RendererProbe::dry(r),int(l.frozen));
        key(VK_F9);a.RenderNow();
        std::printf("Synced student pixel=%06x, frames %u -> %u\n",RendererProbe::px,frames,RendererProbe::count);
        OK((RendererProbe::px&255)>190 && RendererProbe::count>frames);
        d.paper=PaperKind::Plain;r.MarkDryDirty();a.RenderNow();OK(RendererProbe::px==0xffffff);
        PASS("Switching boards keeps student view frozen until explicit sync");
        a.ToggleProject(false);
        mouse(WM_RBUTTONDOWN,500,300);l.menuAt=NowMs()-1;mouse(WM_MOUSEMOVE,570,300);a.RenderNow();mouse(WM_RBUTTONUP,570,300);
        OK(a.m_activePreset==3 && !l.radial);
        a.m_activePointerId=14;l.hoverBarrel=true;a.StartRadial({450,320});l.menuAt=NowMs()-1;
        a.ContinueInput(450,407,.5f,NowMs());a.FinishGesture(false,true);
        OK(a.m_tool==ToolKind::Lasso && !l.hoverBarrel && !l.radial);
        a.m_activePointerId=15;l.hoverBarrel=true;a.StartRadial({450,320});
        SendMessageW(a.m_hwnd,WM_POINTERLEAVE,15,0);OK(!l.hoverBarrel && !a.HasGesture());
        PASS("Opaque student curtain, reveal, spotlight, countdown, layer-scoped clear and mouse / simulated barrel menu");
    }
    void penAndTools(){
        reset();
        key('L');a.RenderNow();OK(!RendererProbe::activeTools(r));
        key('B');a.RenderNow();OK(RendererProbe::activeTools(r)==1);
        auto packet=[&](UINT msg,UINT flags){
            penPacket.penFlags=flags;
            penPacket.pointerInfo.ptPixelLocation={420,420};
            ClientToScreen(a.m_hwnd,&penPacket.pointerInfo.ptPixelLocation);
            SendMessageW(a.m_hwnd,msg,25,0);
        };
        packet(WM_POINTERUPDATE,0);
        packet(WM_POINTERUPDATE,PEN_FLAG_BARREL);OK(l.radial);
        key(VK_ESCAPE);OK(!l.radial);
        packet(WM_POINTERUPDATE,PEN_FLAG_BARREL);packet(WM_POINTERDOWN,PEN_FLAG_BARREL);
        OK(!l.radial && !a.HasGesture() && d.strokes.empty());
        packet(WM_POINTERUPDATE,0);packet(WM_POINTERUPDATE,PEN_FLAG_BARREL);OK(l.radial);
        packet(WM_POINTERUPDATE,0);OK(!a.HasGesture());
        PASS("Special-mode toolbar and Esc suppress held barrel until release");
        key('J');drag(320,400,750,400);key('U');
        mouse(WM_LBUTTONDOWN,320,400);mouse(WM_MOUSEMOVE,750,400);
        mouse(WM_MOUSEMOVE,850,400);mouse(WM_LBUTTONUP,850,400);
        auto& pts=d.strokes[0].samples;
        OK(pts.front().x==850 && pts.back().x==750);
        a.Undo();OK(d.strokes[0].samples.front().x==320);
        reset();key('4');key('R');
        int y=int(l.axis.y);drag(450,y,700,y+20);
        OK(d.strokes.size()==1 && d.strokes[0].highlighter && d.strokes[0].opacity==kPresets[3].opacity);
        OK(d.strokes[0].samples.back().y==float(y));
        drag(500,y+30,550,y+65);OK(l.axis.y==float(y+35));
        a.DoCommand(A::Chalk);key('D');a.DoCommand(A::Double);drag(450,300,650,300);
        OK(d.strokes.size()==4 && d.strokes[1].dashed && d.strokes.back().chalk && d.strokes[1].opacity==.72f);
        PASS("Open endpoint crossing, undo, highlighter ruler and chalk arrow attributes");
        reset();a.DoCommand(A::Chalk);key('D');
        a.m_activePointerId=16;
        a.BeginInput(200,400,true,.05f,false,false,0);
        for(int i=1;i<=20;++i)a.ContinueInput(200+12.f*i,400,.95f,15.*i);
        auto& raw=a.m_input->Preview().samples;
        OK(std::abs(raw.front().r-raw.back().r)>.2f);
        SendMessageW(a.m_hwnd,WM_TIMER,kTimerShapeHold,0);OK(a.m_input->Snapped());
        a.ContinueInput(500,400,.8f,400);
        OK(a.m_input->Preview().dashed && a.m_input->Preview().chalk);
        a.FinishGesture(false,true);
        OK(d.strokes.front().dashed && d.strokes.front().chalk);
        reset();
        Stroke curve;curve.samples={{240,250,1},{321.2f,302.8f,4},{560,460,2}};
        OK(a.Edit({},{curve},{},{},true));auto data=CaptureDocument(d);
        key('D');a.RenderNow();OK(d.strokes[0].dashed && !d.strokes[0].isSharpPoly && d.strokes[0].d2dPoly);
        key('D');a.RenderNow();OK(CaptureDocument(d)==data && d.strokes[0].d2dInk);
        PASS("Pressure-sensitive chalk, live dashed snap and byte-identical pressure stroke after two D toggles");
    }
    void canceledAndBarrel() {
        reset();
        auto send=[&](UINT msg,int x,int y,UINT flags=0,bool cancel=false) {
            penPacket={};penPacket.penFlags=flags;
            penPacket.pointerInfo.pointerFlags=cancel?POINTER_FLAG_CANCELED:0;
            penPacket.pointerInfo.ptPixelLocation={x,y};
            ClientToScreen(a.m_hwnd,&penPacket.pointerInfo.ptPixelLocation);
            SendMessageW(a.m_hwnd,msg,55,0);
        };
        for(auto msg:{WM_POINTERUPDATE,WM_POINTERUP}){
            send(WM_POINTERDOWN,230,340);send(WM_POINTERUPDATE,430,340);OK(a.m_input);
            send(msg,510,340,0,true);OK(!a.HasGesture() && !a.m_input && d.strokes.empty() && !d.dirty);
        }
        key('J');drag(250,355,750,355);key('E');auto before=CaptureDocument(d);
        send(WM_POINTERDOWN,500,355);OK(d.strokes.empty());send(WM_POINTERUPDATE,600,355,0,true);
        OK(CaptureDocument(d)==before && d.undoStack.size()==1);
        key('V');send(WM_POINTERDOWN,500,355);send(WM_POINTERUPDATE,620,490);OK(d.camX!=0);
        send(WM_POINTERUP,640,510,0,true);OK(CaptureDocument(d)==before);
        key('S');a.m_selected={0};a.UpdateSelectionBounds();
        send(WM_POINTERDOWN,500,355);send(WM_POINTERUPDATE,700,450);OK(a.m_draggingSel);
        send(WM_POINTERUP,750,550,0,true);OK(CaptureDocument(d)==before && d.undoStack.size()==1);
        for(bool hover:{false,true}) {
            if(hover)send(WM_POINTERUPDATE,500,355,PEN_FLAG_BARREL);
            send(WM_POINTERDOWN,500,355,PEN_FLAG_BARREL);OK(l.radial);
            send(WM_POINTERUP,500,355,PEN_FLAG_BARREL);
            send(WM_POINTERUPDATE,500,355,PEN_FLAG_BARREL);OK(!l.radial && !a.HasGesture());
            send(WM_POINTERUPDATE,500,355);send(WM_POINTERUPDATE,500,355,PEN_FLAG_BARREL);OK(l.radial);
            send(WM_POINTERUPDATE,500,355);OK(!l.radial);
        }
        PASS("Canceled pen, eraser, pan and selected move roll back. Held barrel opens only once per press");
    }
    void sideControls(){
        reset();auto original=CaptureDocument(d);
        auto swipe=[&](int dx,int dy,bool hover){
            auto send=[&](UINT msg,int x,int y,UINT flags){
                penPacket={};penPacket.penFlags=flags;
                penPacket.pointerInfo.ptPixelLocation={x,y};
                ClientToScreen(a.m_hwnd,&penPacket.pointerInfo.ptPixelLocation);
                SendMessageW(a.m_hwnd,msg,55,0);
            };
            send(hover?WM_POINTERUPDATE:WM_POINTERDOWN,400,300,PEN_FLAG_BARREL);
            OK(l.radial && l.sideMode==Lesson::SideMode::Pending);
            send(WM_POINTERUPDATE,400+dx,300+dy,PEN_FLAG_BARREL);
            send(hover?WM_POINTERUPDATE:WM_POINTERUP,400+dx,300+dy,0);
            OK(!l.radial && !a.HasGesture());
        };
        auto contact=[&](UINT msg,int y,UINT flags,UINT state=0){
            penPacket={};penPacket.penFlags=flags;penPacket.pointerInfo.pointerFlags=state;
            penPacket.pointerInfo.ptPixelLocation={400,y};ClientToScreen(a.m_hwnd,&penPacket.pointerInfo.ptPixelLocation);
            SendMessageW(a.m_hwnd,msg,55,0);
        };
        contact(WM_POINTERDOWN,300,PEN_FLAG_BARREL);contact(WM_POINTERUPDATE,365,PEN_FLAG_BARREL);
        contact(WM_POINTERUPDATE,365,0);OK(!a.HasGesture() && a.m_tool==ToolKind::Eraser);
        contact(WM_POINTERUPDATE,200,0);contact(WM_POINTERUP,200,0);
        OK(a.m_tool==ToolKind::Eraser && d.strokes.empty());
        key('J');swipe(2,-72,true);OK(l.mode==Mode::Write && a.m_tool==ToolKind::Pen);
        swipe(-3,80,false);OK(a.m_tool==ToolKind::Eraser);
        swipe(5,-8,true);swipe(65,-66,false);
        OK(a.m_tool==ToolKind::Eraser && original==CaptureDocument(d) && !d.dirty);
        key('B');drag(210,240,470,240);auto full=CaptureDocument(d);
        OK(d.strokes.size()==1);
        swipe(-69,-4,false);OK(d.strokes.empty() && d.redoStack.size()==1);
        swipe(80,6,true);OK(CaptureDocument(d)==full && d.redoStack.empty());
        auto start=[&](){mouse(WM_RBUTTONDOWN,460,410);mouse(WM_MOUSEMOVE,385,410);
            OK(l.swipe==Lesson::Swipe::Left && d.strokes.size()==1);};
        start();mouse(WM_RBUTTONUP,459,412);OK(CaptureDocument(d)==full);
        start();key(VK_ESCAPE);mouse(WM_RBUTTONUP,385,410);OK(CaptureDocument(d)==full);
        start();SendMessageW(a.m_hwnd,WM_KILLFOCUS,0,0);mouse(WM_RBUTTONUP,385,410);OK(CaptureDocument(d)==full);
        start();l.menuAt=0;SendMessageW(a.m_hwnd,WM_TIMER,kTimerSideMenu,0);
        OK(l.sideMode==Lesson::SideMode::Swipe);mouse(WM_RBUTTONUP,385,410);
        OK(d.strokes.empty() && d.redoStack.size()==1);
        mouse(WM_RBUTTONDOWN,460,410);mouse(WM_RBUTTONUP,529,410);OK(CaptureDocument(d)==full);
        // A newly selected eraser may cross the previous line before the tip lifts.
        contact(WM_POINTERDOWN,300,PEN_FLAG_BARREL);contact(WM_POINTERUPDATE,365,PEN_FLAG_BARREL);
        contact(WM_POINTERUPDATE,365,0,POINTER_FLAG_INCONTACT);
        OK(l.AwaitingLift() && l.guard.pen==55 && a.m_tool==ToolKind::Eraser);
        contact(WM_POINTERDOWN,240,0);contact(WM_POINTERUPDATE,100,0);
        mouse(WM_LBUTTONDOWN,400,240);mouse(WM_MOUSEMOVE,400,25);mouse(WM_LBUTTONUP,400,25);
        SendMessageW(a.m_hwnd,WM_TIMER,kTimerSideGuard,0);
        OK(l.AwaitingLift() && !a.HasGesture() && !a.m_isErasing && l.cursor.y==365);
        contact(WM_POINTERUP,100,0);
        OK(!l.AwaitingLift() && CaptureDocument(d)==full && d.undoStack.size()==1);
        // Clear on physical up without adding a delay to the next intentional stroke.
        contact(WM_POINTERDOWN,370,PEN_FLAG_BARREL);contact(WM_POINTERUPDATE,290,0);
        OK(l.AwaitingLift() && a.m_tool==ToolKind::Pen);
        contact(WM_POINTERDOWN,290,0);contact(WM_POINTERUPDATE,580,0);
        OK(!a.m_input && !a.HasGesture());contact(WM_POINTERUP,580,0);
        contact(WM_POINTERDOWN,290,0);contact(WM_POINTERUPDATE,320,0);contact(WM_POINTERUP,350,0);
        OK(d.strokes.size()==2 && d.undoStack.size()==2 && !l.AwaitingLift());
        contact(WM_POINTERDOWN,300,PEN_FLAG_BARREL);contact(WM_POINTERUPDATE,375,PEN_FLAG_BARREL);
        key(VK_ESCAPE);contact(WM_POINTERUPDATE,375,0);contact(WM_POINTERDOWN,385,0);
        OK(l.AwaitingLift() && a.m_tool==ToolKind::Pen && !a.m_input);
        contact(WM_POINTERUP,400,0);OK(!l.AwaitingLift() && d.strokes.size()==2);
        PASS("Side release shields pen, eraser and promoted mouse packets until real lift, including cancel");
        swipe(-89,0,true);OK(d.strokes.size()==1 && l.guard.until>0);
        contact(WM_POINTERDOWN,300,0);OK(l.guard.pen==55 && !l.guard.until);
        SendMessageW(a.m_hwnd,WM_TIMER,kTimerSideGuard,0);
        contact(WM_POINTERUPDATE,600,0);contact(WM_POINTERDOWN,610,0);contact(WM_POINTERUP,640,0);
        OK(!l.AwaitingLift() && d.redoStack.size()==1 && CaptureDocument(d)==full);
        swipe(0,-90,true);contact(WM_POINTERDOWN,600,0);
        OK(!l.AwaitingLift() && a.m_input);contact(WM_POINTERUP,640,0);OK(d.strokes.size()==2);
        swipe(0,-90,true);l.guard.until=NowMs()-1;
        SendMessageW(a.m_hwnd,WM_TIMER,kTimerSideGuard,0);OK(!l.AwaitingLift());
        contact(WM_POINTERDOWN,250,0);OK(a.m_input);contact(WM_POINTERUP,260,0);
        swipe(0,-90,true);l.guard.until=NowMs()-1;
        contact(WM_POINTERDOWN,250,0);OK(a.m_input && !l.AwaitingLift());contact(WM_POINTERUP,260,0);
        auto saved=CaptureDocument(d);
        mouse(WM_RBUTTONDOWN,400,390);mouse(WM_MOUSEMOVE,400,315);mouse(WM_RBUTTONUP,400,315);
        mouse(WM_LBUTTONDOWN,400,320);OK(l.guard.mouse && !a.HasGesture());
        SendMessageW(a.m_hwnd,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(500,510));OK(l.guard.mouse);
        mouse(WM_MOUSEMOVE,500,510);OK(!l.guard.mouse && !l.AwaitingLift());mouse(WM_LBUTTONUP,510,510);
        OK(GetCapture()!=a.m_hwnd && !l.AwaitingLift() && CaptureDocument(d)==saved);
        mouse(WM_RBUTTONDOWN,400,390);mouse(WM_LBUTTONDOWN,400,380);SendMessageW(a.m_hwnd,WM_MOUSEMOVE,MK_LBUTTON|MK_RBUTTON,MAKELPARAM(400,315));
        mouse(WM_RBUTTONUP,400,315);OK(l.AwaitingLift() && GetCapture()==a.m_hwnd);
        SendMessageW(a.m_hwnd,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(750,550));OK(l.guard.mouse);mouse(WM_LBUTTONUP,750,550);
        OK(GetCapture()!=a.m_hwnd && CaptureDocument(d)==saved);
        mouse(WM_RBUTTONDOWN,400,390);contact(WM_POINTERDOWN,390,0);mouse(WM_RBUTTONUP,400,315);
        OK(l.guard.pen==55 && l.AwaitingLift());contact(WM_POINTERDOWN,320,0);contact(WM_POINTERUP,555,0);
        OK(!l.AwaitingLift() && CaptureDocument(d)==saved);
        PASS("Only recent swipe area absorbs late down. Undo once, immediate outside input, mouse and mixed drivers");
        for(auto message:{WM_KILLFOCUS,WM_CANCELMODE,WM_POINTERCAPTURECHANGED,WM_POINTERLEAVE}){
            contact(WM_POINTERUPDATE,390,PEN_FLAG_BARREL,POINTER_FLAG_INCONTACT);
            contact(WM_POINTERUPDATE,290,0,POINTER_FLAG_INCONTACT);OK(l.AwaitingLift());
            SendMessageW(a.m_hwnd,message,55,0);OK(!l.AwaitingLift() && !a.HasGesture());
        }
        contact(WM_POINTERDOWN,390,PEN_FLAG_BARREL);contact(WM_POINTERUPDATE,290,0);
        contact(WM_POINTERUPDATE,310,0,POINTER_FLAG_INRANGE);OK(!l.AwaitingLift());
        mouse(WM_RBUTTONDOWN,400,300);
        SendMessageW(a.m_hwnd,WM_RBUTTONUP,MK_LBUTTON,MAKELPARAM(400,222));OK(l.AwaitingLift());
        ReleaseCapture();OK(!l.AwaitingLift());
        drag(400,290,500,295);OK(d.strokes.size()==5);
        PASS("Lost focus, hover, cancellation and capture loss release the guard without blocking the next input");
        swipe(0,-90,true);OK(l.AwaitingLift());contact(WM_POINTERUPDATE,650,0);
        OK(!l.AwaitingLift() && a.m_hoverY==650);
        mouse(WM_RBUTTONDOWN,400,390);mouse(WM_RBUTTONUP,400,300);mouse(WM_MOUSEMOVE,990,630);
        OK(!l.AwaitingLift() && a.m_hoverX==990);
        contact(WM_POINTERDOWN,390,PEN_FLAG_BARREL);SendMessageW(a.m_hwnd,WM_KILLFOCUS,0,0);
        contact(WM_POINTERDOWN,390,PEN_FLAG_BARREL);OK(l.radial);contact(WM_POINTERUP,390,0);
        for(float dpi:{1.f,1.5f,2.f}){
            Lesson model;model.menuAt=280;
            model.SidePoint({10*dpi,0},dpi,279);OK(model.sideMode==Lesson::SideMode::Pending);
            model.SidePoint({36*dpi,0},dpi,279);OK(model.swipe==Lesson::Swipe::Right);
            model.SidePoint({3*dpi,2*dpi},dpi,500);OK(model.swipe==Lesson::Swipe::None);
            model.sideMode=Lesson::SideMode::Pending;model.hub={152*dpi,150*dpi};model.wheelScale=dpi;
            model.SidePoint({},dpi,280);OK(model.sector==-1 && model.sideMode==Lesson::SideMode::Menu);
            for(int i=0;i<int(std::size(Lesson::wheel));++i){
                model.SidePoint(model.hub+Lesson::WheelPosition(i)*dpi,dpi,420);
                OK(model.sector==i);
            }
            model.SidePoint(model.hub,dpi,425);OK(model.sector==-1);
            for(int i:{1,7}){
                model.SidePoint(model.hub+(Lesson::WheelPosition(i)+Pt{0,22})*dpi,dpi,428);
                OK(model.sector==i);
                model.SidePoint(model.hub+Lesson::WheelPosition(i)*(2*dpi),dpi,428);
                OK(model.sector==i);
            }
        }
        penPacket={};OK(a.PenPressure(penPacket)==.5f);
        penPacket.penMask=PEN_MASK_PRESSURE;penPacket.pressure=2048;OK(a.PenPressure(penPacket)==1);
        penPacket.pressure=256;OK(a.PenPressure(penPacket)==.25f);
        PASS("Side key swipes, hover/contact, undo/redo once, short and diagonal rejection, cancel and 100-200% menu hit testing");
    }
    void modes() {
        reset();key('E');key('J');
        auto eraser=a.m_eraserWidth,width=a.m_currentWidth;
        key(VK_OEM_6);OK(a.m_currentWidth==width+1 && eraser==a.m_eraserWidth && !a.UseEraserWidth());
        drag(350,440,750,440);OK(d.strokes.back().baseWidth==width+1);key(VK_OEM_4);
        key('R');key('R');OK(!l.ruler && l.mode==Mode::Line);
        key('R');key('S');a.m_selected={0};a.UpdateSelectionBounds();key('R');
        OK(!l.ruler && a.m_tool==ToolKind::Lasso && a.m_selected.size()==1);
        for(int cmd:{A::Laser,A::Mask,A::Spotlight,A::ErasePart,A::Straight,A::Vertex,A::Insert,A::Double}){
            key('S');a.m_selected={0};a.UpdateSelectionBounds();a.DoCommand(cmd);
            OK(a.m_selected.empty());key(VK_DELETE);OK(d.strokes.size()==1);
        }
        RenderState view;view.lesson=&l;view.hoverVisible=true;view.tool=ToolKind::Eraser;
        OK(view.Cursor()==Nib::Ink);
        for(auto mode:{Mode::Cover,Mode::Spot,Mode::Gap,Mode::Crop,Mode::Vertex,Mode::Stamp}){
            l.mode=mode;OK(view.Cursor()==Nib::None);
        }
        l.mode=Mode::Laser;OK(view.Cursor()==Nib::Laser);
        view.isErasing=true;OK(view.Cursor()==Nib::Eraser);
        view.isPanning=true;OK(view.Cursor()==Nib::None);
        key('M');drag(300,300,800,550);drag(430,400,680,480);OK(l.covers.size()==2);
        drag(450,415,450,415);OK(l.covers.size()==1);
        r.Resize(1280,800,2);drag(470,420,480,428);OK(l.covers.empty());r.Resize(1280,800,1);
        key('R');key('G');float spot=l.spotRadius,angle=l.angle;
        SendMessageW(a.m_hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,120),0);
        OK(l.ruler && l.spotRadius>spot && l.angle==angle);
        PASS("High DPI curtain tap and spotlight priority over ruler");
        PASS("Mode-aware widths, hover, ruler close, stale selections and nested curtain drag vs tap");
        reset();
        auto img=std::make_shared<BoardImage>();img->w=img->h=1;img->pixels={20,10,70,255};
        Stroke s;s.image=img;s.samples={{0,0},{20,0},{20,20},{0,20}};
        OK(a.Edit({},{s},{},{},true));key('3');
        OK(a.m_activePreset==2 && a.m_tool==ToolKind::Pen && a.m_selected.empty() && d.undoStack.size()==1);
        PASS("Image-only selection switches to the requested pen without recolor or undo");
        reset();key('D');
        for(float ry:{105.f,65.f}){
            mouse(WM_LBUTTONDOWN,605,420);
            for(int i=1;i<=90;++i){
                auto v=Axis(i*4.f);
                mouse(WM_MOUSEMOVE,int(500+105*v.x),int(420+ry*v.y));
            }
            SendMessageW(a.m_hwnd,WM_TIMER,kTimerShapeHold,0);
            OK(a.m_input->Snapped() && a.m_input->Preview().dashed && !a.m_input->Preview().isSharpPoly);
            mouse(WM_LBUTTONUP,605,420);OK(d.strokes.back().dashed);
        }
        Stroke grain=Line({10,100},{310,100},100,0xff110011);grain.chalk=true;grain.UpdateBounds();
        OK(grain.bounds.top<=25 && grain.bounds.bottom>=175);
        reset();a.AddGroup({Line({80,100},{420,100},10,0xff111111,true)});
        std::wstring error;
        for(int k:{1,2,4}) {
            PngOptions opt;opt.scale=float(k);opt.white=true;
            OK(ExportDocumentToPng(r,d,L"dash"+std::to_wstring(k)+L".png",error,opt));
        }
        PASS("Dashed circles and ellipses in preview and commit, coarse chalk bounds");
    }
    void geometry(){
        reset();
        for(int i=1;i<=9;++i) {
            a.DoCommand(A::StampBase+i);drag(540,350,540,350);
            OK(!d.strokes.empty() && d.strokes.size()==a.m_selected.size());a.RenderNow();
            auto saved=CaptureDocument(d);a.Undo();OK(d.strokes.empty());a.Redo();OK(CaptureDocument(d)==saved);a.Undo();
        }
        PASS("Nine editable native templates, group undo/redo");
        key('J');drag(400,400,800,400);OK(d.strokes.size()==1);
        key('X');drag(600,340,600,460);
        OK(d.strokes.size()==2 && d.strokes.front().samples.back().x<590 && d.strokes.back().samples.front().x>610);
        a.Undo();OK(d.strokes.size()==1);a.Redo();OK(d.strokes.size()==2);
        key('U');drag(400,400,400,320);OK(d.strokes[0].samples[0].y==320);
        a.Undo();OK(d.strokes[0].samples[0].y==400);
        a.DoCommand(A::Double);key('D');drag(400,300,800,300);OK(d.strokes.size()==5 && d.strokes[2].dashed);
        a.Undo();OK(d.strokes.size()==2);
        key('R');l.Turn(44);OK(l.angle==45);l.Turn(-44);
        int cy=int(l.axis.y);drag(500,cy,700,cy+35);
        auto& axis=d.strokes[d.strokes.size()-3];OK(axis.samples.front().y==axis.samples.back().y);
        PASS("Segment cut, vertex edit, dashed double arrow, angle snap and ruler constraint");
        reset();a.DoCommand(A::Green);a.DoCommand(A::Chalk);a.DoCommand(A::Guide);
        drag(400,400,800,400);a.RenderNow();OK(d.strokes.front().chalk && RendererProbe::dry(r)!=0x103d36);
        a.DoCommand(A::Ball);drag(400,500,800,500);OK(!d.strokes.back().chalk);
        PngOptions dark;dark.theme=1;dark.white=true;
        std::wstring error;
        OK(ExportDocumentToPng(r,d,L"chalk.png",error,dark));
        OK(ExportDocumentToPng(r,d,L"print.png",error,{1,-1,nullptr,false,nullptr,nullptr,false,true}));
        PASS("Dark paper, chalk, ballpoint and guide");
        reset();key('J');drag(300,200,630,200);
        auto v1=CaptureDocument(d);OK(v1.starts_with("INKS0001"));
        auto path=GetExeDir()+L"\\migration.ink";OK(SaveDocumentBinary(d,path));
        key(VK_F10);drag(300,280,630,280);OK(SaveDocumentBinary(d,path));
        Document previous,upgraded;
        OK(ReadDocumentBinary(previous,path+L".bak") && CaptureDocument(previous)==v1);
        OK(ReadDocumentBinary(upgraded,path) && upgraded.strokes.back().teacher && upgraded.strokes.size()==2);
        OK(CaptureDocument(upgraded).starts_with("INKS0002"));
        for(auto& f:std::filesystem::directory_iterator(GetExeDir()))
            OK(!f.path().filename().wstring().starts_with(L"before-upgrade-"));
        PASS("V1 to V2 preserves edits and rotates the normal .bak only");
    }
    void dibCases() {
        BoardImage im{1,1,{16,48,100,128}};
        auto dib=Dib(im,true);
        auto pixel=reinterpret_cast<const BYTE*>(dib.data()+sizeof(BITMAPV5HEADER));
        OK(pixel[0]==32 && pixel[1]==96 && pixel[2]==199 && pixel[3]==128);
        OK(DecodeDib(dib)->pixels==im.pixels);
        BITMAPV5HEADER h{};memcpy(&h,dib.data(),sizeof(h));
        std::swap(h.bV5RedMask,h.bV5BlueMask);
        memcpy(dib.data(),&h,sizeof(h));
        OK(DecodeDib(dib)->pixels==std::vector<BYTE>{100,48,16,128});
        h.bV5AlphaMask=0;dib.back()=0;
        memcpy(dib.data(),&h,sizeof(h));
        OK(DecodeDib(dib)->pixels==std::vector<BYTE>{199,96,32,255});
        h.bV5Size=40;memcpy(dib.data(),&h,sizeof(h));
        auto legacy=dib.substr(0,52)+dib.substr(sizeof(h));
        OK(DecodeDib(legacy)->pixels==std::vector<BYTE>{199,96,32,255});
        h.bV5BlueMask=h.bV5RedMask;memcpy(legacy.data(),&h,52);
        OK(!DecodeDib(legacy) && !DecodeDib(legacy.substr(0,42)));
        h.bV5Height=2;h.bV5Compression=BI_RGB;h.bV5BitCount=24;
        std::string rows(reinterpret_cast<const char*>(&h),40);
        rows+="123x456x";
        OK(DecodeDib(rows)->pixels==std::vector<BYTE>{52,53,54,255,49,50,51,255});
        PASS("DIB alpha, swapped masks, XRGB, legacy bitfields, bottom-up 24-bit, invalid masks and truncation");
    }
    void clipboard(){
        reset();key('J');drag(250,300,650,300);
        a.m_selected={0};a.UpdateSelectionBounds();key('C',true);
        OK(fake.size()==4 && DecodeDib(Fetch(CF_DIB)) && DecodeDib(Fetch(CF_DIBV5)));
        key('V',true);OK(d.strokes.size()==2 && !d.strokes.back().image && a.m_selected.size()==1);
        key(VK_RIGHT,true);key(VK_OEM_PLUS,true);auto& v=d.strokes.back();
        OK(v.baseWidth>4 && v.samples.back().y>v.samples.front().y);
        key('D',true);OK(d.strokes.size()==3);
        key('C',true,true);auto png=Fetch(PngClip());auto alpha=DecodePng(png);
        OK(alpha && alpha->pixels[3]==0);
        key('V',true,true);OK(d.strokes.size()==4 && d.strokes.back().image);
        auto before=CaptureDocument(d);auto rect=d.strokes.back().bounds;
        a.DoCommand(A::Crop);
        drag(int(rect.left+10),int(rect.top),int(Center(rect).x),int(rect.bottom));
        OK(d.strokes.back().image->w<alpha->w);a.Undo();OK(CaptureDocument(d)==before);
        a.Redo();a.RenderNow();
        Snapshot snap;OK(CollectSnapshot(d,snap)==CaptureStatus::Ready);Document other;
        OK(ReadSnapshot(other,snap) && CaptureDocument(other)==CaptureDocument(d));
        auto broken=snap.Flatten();broken.pop_back();OK(!ReadSnapshot(other,{broken,{}}));
        PASS("In-memory clipboard: native, PNG, DIBV5, DIB, scale, rotate, duplicate, crop and V2 truncation");
        ClearClip();
        BoardImage im{3,2,{0,0,255,255,0,255,0,255,255,0,0,255,0,0,255,255,0,255,0,255,255,0,0,255}};
        OK(Publish(CF_DIB,Dib(im,false)));
        key('V',true);OK(d.strokes.size()==5 && d.strokes.back().image->pixels==im.pixels);
        ClearClip();OK(Publish(PngClip(),png));key('V',true);
        OK(d.strokes.size()==6 && d.strokes.back().image->pixels==alpha->pixels);
        auto picture=d.strokes.back();
        auto radius=picture.samples.front().r,width=picture.baseWidth;
        OK(Transform(picture,Pos(picture.samples.front()),{},20000,0));
        OK(picture.baseWidth==width && picture.samples[0].r==radius && picture.bounds.left==0 && picture.bounds.top==0);
        a.DoCommand(A::Crop);OK(l.mode==Mode::Crop);key(VK_DELETE);
        OK(l.mode==Mode::Write && a.m_selected.empty());a.Undo();
        a.m_selected={5};a.DoCommand(A::Crop);a.Undo();OK(l.mode==Mode::Write);
        d.pdfPath=L"missing.pdf";a.m_selected={0};
        ClearClip();key('C',true);OK(fake.empty());key('C',true,true);OK(fake.size()==4);
        d.pdfPath.clear();ClearClip();
        PASS("Image scaling, crop reset after delete or undo, transparent copy without source PDF");
        key(VK_F10);key('J');drag(300,400,500,400);
        a.m_selected.insert(d.strokes.size()-1);
        key('C',true);OK(fake.empty());
        PASS("DIB-only and PNG-only paste, private selection does not publish");
    }
    void eraserScale(){
        reset();
        Stroke curve;curve.baseWidth=4;
        for(int i=0;i<4001;++i)curve.samples.push_back({float(i)*3,320.f+float(i%2)*16,1.f+float(i%4)});
        curve.UpdateBounds();
        std::vector<Pt> path;
        for(int i=0;i<=600;++i)path.push_back({6000,float(i)});
        auto start=NowMs();
        auto pieces=CutSweep(path,9).Cut(curve);
        OK(pieces && pieces->size()==2);
        auto count=pieces->front().samples.size()+pieces->back().samples.size();
        OK(count<4100 && count>=3980);
        for(size_t i=0;i<1900;++i){
            auto p=pieces->front().samples[i],q=curve.samples[i];
            OK(p.x==q.x && p.y==q.y && p.r==q.r);
        }
        std::printf("[PASS] Local pressure cut 4001 -> %zu knots with 601 sweep points in %.2f ms\n",count,NowMs()-start);
        Stroke flat=Line({100,350},{980,350},4,0xff123456);
        std::vector<Pt> zig={{250,250},{250,400},{480,400},{480,250},{710,250},{710,400}};
        auto parts=CutSweep(zig,10).Cut(flat);OK(parts && parts->size()==4);
        OK(std::abs((*parts)[1].samples.front().x-262)<.01 && std::abs((*parts)[1].samples.back().x-468)<.01);
        OK(!CutSweep(zig,10).Cut(Line({80,450},{950,450},4,0xff123456)));
        OK(CutSweep(zig,10).Cut(Line({249,350},{251,350},4,0xff123456))->empty());
        d.strokes.assign(20000,Line({5000,5000},{5010,5010},2,0xff112233));
        d.strokes[0]=flat;d.strokes[257]=Line({150,400},{700,400},4,0xff112233);
        r.MarkDryDirty();a.RenderNow();auto before=CaptureDocument(d);
        key('E');mouse(WM_LBUTTONDOWN,300,350);mouse(WM_MOUSEMOVE,300,400);a.RenderNow();
        OK(a.m_eraseBatch.indices.size()==2 && d.index.count==20000 && d.strokes.size()==20000);
        key(VK_ESCAPE);mouse(WM_LBUTTONUP,300,400);OK(CaptureDocument(d)==before);
        drag(300,350,300,400);OK(d.strokes.size()==19998);a.Undo();OK(CaptureDocument(d)==before);
        a.Redo();OK(d.strokes.size()==19998);a.Undo();OK(CaptureDocument(d)==before);
        PASS("Multiple disjoint cuts, stable large stroke index through drag, Esc and exact undo/redo");
    }
    void boundsAndIndex() {
        reset();
        auto distant=Line({90000,50000},{91000,50000},4,0xff5511aa);distant.teacher=true;
        d.strokes.assign(4096,distant);
        d.strokes.push_back(Line({150,300},{270,300},4,0xff223344));
        int hits=0;
        d.Query({0,0,500,500},[&](size_t i,Stroke&,bool,bool){OK(i==4096);++hits;});
        OK(hits==1 && d.index.blocks.size()==17);
        r.MarkDryDirty();a.RenderNow();OK(!d.strokes[0].d2dPoly);
        a.m_selected={0};a.UpdateSelectionBounds();a.m_draggingSel=true;a.m_dragDx=-90000;a.m_dragDy=-49700;
        a.RenderNow();OK(d.strokes[0].d2dPoly && !d.strokes[1].d2dPoly);
        a.ClearSelection();
        D2D1_RECT_F area{};
        OK(ComputeDocumentBounds(d,area,false) && area.right<300);
        a.FitToContent();float all=d.camZ;
        l.showPrivate=false;a.FitToContent();OK(d.camZ>all*10);
        std::wstring err;
        OK(ExportDocumentToPng(r,d,L"public.png",err,{1}));
        auto missing=GetExeDir()+L"\\absent\\missing.ink";
        OK(PreviousVersion(missing)==missing+L".bak");
        PASS("4097 strokes, offscreen private culling and drag-in, public bounds, fit and missing backup folder");
    }
    static inline D2D1_SIZE_U raster{};
    static inline const PdfSource* mainSource=nullptr;
    static inline std::shared_ptr<std::atomic_bool> pngStop;
    static inline std::wstring staged;
    void paper() {
        reset();auto src=GetExeDir()+L"\\lecture.pdf";
        auto worker=std::async(std::launch::async,[src]{
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            auto pdf=ReadPdf(src);winrt::uninit_apartment();return pdf;
        });
        std::wstring err;OK(AttachPdf(r,d,worker.get(),err));OK(d.pdfPages.size()==2);
        d.camX=640;d.camY=40;d.camZ=1;
        auto red=Line({-480,180},{-110,180},6,0xffea3b41);
        auto note=Line({-100,640},{100,640},24,0xff9900ff);note.teacher=true;
        auto low=Line({-450,1020},{-100,1020},5,0xff3344ea,true);
        auto im=std::make_shared<BoardImage>();im->w=30;im->h=20;
        for(int i=0;i<600;++i)im->pixels.insert(im->pixels.end(),{98,220,32,255});
        Stroke picture;picture.image=im;picture.isSharpPoly=true;picture.samples={{180,260},{320,260},{320,340},{180,340}};
        Stroke half=picture;
        auto mixed=std::make_shared<BoardImage>();mixed->w=mixed->h=8;
        for(int i=0;i<64;++i)mixed->pixels.insert(mixed->pixels.end(),{16,48,100,128});
        half.image=mixed;half.samples={{20,260},{120,260},{120,340},{20,340}};
        Stroke pressure;pressure.baseWidth=2;pressure.samples={{-410,340,8},{-210,340,8}};
        auto chalk=Line({-410,405},{-210,405},10,0xff883344);chalk.opacity=.72f;chalk.chalk=true;
        OK(a.Edit({},{red,note,low,picture,half,pressure,chalk}));
        a.SpaceAt(540,200,false);
        std::printf("Page height %.5f, moved %.5f, gaps %zu\n",d.pdfPages[0].h,d.strokes[2].samples[0].y,d.pdfPages[0].gaps.size());OK(std::abs(d.pdfPages[0].h-1700)<.001f && d.strokes[2].samples[0].y==1220);
        a.Undo();OK(std::abs(d.pdfPages[0].h-1500)<.001f && d.strokes[2].samples[0].y==1020);a.Redo();
        a.DoCommand(A::Blank);OK(d.pdfPages.size()==3 && d.pdfPages[1].pageIndex==-1);
        a.Undo();OK(d.pdfPages.size()==2);a.Redo();OK(d.pdfPages.size()==3);
        a.JumpPdfPage(-55);a.RenderNow();a.DoCommand(A::Thumbnails);a.RenderNow();OK(l.thumbs.size()==3);
        auto first=l.thumbs.front().bitmap;
        OK(first && !a.Thumbs(0) && l.thumbs.front().bitmap==first);
        r.Resize(1280,500,1);a.RenderNow();OK(l.thumbs.size()==2);
        OK(l.thumbs.front().bitmap==first);
        a.Thumbs(1);auto last=l.thumbs.back().bitmap;OK(last && !a.Thumbs(2));
        r.Resize(1280,800,1);a.RenderNow();
        OK(l.thumbStart==0 && l.thumbs.size()==3 && l.thumbs.back().bitmap==last);
        r.Resize(1280,220,1.5f);a.RenderNow();OK(l.thumbs.empty());
        r.Resize(1280,800,1);a.RenderNow();OK(l.thumbs.size()==3);
        PASS("Thumbnails reuse overlapping GPU bitmaps, clamp at boundaries and fit the resized panel");
        OK(a.FlushDocument());Document check;OK(ReadDocumentBinary(check,a.m_autosavePath));
        OK(check.layout.size()==3 && check.strokes[1].teacher && check.strokes[3].image);
        auto reopen=std::async(std::launch::async,[src]{
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            auto pdf=ReadPdf(src);winrt::uninit_apartment();return pdf;});
        OK(AttachPdf(r,check,reopen.get(),err) && std::abs(check.pdfPages[0].h-1700)<.001f);
        PngOptions png;png.page=0;png.scale=1;
        OK(ExportDocumentToPng(r,check,L"full.png",err,png));
        OK(ExportDocumentToPng(r,d,L"annotated.png",err,png));
        a.BeginBatch(GetExeDir()+L"\\batch",1);a.m_exportTask.wait();a.CompleteBatch();
        OK(std::filesystem::exists("batch-3.png"));
        PASS("Insert gap, blank sheet, thumbnails, multi-step undo, reopen and batch export");
        auto lease=PinPdfSource(d);OK(lease);
        auto otherPath=d.pdfPath;d.pdfPath=GetExeDir()+L"\\full.png";OK(!PinPdfSource(d));d.pdfPath=otherPath;
        PASS("Reject a different source at vector export time");
        outputName=GetExeDir()+L"\\annotated.pdf";
        key('P',true,true);OK(a.m_exportTask.valid());a.m_exportTask.wait();a.CompleteBatch();
        OK(std::filesystem::exists("annotated.pdf"));
        PASS("PDF export from executable");
        auto originalSize=std::filesystem::file_size(outputName);
        int prompts=confirmations;
        reply=IDNO;key('P',true,true);OK(!a.m_exportTask.valid() && confirmations==prompts+1);
        reply=IDYES;key('P',true,true);reply=IDNO;
        OK(a.m_exportTask.valid());a.m_exportTask.wait();a.CompleteBatch();
        OK(std::filesystem::exists("annotated (2).pdf") && std::filesystem::file_size(outputName)==originalSize);
        PASS("PDF collision offers numbered copy and preserves original on decline or accept");
        wchar_t env[32768]{};
        OK(GetEnvironmentVariableW(L"PATH",env,ARRAYSIZE(env)));
        OK(SetEnvironmentVariableW(L"PATH",GetExeDir().c_str()));
        outputName=GetExeDir()+L"\\offline.pdf";
        key('P',true,true);OK(a.m_exportTask.valid());a.m_exportTask.wait();a.CompleteBatch();
        OK(std::filesystem::exists(outputName) && a.m_toastText.find(L"不可搜索")!=std::wstring::npos);
        auto token=std::make_shared<std::atomic_bool>(false);
        Document curve;curve.paper=PaperKind::Plain;
        Stroke ink;ink.argb=0xff101010;ink.baseWidth=22;ink.opacity=.7f;
        ink.samples={{30,55,4},{83,202,13},{173,40,7},{232,190,18},{53,146,13},{82,59,4},
                     {190,180,9},{170,26,11},{90,160,6},{220,62,14},{236,100,3}};
        ink.UpdateBounds();curve.strokes.push_back(ink);
        auto hidden=Line({-44000,300},{30000,200},100,0xffff0000);hidden.teacher=true;
        curve.strokes.push_back(hidden);
        auto writeNative=[&](const std::wstring& name){
            return std::async(std::launch::async,[&,name]{
                PdfJob job(curve);return job.Run(GetExeDir()+L"\\"+name,token);
            }).get();
        };
        OK(writeNative(L"curve.pdf")==L"已导出带批注的 PDF");
        auto b=ink.bounds;
        curve.pdfPages.push_back({b.left-36,b.top-36,b.right-b.left+72,b.bottom-b.top+72,-1,{},{}});
        PngOptions rasterOpt;rasterOpt.page=0;rasterOpt.scale=4;
        OK(ExportDocumentToPng(r,curve,L"curve.png",err,rasterOpt));
        static std::shared_ptr<std::atomic_bool> abortFlag;
        abortFlag=token;
        onNativePage=[](size_t){*abortFlag=true;};
        OK(writeNative(L"cancel-native.pdf")==L"已取消导出" && !std::filesystem::exists("cancel-native.pdf"));
        onNativePage=nullptr;
        OK(SetEnvironmentVariableW(L"PATH",env));
        PASS("No Python on PATH: native vector whiteboard, raster lecture with vector annotations and cancellation");
        mainSource=d.pdfSource.get();
        onPageRaster=[](const PdfSource* source,D2D1_SIZE_U size){OK(source==mainSource);raster=size;};
        png.scale=4;
        OK(ExportDocumentToPng(r,d,L"large.png",err,png));
        OK(raster.width==4400 && raster.height==6000);
        onPageRaster=[](const PdfSource* source,D2D1_SIZE_U size){OK(source!=mainSource);raster=size;};
        raster={};
        onPngStaged=[](const std::wstring& path){
            staged=path;OK(std::filesystem::exists(path));
            *pngStop=true;
        };
        // Publish the stop token to the hook before the worker can stage its file.
        {
            std::unique_lock guard(*a.m_publish);
            a.BeginBatch(GetExeDir()+L"\\cancel-batch",4);
            OK(a.m_exportTask.valid());
            pngStop=a.m_exportStop;
        }
        a.m_exportTask.wait();a.CompleteBatch();
        OK(!staged.empty() && !std::filesystem::exists(staged) && !std::filesystem::exists("cancel-batch-1.png"));
        OK(raster.width==4400 && raster.height==6000);
        onPageRaster=nullptr;onPngStaged=nullptr;
        PASS("Both 4x modes rasterize PDF at 4400 x 6000 before gap. Batch uses independent PDF and cancels staged PNG");
        for(auto& page:d.pdfPages)page.bitmap.Reset();
        r.MarkDryDirty();a.m_mouseButton=WM_LBUTTONDOWN;
        a.m_isErasing=true;a.RenderNow();a.m_isErasing=false;
        OK(!d.pdfPages.front().bitmap && r.PdfPending());
        a.m_lassoActive=true;a.RenderNow();a.m_lassoActive=false;
        l.dragging=true;a.RenderNow();l.dragging=false;
        OK(!d.pdfPages.front().bitmap && r.PdfPending());
        a.m_mouseButton=0;a.RenderNow();OK(d.pdfPages.front().bitmap);
        PASS("PDF preview defers rasterization during eraser, lasso and lesson input, then resumes");
        auto folder=GetExeDir();
        for(int i=0;i<5;++i)folder+=L"\\"+std::wstring(54,L'a');
        std::filesystem::create_directories(folder);
        auto longPdf=folder+L"\\讲义.pdf";OK(CopyFileW(src.c_str(),longPdf.c_str(),TRUE));
        OK(SetFileAttributesW(longPdf.c_str(),FILE_ATTRIBUTE_READONLY));
        winrt::handle reader{CreateFileW(longPdf.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr)};
        OK(reader);
        d.pdfPages.clear();d.pdfSource.reset();
        a.DoImportPdf(longPdf);OK(a.m_pdfTask.valid());a.m_pdfTask.wait();a.CompleteImport();
        OK(d.pdfPath==longPdf && d.pdfPages.size()==3 && PinPdfSource(d));
        outputName=folder+L"\\export.pdf";
        key('P',true,true);OK(a.m_exportTask.valid());a.m_exportTask.wait();a.CompleteBatch();
        OK(std::filesystem::file_size(outputName)>512);
        a.BeginBatch(folder+L"\\batch",1);OK(a.m_exportTask.valid());a.m_exportTask.wait();a.CompleteBatch();
        OK(std::filesystem::file_size(folder+L"\\batch-3.png")>512);
        reader.close();OK(SetFileAttributesW(longPdf.c_str(),FILE_ATTRIBUTE_NORMAL));
        PASS("Shared read-only long-path PDF: import, pin, Ctrl+Shift+P and batch PNG");
        d.pdfPath=src;d.pdfPages.clear();d.pdfSource.reset();
        auto original=CaptureDocument(d);
        auto load=[&](bool automatic) {
            a.DoImportPdf(GetExeDir()+L"\\different.pdf",automatic);
            OK(a.m_pdfTask.valid());a.m_pdfTask.wait();a.CompleteImport();
        };
        confirmations=0;reply=IDNO;load(true);
        OK(!confirmations && CaptureDocument(d)==original && d.pdfPages.empty());
        load(false);
        OK(confirmations==1 && CaptureDocument(d)==original && d.pdfPages.empty());
        a.ToggleProject(false);reply=IDYES;load(false);
        OK(confirmations==2 && d.strokes.size()==7 && d.layout.empty() && d.pdfPages.size()==1 && l.frozen);
        OK(d.dirty && d.undoStack.empty() && d.redoStack.empty());a.ToggleProject(false);
        PASS("Incompatible PDF relink: automatic and declined preserve layout, accepted keeps strokes and freezes students");
    }
    void minimized(){
        reset();a.ToggleProject(false);a.RenderNow();
        auto style=GetWindowLongPtrW(a.m_hwnd,GWL_STYLE);
        SetWindowLongPtrW(a.m_hwnd,GWL_STYLE,style|WS_MINIMIZE);
        OK(IsIconic(a.m_hwnd));a.ShowToast(L"timer");a.m_toastUntilMs=NowMs()-1;
        SendMessageW(a.m_hwnd,WM_TIMER,kTimerToast,0);
        OK(!KillTimer(a.m_hwnd,kTimerToast));
        a.DoCommand(A::Minutes+1);
        l.beams.push_back({{{640,400}},NowMs()-1550});
        SetTimer(a.m_hwnd,12,16,nullptr);
        auto count=RendererProbe::count;
        auto stats=RendererProbe::teacherStats(r);OK(stats.first && stats.second);
        // Exercise the actual message pump with a minimized, hidden owner.
        auto timer=SetTimer(nullptr,0,650,[](HWND,UINT,UINT_PTR id,DWORD){
            KillTimer(nullptr,id);PostQuitMessage(0);
        });
        OK(timer && a.Run()==0 && RendererProbe::count>count+1 && l.beams.empty());
        OK(RendererProbe::px==0xffffff);
        OK(RendererProbe::teacherStats(r)==stats);
        std::printf("[PASS] Minimized: student frames=%u, teacher composites=0, teacher presents=0\n",RendererProbe::count-count);
        SetWindowLongPtrW(a.m_hwnd,GWL_STYLE,style);
        a.RenderNow();OK(RendererProbe::teacherStats(r).second>stats.second);
        a.DoCommand(A::FinishTime);a.ToggleProject(false);
        PASS("Minimized teacher: live student refresh, laser expiry, timer updates and toast timer cleanup");
    }
    void panelsAndHistory(){
        reset();
        auto src=GetExeDir()+L"\\lecture.pdf";
        auto load=[&](const std::wstring& path){
            a.DoImportPdf(path);OK(a.m_pdfTask.valid());a.m_pdfTask.wait();a.CompleteImport();
        };
        load(src);a.RenderNow();key(VK_F6);OK(l.thumbs.size()==2);
        auto wheel=[&](int x,int y){
            POINT p{x,y};ClientToScreen(a.m_hwnd,&p);
            SendMessageW(a.m_hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),MAKELPARAM(p.x,p.y));
        };
        float cy=d.camY;
        auto button=r.GetHudButton(0);OK(button);
        auto target=Center(button->rect);int x=int(target.x),y=int(target.y);
        OK(r.HitTestHud(float(x),float(y))>=0);
        mouse(WM_LBUTTONDOWN,55,int(r.ToolbarBottom()+50));OK(l.thumbPick==0);
        mouse(WM_MOUSEMOVE,x,y);a.RenderNow();
        OK(a.m_hoveredBtn==-1 && a.m_pressedBtn==-1 && !a.m_hudCaptured);
        mouse(WM_LBUTTONUP,x,y);OK(l.thumbPick==-1 && l.thumbStart==0 && d.camY==cy);
        PASS("Thumbnail drag across real toolbar button stays captured without hover or click");
        drag(50,630,400,520);OK(d.strokes.empty() && l.thumbStart==0);
        wheel(50,630);OK(d.camY==cy);
        wheel(50,15);OK(d.camY!=cy);cy=d.camY;
        wheel(50,790);OK(d.camY!=cy);cy=d.camY;
        r.Resize(1280,220,1);a.RenderNow();OK(l.thumbs.empty());
        wheel(50,160);OK(d.camY!=cy);
        r.Resize(1280,800,1);a.RenderNow();
        PASS("Thumbnail padding captures clicks, wheel outside displayed panel still scrolls canvas");
        a.ToggleProject(false);a.RenderNow();
        a.AddGroup({Line({10,20},{400,20},4,0xff554433)});
        a.AddGroup({Line({10,40},{400,40},4,0xff554433)});a.Undo();
        a.m_selected={0};a.UpdateSelectionBounds();
        l.covers.push_back({100,100,150,150});a.MarkSaved();
        auto before=CaptureDocument(d);
        a.DoImportPdf(src);OK(!a.m_pdfTask.valid() && d.undoStack.size()==1 && d.redoStack.size()==1);
        OK(l.covers.size()==1 && !l.frozen && a.m_selected.size()==1 && CaptureDocument(d)==before);
        a.SpaceAt(50000,500,false);
        OK(!d.dirty && !l.frozen && l.covers.size()==1 && !l.thumbs.empty() && CaptureDocument(d)==before);
        OK(d.undoStack.size()==1 && d.redoStack.size()==1 && d.layout.empty());
        reply=IDYES;load(GetExeDir()+L"\\different.pdf");
        OK(d.pdfPages.size()==1 && d.undoStack.size()==1 && d.redoStack.size()==1);
        a.Redo();OK(d.strokes.size()==2 && d.pdfPages.size()==1);a.Undo();
        a.ToggleProject(false);
        PASS("Reopen unchanged PDF and insert below content are no-ops. Plain ink history survives PDF replacement");
        auto vectorExport=[&](std::wstring name){
            outputName=GetExeDir()+L"\\"+name+L".pdf";
            key('P',true,true);OK(a.m_exportTask.valid());a.m_exportTask.wait();a.CompleteBatch();
            OK(std::filesystem::file_size(outputName)>512);
        };
        a.SpaceAt(300,40000004.f,false);
        OK(d.layout.size()==1 && d.layout[0].NeedsSourceHeight());
        auto precise=CaptureDocument(d);OK(precise.starts_with("INKS0003"));
        Document restored;
        OK(ReadSnapshot(restored,{precise,{}}) && CaptureDocument(restored)==precise);
        OK(!ReadSnapshot(restored,{precise.substr(0,precise.size()-1),{}}));
        d=std::move(restored);auto path=d.pdfPath;
        a.DoImportPdf(path,true);a.m_pdfTask.wait();a.CompleteImport();
        OK(d.pdfPages.size()==1 && std::abs(d.pdfPages[0].OriginalHeight()-1100.f*440/600)<.1f);
        vectorExport(L"huge-gap");
        reset();Stroke pressure;pressure.samples={{0,40,.5f},{300000,1500,8},{600000,200,.6f}};
        a.AddGroup({pressure});vectorExport(L"wide");
        PASS("40 million unit gap persists, reloads and exports. Extra-wide pressure board exported");
    }
    void cancelPdf(bool close){
        reset();
        auto stroke=Line({0,0},{650,320},2,0xff123456);
        a.DoImportPdf(GetExeDir()+L"\\lecture.pdf");OK(a.m_pdfTask.valid());a.m_pdfTask.wait();a.CompleteImport();
        OK(d.pdfPages.size()==2);
        d.strokes.assign(2000,stroke);
        started=false;helper=nullptr;
        onPdfStart=[](HANDLE process,const std::wstring& input,const std::wstring& script,const std::wstring& output) {
            OK(DuplicateHandle(GetCurrentProcess(),process,GetCurrentProcess(),&helper,SYNCHRONIZE,FALSE,0));
            scratch={input,script,output};
            started=true;
        };
        outputName=GetExeDir()+(close?L"\\closed.pdf":L"\\escaped.pdf");
        key('P',true,true);OK(a.m_exportTask.valid());
        for(int i=0;i<2500 && !started;++i)Sleep(2);
        OK(started && WaitForSingleObject(helper,0)==WAIT_TIMEOUT);
        OK(std::filesystem::exists(scratch[0]) && std::filesystem::exists(scratch[1]));
        double begin=NowMs();
        if(close)SendMessageW(a.m_hwnd,WM_CLOSE,0,0);
        else key(VK_ESCAPE);
        OK(a.m_exportTask.wait_for(std::chrono::seconds(3))==std::future_status::ready);
        OK(a.m_exportTask.get()==L"已取消导出");
        OK(WaitForSingleObject(helper,0)==WAIT_OBJECT_0);CloseHandle(helper);
        for(auto& path:scratch)OK(!std::filesystem::exists(path));
        OK(!std::filesystem::exists(outputName));
        std::printf("[PASS] %s cancelled active PDF helper and removed all scratch files in %.1f ms\n",close?"Close":"Esc",NowMs()-begin);
    }
    void run(){
        OK(!std::filesystem::exists(GetExeDir()+L"\\autosave.ink"));OK(a.Init(GetModuleHandleW(nullptr),SW_HIDE));
        r.Resize(1280,800,1);reset();live();penAndTools();canceledAndBarrel();sideControls();modes();geometry();dibCases();clipboard();eraserScale();boundsAndIndex();paper();minimized();panelsAndHistory();
        cancelPdf(false);cancelPdf(true);
    }
};
}
int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    ink::InkRegression run;run.run();
}
