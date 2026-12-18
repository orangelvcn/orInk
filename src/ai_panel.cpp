#define NOMINMAX
#include "ai_panel.h"
#include "ai_client.h"
#include <shlobj.h>
#include <wincrypt.h>
#include <utility>
#include <wrl.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <algorithm>
#include <string>
#include "WebView2.h"
#include "shortcuts.h"

namespace ink::ai {
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Callback;
using namespace winrt::Windows::Data::Json;
using J=JsonObject;
using S=std::wstring;
static S Field(const J& o,LPCWSTR k){return S(o.GetNamedString(k,L""));}
static void Put(const J& o,LPCWSTR k,const S& v){o.SetNamedValue(k,JsonValue::CreateStringValue(v));}
static void Flag(const J& o,LPCWSTR k,bool v){o.SetNamedValue(k,JsonValue::CreateBooleanValue(v));}
static S Resource(int id) {
    auto h=FindResourceW(nullptr,MAKEINTRESOURCEW(id),RT_RCDATA);
    if(!h)throw winrt::hresult_error(E_FAIL);
    auto resource=LoadResource(nullptr,h);
    if(!resource || !SizeofResource(nullptr,h))throw winrt::hresult_error(E_FAIL);
    auto p=LockResource(resource);
    if(!p)throw winrt::hresult_error(E_FAIL);
    return S(winrt::to_hstring(std::string_view(static_cast<char*>(p),SizeofResource(nullptr,h))));
}

struct Panel::State:std::enable_shared_from_this<State>{
    HWND window=nullptr;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    Profiles profiles;
    Settings prefs;
    int slot=0;
    unsigned generation=1;
    bool configured=false,ready=false,failed=false,editing=false,startOnReady=false;
    UINT firstKey,secondKey;
    S pickLabel;
    std::vector<UINT> classroom;
    State(UINT a,UINT b,const S& label,const std::vector<UINT>& keys):firstKey(a),secondKey(b),pickLabel(label),classroom(keys){
        if(ReadProfiles(profiles) && profiles.active>=0){
            slot=profiles.active;prefs=*profiles.slots[slot];configured=true;
        }
    }
    bool Commit(const Settings& s){
        auto next=profiles;next.slots[slot]=s;next.active=slot;
        if(!WriteProfiles(next))return false;
        profiles=std::move(next);prefs=s;configured=true;return true;
    }
    S image,question,proposal,task,autonomous;
    bool writing=false;
    std::string insert;
    History history;
    std::shared_ptr<Job> job;
    size_t rendered=0;
#ifdef AI_TEST
    bool passed=false;
#endif
    ~State(){
        if(job)job->stop=true;
        if(window)DestroyWindow(window);
    }
    static LRESULT CALLBACK Proc(HWND w,UINT m,WPARAM a,LPARAM b){
        if(m==WM_NCCREATE)SetWindowLongPtrW(w,GWLP_USERDATA,LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(b)->lpCreateParams));
        auto p=reinterpret_cast<State*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        if(p)try{
            switch(m){
            case WM_CLOSE:
                p->autonomous.clear();
                if(p->writing)PostMessageW(GetWindow(w,GW_OWNER),StopMessage,0,0);
                p->Cancel();
                if(p->editing){p->editing=!p->configured;p->slot=std::max(0,p->profiles.active);p->Config();}
                ShowWindow(w,SW_HIDE);return 0;
            case WM_TIMER:
                if(a==1)p->Poll();
                if(a==2 && !p->ready)p->Fail();
                return 0;
            case WM_SIZE:p->Resize();return 0;
            case WM_MOVE:if(p->controller)p->controller->NotifyParentWindowPositionChanged();break;
            case WM_GETMINMAXINFO:{
                auto size=reinterpret_cast<MINMAXINFO*>(b);
                size->ptMinTrackSize={MulDiv(324,GetDpiForWindow(w),96),MulDiv(420,GetDpiForWindow(w),96)};
                return 0;}
            case WM_DPICHANGED:{
                auto r=reinterpret_cast<RECT*>(b);
                SetWindowPos(w,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);return 0;}
            case WM_PAINT:{
                PAINTSTRUCT paint{};auto dc=BeginPaint(w,&paint);RECT rc{};GetClientRect(w,&rc);
                DrawTextW(dc,p->failed?L"请安装或修复 Microsoft Edge WebView2 运行时\n然后重新打开解题面板。":L"正在准备解题面板…",-1,&rc,DT_CENTER|DT_WORDBREAK);
                EndPaint(w,&paint);return 0;}
            case WM_DESTROY:
                if(p->job)p->job->stop=true;
                if(p->controller)p->controller->Close();
                p->view.Reset();p->controller.Reset();p->window=nullptr;
                SetWindowLongPtrW(w,GWLP_USERDATA,0);return 0;
            }
        }catch(...){p->Fail();}
        return DefWindowProcW(w,m,a,b);
    }
    void Resize(){
        if(controller){RECT r{};GetClientRect(window,&r);controller->put_Bounds(r);}
    }
    void Fail(){
        autonomous.clear();
        if(writing && window)PostMessageW(GetWindow(window,GW_OWNER),StopMessage,0,0);
        failed=true;ready=startOnReady=false;
        if(job)job->stop=true;
        job.reset();image.clear();history.clear();proposal.clear();
        if(window){
            KillTimer(window,1);KillTimer(window,2);
            if(controller)controller->put_IsVisible(FALSE);
            InvalidateRect(window,nullptr,TRUE);
        }
    }
    void Create(HWND owner){
        WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=Proc;
        wc.lpszClassName=L"InkAiTeacher";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        wc.hbrBackground=GetSysColorBrush(COLOR_WINDOW);RegisterClassW(&wc);
        RECT r{};GetWindowRect(owner,&r);
        MONITORINFO info{sizeof(MONITORINFO)};GetMonitorInfoW(MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST),&info);
        auto work=info.rcWork;auto dpi=GetDpiForWindow(owner);
        LONG width=std::min(LONG(MulDiv(442,dpi,96)),work.right-work.left);
        LONG height=std::min(std::max(r.bottom-r.top-70,LONG(MulDiv(650,dpi,96))),work.bottom-work.top);
        auto x=std::clamp(r.right-width-12,work.left,work.right-width);
        auto y=std::clamp(r.top+54,work.top,work.bottom-height);
#ifdef AI_TEST
        x=-12000;y=-12000;
#endif
        window=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,L"InkStudio   ·   AI 解题助手    /    教师端",
            WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|WS_CLIPCHILDREN,
            x,y,width,height,owner,nullptr,wc.hInstance,this);
        if(!window){failed=true;MessageBoxW(owner,L"无法打开解题面板",L"InkStudio",MB_ICONERROR);return;}
        SetTimer(window,2,20000,nullptr);
        try{
            PWSTR root=nullptr;
            winrt::check_hresult(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&root));
            S dir=S(root)+L"\\InkStudio\\WebView2";CoTaskMemFree(root);
