#include "ink_app.h"

namespace ink {
namespace {
#ifdef AI_TEST
const std::wstring guideKey=L"Software\\InkStudioTourTest-"+std::to_wstring(GetCurrentProcessId());
#else
const std::wstring guideKey=L"Software\\InkStudio";
#endif
bool SeenGuide(){
    DWORD seen=0,size=sizeof(seen);
    return RegGetValueW(HKEY_CURRENT_USER,guideKey.c_str(),L"TutorialSeen",RRF_RT_REG_DWORD,
        nullptr,&seen,&size)==ERROR_SUCCESS && seen==1;
}
}
void InkApp::OpenTutorial(bool firstRun){
    if(m_tour.Visible() || HasGesture() || lesson.guard.Contact() || (firstRun && SeenGuide()))return;
    ClearSideGuard();
    // Never leave a send-on-release selection armed after reading help.
    if(lesson.mode==Mode::Solve){lesson.mode=Mode::Write;m_toastUntilMs=0;}
    m_tour={};m_tour.page=0;
    m_tour.pendingToast=m_toastUntilMs>NowMs();
    m_tour.restorePanel=m_ai.SetVisible(false);
    m_spaceDown=false;m_hoverVisible=false;m_hoveredBtn=-1;m_hoverEraser=false;
    RequestRender();
}
void InkApp::TourAction(int action){
    auto& t=m_tour;
    if(!t.Visible()||action<0)return;
    if(action==2 || (action==0 && t.page==3)){
        if(t.restorePanel)m_ai.SetVisible(true);
        if(t.pendingToast)ShowToast(m_toastText);
        t={};
        DWORD seen=1;
        if(RegSetKeyValueW(HKEY_CURRENT_USER,guideKey.c_str(),L"TutorialSeen",REG_DWORD,&seen,sizeof(seen))!=ERROR_SUCCESS)
            ShowToast(L"未能记录教程进度，下次启动可能再次显示");
    }else{
        t.page=std::clamp(t.page+(action==0?1:-1),0,3);
        t.hover=t.focus=-1;
    }
    RequestRender();
}
// Only intercept input on the teacher canvas. Timers, saving and device recovery stay live.
bool InkApp::TourMessage(UINT msg,WPARAM wp,LPARAM lp){
    const bool editing=m_editor.Visible();
    const bool reviewing=m_proposal.Visible();
    auto& t=reviewing?static_cast<Tutorial&>(m_proposal):editing?static_cast<Tutorial&>(m_editor):m_tour;
    auto cancel=[&]{
        bool release=t.mouse&&GetCapture()==m_hwnd;
        t.Release();if(release)ReleaseCapture();RequestRender();
    };
    auto hit=[&](float x,float y){
        if(reviewing)return AgentLayout(float(m_renderer.Width()),float(m_renderer.Height()),m_renderer.DpiScale(),m_proposal).Hit(x,y);
        if(editing)return ShortcutLayout(float(m_renderer.Width()),float(m_renderer.Height()),m_renderer.DpiScale()).Hit(x,y,m_editor);
        return TutorialLayout(float(m_renderer.Width()),float(m_renderer.Height()),m_renderer.DpiScale()).Hit(x,y,t.page);
    };
    auto hover=[&](int id){if(t.hover!=id){t.hover=id;RequestRender();}};
    auto up=[&](int id){
        bool same=id==t.down;
        cancel();if(same){if(reviewing)AgentAction(id);else if(editing)ShortcutAction(id);else TourAction(id);}
    };
    switch(msg){
    case WM_SIZE:case WM_DPICHANGED:case WM_KILLFOCUS:case WM_CANCELMODE:
    case WM_CAPTURECHANGED:case WM_CLOSE:
        if(editing && msg==WM_KILLFOCUS)m_editor.Stop();
        cancel();return false;
    case WM_POINTERCAPTURECHANGED:
        if(t.pointer==GET_POINTERID_WPARAM(wp))cancel();
        return true;
    case WM_MOUSELEAVE:m_mouseTracked=false;hover(-1);return true;
    case WM_POINTERLEAVE:hover(-1);return true;
    case WM_KEYDOWN:case WM_SYSKEYDOWN:{
        if(msg==WM_SYSKEYDOWN && wp==VK_F4 && (KeyMap::EventMods(msg,lp)&KeyMap::alt))return false;
        if(lp&(1<<30))return true;
        if(reviewing){
            if(wp==VK_ESCAPE){cancel();AgentAction(AgentPreview::Reject);}
            else if(!t.Captured() && !KeyMap::Modifiers()){
                if(wp==VK_TAB){t.focus=t.focus==AgentPreview::Reject?AgentPreview::Apply:AgentPreview::Reject;RequestRender();}
                if(wp==VK_RETURN)AgentAction(t.focus);
            }
            return true;
        }
        UINT mods=KeyMap::EventMods(msg,lp);
        if(editing){EditorKey(UINT(wp),mods);return true;}
        if(!t.Captured() && m_keys.Lookup(UINT(wp)|mods)==HelpTour){TourAction(2);return true;}
        if((GetKeyState(VK_MENU)|GetKeyState(VK_CONTROL)|GetKeyState(VK_LWIN)|GetKeyState(VK_RWIN))&0x8000)return true;
        if(wp==VK_ESCAPE && !(GetKeyState(VK_SHIFT)&0x8000)){cancel();TourAction(2);return true;}
        if(t.Captured())return true;
        if(wp==VK_TAB){
            bool reverse=GetKeyState(VK_SHIFT)&0x8000;
            int k=t.focus<0?(reverse?0:2):t.focus;
            do{k=(k+(reverse?2:1))%3;}while(!t.page&&k==1);
            t.focus=k;RequestRender();return true;
        }
        if(GetKeyState(VK_SHIFT)&0x8000)return true;
        if(wp==VK_RETURN || wp==VK_SPACE)TourAction(std::max(0,t.focus));
        if(wp==VK_RIGHT || wp==VK_NEXT)TourAction(0);
        if((wp==VK_LEFT || wp==VK_PRIOR)&&t.page>0)TourAction(1);
        return true;}
    case WM_KEYUP:case WM_SYSKEYUP:case WM_CHAR:case WM_SYSCHAR:case WM_CONTEXTMENU:return true;
    case WM_MOUSEWHEEL:
        if(editing && !t.Captured() && m_editor.recording<0 && !m_editor.confirmDefaults){
            m_editor.Switch(std::clamp(t.page+(GET_WHEEL_DELTA_WPARAM(wp)>0?-1:1),0,KeyMap::categories-1));RequestRender();
        }
        return true;
    case WM_MOUSEHWHEEL:case WM_RBUTTONDOWN:case WM_RBUTTONUP:
    case WM_MBUTTONDOWN:case WM_MBUTTONUP:case WM_XBUTTONDOWN:case WM_XBUTTONUP:
    case ai::PickMessage:return true;
    case ai::InsertMessage:m_ai.TakePlot();m_ai.InsertResult(false);return true;
    case WM_DROPFILES:DragFinish(reinterpret_cast<HDROP>(wp));return true;
    case WM_MOUSEMOVE:case WM_LBUTTONDOWN:case WM_LBUTTONUP:{
        if(t.pointer)return true;
        if(!m_mouseTracked && msg==WM_MOUSEMOVE){
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,m_hwnd,0};
            m_mouseTracked=TrackMouseEvent(&track)!=FALSE;
        }
        int id=hit(float(GET_X_LPARAM(lp)),float(GET_Y_LPARAM(lp)));
        if(msg==WM_LBUTTONDOWN&&!t.mouse){
            t.mouse=true;t.down=id;if(!editing)t.focus=-1;SetCapture(m_hwnd);RequestRender();
        }
        if(msg==WM_LBUTTONUP&&t.mouse)up(id);else hover(id);
        return true;}
    case WM_POINTERDOWN:case WM_POINTERUPDATE:case WM_POINTERUP:{
        auto pid=GET_POINTERID_WPARAM(wp);
        POINTER_INPUT_TYPE type{};
        if(!t.pointer && GetPointerType(pid,&type) && type==PT_MOUSE)return false;
        if(t.mouse || (t.pointer && pid!=t.pointer))return true;
        POINTER_INFO info{};
        if(!GetPointerInfo(pid,&info)||(info.pointerFlags&POINTER_FLAG_CANCELED)){
            if(t.pointer==pid)cancel();
            return true;
        }
        auto point=PointerToClientFloat(m_hwnd,info);
        int id=hit(point.x,point.y);
        if(msg==WM_POINTERDOWN){t.pointer=pid;t.down=id;if(!editing)t.focus=-1;RequestRender();}
        if(msg==WM_POINTERUP&&t.pointer==pid)up(id);else hover(id);
        return true;}
    }
    return false;
}
} // namespace ink