#ifdef AI_TEST
            wchar_t cwd[32768]{};GetCurrentDirectoryW(32768,cwd);dir=S(cwd)+L"\\WebView2";
#endif
            auto weak=weak_from_this();
            auto done=Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [weak](HRESULT hr,ICoreWebView2Environment* env)->HRESULT{
                    if(auto self=weak.lock();self && self->window && !self->failed){
                        auto made=Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                            [weak](HRESULT result,ICoreWebView2Controller* c)->HRESULT{
                                if(auto p=weak.lock();p && p->window && !p->failed)try{
                                    if(FAILED(result) || !c)p->Fail();else p->Init(c);
                                }catch(...){p->Fail();}
                                return S_OK;
                            });
                        if(FAILED(hr) || !env || FAILED(env->CreateCoreWebView2Controller(self->window,made.Get())))self->Fail();
                    }
                    return S_OK;
                });
            winrt::check_hresult(CreateCoreWebView2EnvironmentWithOptions(nullptr,dir.c_str(),nullptr,done.Get()));
        }catch(...){Fail();}
    }
    void Init(ICoreWebView2Controller* c){
        controller=c;Resize();
        winrt::check_hresult(c->get_CoreWebView2(&view));
        ComPtr<ICoreWebView2Settings> settings;
        winrt::check_hresult(view->get_Settings(&settings));
        settings->put_AreDevToolsEnabled(FALSE);settings->put_AreDefaultContextMenusEnabled(FALSE);
        settings->put_AreHostObjectsAllowed(FALSE);settings->put_AreDefaultScriptDialogsEnabled(FALSE);
        ComPtr<ICoreWebView2Settings3> third;
        if(SUCCEEDED(settings.As(&third)))third->put_AreBrowserAcceleratorKeysEnabled(FALSE);
        ComPtr<ICoreWebView2Settings4> fourth;
        if(SUCCEEDED(settings.As(&fourth))){
            fourth->put_IsPasswordAutosaveEnabled(FALSE);fourth->put_IsGeneralAutofillEnabled(FALSE);
        }
        EventRegistrationToken token{};
        winrt::check_hresult(view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
            [first=true](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* args)mutable->HRESULT{
                if(!first)args->put_Cancel(TRUE);
                first=false;return S_OK;
            }).Get(),&token));
        winrt::check_hresult(view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
            [](ICoreWebView2*,ICoreWebView2NewWindowRequestedEventArgs* args)->HRESULT{return args->put_Handled(TRUE);}
        ).Get(),&token));
        auto weak=weak_from_this();
        winrt::check_hresult(view->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>(
            [weak](ICoreWebView2*,ICoreWebView2ProcessFailedEventArgs*)->HRESULT{
                if(auto p=weak.lock())p->Fail();return S_OK;
            }).Get(),&token));
        winrt::check_hresult(view->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
            [weak](ICoreWebView2*,ICoreWebView2WebMessageReceivedEventArgs* args)->HRESULT{
                if(auto p=weak.lock();p && p->window && !p->failed){
                    LPWSTR raw=nullptr;
                    if(SUCCEEDED(args->get_WebMessageAsJson(&raw))){
                        try{p->Receive(J::Parse(raw));}catch(...){p->Fail();}
                        CoTaskMemFree(raw);
                    }
                }
                return S_OK;
            }).Get(),&token));
        auto html=Resource(102);html.replace(html.find(L"/*KATEX*/"),9,Resource(103));
        html.replace(html.find(L"/*PLOT*/"),8,Resource(104));
        winrt::check_hresult(view->NavigateToString(html.c_str()));
    }
    void Send(const S& action,J data=J{}){
        if(!ready || !view)return;
        Put(data,L"action",action);Put(data,L"generation",std::to_wstring(generation));
        if(FAILED(view->PostWebMessageAsJson(data.Stringify().c_str())))Fail();
    }
    void Notice(const S& msg){J data;Put(data,L"text",msg);Send(L"notice",data);}
    void Shortcuts(){
        J data;
        Put(data,L"first",std::to_wstring(firstKey));Put(data,L"second",std::to_wstring(secondKey));
        JsonArray keys;
        for(auto k:classroom)keys.Append(JsonValue::CreateNumberValue(k));
        data.SetNamedValue(L"classroom",keys);
        Put(data,L"label",pickLabel);Send(L"shortcuts",data);
    }
    void Config(){
        J data;
        auto s=editing?profiles.slots[slot].value_or(Settings{}):prefs;
        Put(data,L"api",s.api);Put(data,L"base",s.base);Put(data,L"model",s.model);
        Put(data,L"prompt",s.prompt);Put(data,L"limit",s.limit);Put(data,L"mode",s.mode);Put(data,L"effort",s.effort);
        Put(data,L"slot",std::to_wstring(slot));
        for(size_t i=0;i<profiles.slots.size();++i){
            const auto& entry=profiles.slots[i];
            S title=std::to_wstring(i+1)+L" · "+(entry?entry->model:L"空配置");
            if(int(i)==profiles.active)title+=L"（当前）";
            Put(data,(L"slot"+std::to_wstring(i)).c_str(),title);
        }
        Flag(data,L"stream",s.stream);Flag(data,L"saved",configured);Flag(data,L"hasKey",!s.key.empty());
        Flag(data,L"occupied",profiles.slots[slot].has_value());
        Flag(data,L"editing",editing);Send(L"config",data);Shortcuts();
    }
    bool Cancel(){
        if(!job && !startOnReady)return false;
        if(job)job->stop=true;
        startOnReady=false;job.reset();KillTimer(window,1);Send(L"stop");return true;
    }
    void Clear(){
        Cancel();++generation;image.clear();insert.clear();proposal.clear();task.clear();autonomous.clear();writing=false;question.clear();history.clear();Send(L"clear");
    }
    void Start(S q,bool fresh,S kind={}){
        if(job || !ready || !configured || editing || q.empty() || q.size()>2048)return;
        task=std::move(kind);
        if(fresh)history.clear();
        if(history.size()>=8)history.erase(history.begin()+1);
        rendered=0;question=std::move(q);
        J data;Put(data,L"question",question);Put(data,L"task",task);Flag(data,L"fresh",fresh);Send(L"start",data);
        if(!ready || !SetTimer(window,1,65,nullptr)){Fail();return;}
        if(task.empty()){job=Ask(prefs,image,history,question);return;}
        auto s=prefs;s.mode.clear();s.limit.clear();
        if(task==L"write")
            s.prompt=L"按要求编写一张课堂题卡。只输出正文，不带标题，不要 Markdown 或 LaTeX，数学符号用 Unicode。"
                     L"控制在 240 字和 10 行内。除非要求解析，否则不含解答。";
        else{
            s.prompt=LR"(把需求转成 InkStudio 配置。只输出单个 JSON 对象，只含明确要求的键，禁止附加说明或代码。例如
{"color":"紫笔","width":4.5,"pen":"钢笔","theme":"墨绿黑板","guide":true,"pressure":true,"shapeHold":false,"shortcuts":{"直线工具":"Ctrl+J","AI 框选解题":["Q","F15"]}}
color 可选黑笔、紫笔、红笔、荧光笔。width 1 到 60。pen 可选钢笔、圆珠笔、粉笔。theme 可选浅色纸张、墨绿黑板、深灰夜览。guide 参考线，pressure 压感，shapeHold 长按转图形。shortcuts 可指定主键字符串或按主键、备用键顺序的双元素数组，空字符串清除两键，数组中空字符串只清对应键。支持 PageUp、PageDown、Delete、Left、Right、Up、Down、F1 至 F24 及 Ctrl、Shift、Alt 组合。最多 10 个动作，不用 Esc、空格和 Ctrl+逗号。无法完成则返回空对象。动作名必须来自以下列表：)";
            for(auto& entry:KeyMap::entries){s.prompt+=entry.label;s.prompt+=L"、";}
        }
        job=Ask(s,{}, {},question);
    }
    void Solve(){
        if(!ready){startOnReady=true;return;}
        startOnReady=false;
        J data;Put(data,L"image",image);Send(L"image",data);
        Start(L"请根据图片中的题目按指定模式作答。",true);
    }
    void Poll(){
        if(!job)return;
        auto result=job->Read();
        if(!result.done && rendered==result.text.size())return;
        J data;Put(data,L"text",result.text.substr(rendered));rendered=result.text.size();
        Put(data,L"error",result.error);Flag(data,L"done",result.done);
        if(result.done){
            KillTimer(window,1);job.reset();
            if(task.empty() && result.error.empty())history.push_back({question,std::move(result.text)});
        }
        Send(L"answer",data);
    }
    void Receive(const J& o){
        auto op=Field(o,L"action");
        if(op==L"ready" && !ready){
            KillTimer(window,2);ready=true;Config();if(startOnReady)Solve();return;
        }
        if(!ready)return;
#ifdef AI_TEST
        if(op==L"bench"){
            auto name=Field(o,L"name");
            if(name.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz")!=S::npos)return;
            auto png=Field(o,L"png");
            std::vector<BYTE> raw(png.size());DWORD size=DWORD(raw.size());
            if(CryptStringToBinaryW(png.c_str(),DWORD(png.size()),CRYPT_STRING_BASE64,raw.data(),&size,nullptr,nullptr)){
                FILE* f=nullptr;
                if(!_wfopen_s(&f,(L"chart-"+name+L".png").c_str(),L"wb")){fwrite(raw.data(),1,size,f);fclose(f);}
            }
            std::printf("PLOT %ls first %.2f ms median %.2f ms p95 %.2f ms encode %.2f ms\n",name.c_str(),
                o.GetNamedNumber(L"cold"),o.GetNamedNumber(L"median"),o.GetNamedNumber(L"p95"),o.GetNamedNumber(L"encode"));
            return;
        }
        if(op==L"pass"){passed=true;return;}
#endif
        if(Field(o,L"generation")!=std::to_wstring(generation))return;
        if(!autonomous.empty()){if(op==L"stop")autonomous.clear();return;}
        if(writing){if(op==L"stop")PostMessageW(GetWindow(window,GW_OWNER),StopMessage,0,0);return;}
        if(op==L"stop"){Cancel();return;}
        if(op==L"clear"){Clear();return;}
        if(job)return;
        if(op==L"settings"){slot=std::max(0,profiles.active);editing=true;Config();return;}
        if(op==L"back" && configured){slot=profiles.active;editing=false;Config();return;}
        if(op==L"slot" && editing){
            auto id=Field(o,L"slot");
            if(id.size()==1 && id[0]>=L'0' && id[0]<=L'4'){slot=id[0]-L'0';Config();}
            return;
        }
        if(editing && Field(o,L"slot")!=std::to_wstring(slot))return;
        if(op==L"forget" && editing){
            auto next=profiles;next.slots[slot].reset();
            if(slot==next.active)next.active=-1;
            if(!WriteProfiles(next)){Notice(L"无法删除配置");return;}
            if(slot==profiles.active){Clear();configured=false;prefs=Settings{};}
            profiles=std::move(next);Config();return;
        }
        if(op==L"save" && editing){
            Settings s=profiles.slots[slot].value_or(Settings{});
            bool changed=s.base!=Field(o,L"base") || s.api!=Field(o,L"api");
            s.effort=Field(o,L"effort");
            s.api=Field(o,L"api");s.base=Field(o,L"base");s.model=Field(o,L"model");s.prompt=Field(o,L"prompt");
            s.stream=o.GetNamedBoolean(L"stream");
            auto key=Field(o,L"key");
            if(changed || !key.empty())s.key=key;
            if(auto error=Validate(s);!error.empty()){Notice(error);return;}
            bool reset=slot!=profiles.active || changed || s.key!=prefs.key || s.model!=prefs.model;
            if(!Commit(s)){Notice(L"Windows 无法加密保存配置");return;}
            if(reset)Clear();
            editing=false;Config();return;
        }
        if(!configured || editing)return;
        if(op==L"autonomous"){
            if(!autonomous.empty())return;
            autonomous=Field(o,L"text");
            WPARAM options=(o.GetNamedBoolean(L"zones",false)?1:0)|(o.GetNamedBoolean(L"autoPlay",false)?2:0);
            if(!PostMessageW(GetWindow(window,GW_OWNER),RunMessage,options,0))autonomous.clear();
            return;
        }
        if(op==L"agentAsk"){
            S kind=Field(o,L"kind");
            if(kind==L"write" || kind==L"configure")Start(Field(o,L"text"),false,kind);
            return;
        }
        if(op==L"agent"){
            if(!proposal.empty())return;
            proposal=Field(o,L"json");
            if(proposal.empty() || proposal.size()>8192 || !PostMessageW(GetWindow(window,GW_OWNER),AgentMessage,0,0)){
                proposal.clear();Notice(L"提议为空、过长或画板暂时不可用");
            }
            return;
        }
        if(op==L"insert"){
            S png=Field(o,L"png");
            DWORD bytes=0;
            if(png.size()>4*1024*1024 || !png.starts_with(L"iVBOR") ||
                !CryptStringToBinaryW(png.c_str(),DWORD(png.size()),CRYPT_STRING_BASE64,nullptr,&bytes,nullptr,nullptr)){
                Notice(L"图像过大或数据不完整，请减少图形数量后重试");return;
            }
            std::string raw(bytes,0);
            if(!CryptStringToBinaryW(png.c_str(),DWORD(png.size()),CRYPT_STRING_BASE64,
                reinterpret_cast<BYTE*>(raw.data()),&bytes,nullptr,nullptr)){Notice(L"图像解码失败，请重新绘制");return;}
#ifdef AI_TEST
            FILE* f=nullptr;
            if(!fopen_s(&f,"integral.png","wb")){fwrite(raw.data(),1,raw.size(),f);fclose(f);}
#endif
            insert=std::move(raw);
            auto owner=GetWindow(window,GW_OWNER);
            if(!PostMessageW(owner,InsertMessage,0,0)){insert.clear();Notice(L"无法通知画布，请重新插入");}
        }else if(op==L"prefs"){
            auto s=prefs;s.mode=Field(o,L"mode");s.limit=Field(o,L"limit");
            if(!Commit(s)){Config();Notice(L"无法保存解题偏好");}
        }else if(op==L"classKey"){
            auto code=o.GetNamedNumber(L"code",0);
            if(!startOnReady && IsWindowVisible(window) && std::find(classroom.begin(),classroom.end(),code)!=classroom.end())
                PostMessageW(GetWindow(window,GW_OWNER),ClassKeyMessage,WPARAM(code),0);
        }else if(op==L"pick"){
            auto owner=GetWindow(window,GW_OWNER);
            SetForegroundWindow(owner);PostMessageW(owner,PickMessage,0,0);
        }else if(op==L"retry" && !image.empty())Start(L"请根据图片中的题目按指定模式作答。",true);
        else if(op==L"ask")Start(Field(o,L"text"),false);
    }
};

void Panel::SetPanelKeys(UINT a,UINT b,const S& label,const std::vector<UINT>& keys){
    firstKey=a;secondKey=b;pickLabel=label;classroom=keys;
    if(state){
        state->firstKey=a;state->secondKey=b;state->pickLabel=label;state->classroom=keys;
        if(state->ready)state->Shortcuts();
    }
}
void Panel::Show(HWND owner,bool settings){
    if(!state || state->failed)state=std::make_shared<State>(firstKey,secondKey,pickLabel,classroom);
    auto& p=*state;
    if(!p.window)p.Create(owner);
    if(!p.window)return;
    if(!p.configured || (settings && !p.job && !p.startOnReady)){p.editing=true;if(p.ready)p.Config();}
    else if(settings && p.job)p.Notice(L"请先停止或等待解题完成，再修改接口");
    ShowWindow(p.window,SW_SHOW);
}
bool Panel::Prepare(HWND owner){
    if(!state || state->failed)state=std::make_shared<State>(firstKey,secondKey,pickLabel,classroom);
    if(!state->configured || state->editing){Show(owner);return false;}
    state->Cancel();
    if(state->window)ShowWindow(state->window,SW_HIDE);
    return true;
}
bool Panel::Submit(HWND owner,std::vector<unsigned char> png){
    if(!state || !state->configured || state->editing || state->failed)return false;
    auto encoded=Encode(png);
    if(encoded.empty())return false;
    auto& p=*state;
    p.Clear();
    if(!p.window)p.Create(owner);
    if(p.failed || !p.window)return false;
    ShowWindow(p.window,SW_SHOWNOACTIVATE);
    p.image=std::move(encoded);p.Solve();return !p.failed;
}
bool Panel::SetVisible(bool visible){
    if(!state || !state->window)return false;
    return ShowWindow(state->window,visible?SW_SHOWNOACTIVATE:SW_HIDE)!=FALSE;
}
void Panel::ChangeDocument(){
    if(!state)return;
    auto& p=*state;
    if(p.window)ShowWindow(p.window,SW_HIDE);
    p.Clear();p.editing=!p.configured;p.slot=std::max(0,p.profiles.active);
    if(p.ready)p.Config();
}
void Panel::InsertResult(bool inserted){
    if(!state || !state->window)return;
    if(!inserted){state->Notice(L"暂时无法插图。请结束当前操作，检查板书容量后重试");return;}
    state->Notice(L"");ShowWindow(state->window,SW_HIDE);SetForegroundWindow(GetWindow(state->window,GW_OWNER));
}
std::wstring Panel::TakeTask(){return state?std::exchange(state->autonomous,{}):S{};}
void Panel::WriterStatus(const S& msg,bool running){
    if(!state)return;
    state->writing=running;J d;Put(d,L"text",msg);Flag(d,L"running",running);state->Send(L"writer",d);
}
std::wstring Panel::TakeAgent(){return state?std::exchange(state->proposal,{}):S{};}
void Panel::AgentNotice(const S& error){if(state)state->Notice(error);}
std::string Panel::TakePlot(){return state?std::exchange(state->insert,{}):std::string{};}
bool Panel::Cancel(){return state && state->Cancel();}
void Panel::Reset(){state.reset();}
#ifdef AI_TEST
void Panel::TestSize(int width,int height){
    auto dpi=GetDpiForWindow(state->window);
    SetWindowPos(state->window,nullptr,0,0,MulDiv(width,dpi,96),MulDiv(height,dpi,96),
        SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
}
void Panel::Preview(const wchar_t* path){
    state->passed=false;
    ComPtr<IStream> stream;
    winrt::check_hresult(CreateStreamOnHGlobal(nullptr,TRUE,&stream));
    auto callback=Callback<ICoreWebView2CapturePreviewCompletedHandler>(
        [stream,p=state,name=S(path)](HRESULT hr)->HRESULT{
            STATSTG stat{};HGLOBAL handle=nullptr;
            if(FAILED(hr)||FAILED(stream->Stat(&stat,STATFLAG_NONAME))||FAILED(GetHGlobalFromStream(stream.Get(),&handle)))return E_FAIL;
            auto bytes=GlobalLock(handle);
            if(!bytes)return E_FAIL;
            FILE* f=nullptr;
            if(!_wfopen_s(&f,name.c_str(),L"wb")){
                auto n=stat.cbSize.LowPart;
                p->passed=n>0 && fwrite(bytes,1,n,f)==n;
                fclose(f);
            }
            GlobalUnlock(handle);return S_OK;
        });
    winrt::check_hresult(state->view->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG,stream.Get(),callback.Get()));
}
bool Panel::Ready(){return state && state->ready;}
void Panel::Script(const wchar_t* js){state->passed=false;state->view->ExecuteScript(js,nullptr);}
bool Panel::TestPassed(){return state && state->passed;}
#endif
} // namespace ink::ai
