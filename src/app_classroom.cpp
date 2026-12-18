#include "ink_app.h"
#include "board_io.h"

namespace ink {

LRESULT CALLBACK InkApp::StudentProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    if(msg==WM_NCCREATE) SetWindowLongPtrW(hwnd,GWLP_USERDATA,
        LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto app=reinterpret_cast<InkApp*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(app) {
        if(msg==WM_ERASEBKGND)return 1;
        if(msg==WM_SIZE || msg==WM_PAINT) {
            app->lesson.repaintStudent=true;
            if(msg==WM_PAINT)ValidateRect(hwnd,nullptr);
            app->RequestRender();return 0;
        }
        if(msg==WM_DESTROY) {
            app->m_renderer.Disconnect();app->lesson.student=nullptr;
            app->lesson.frozen=false;app->RequestRender();return 0;
        }
        if(msg==WM_KEYDOWN && wp==VK_ESCAPE){DestroyWindow(hwnd);return 0;}
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

void InkApp::ToggleProject(bool visible) {
    if(lesson.student){DestroyWindow(lesson.student);return;}
    WNDCLASSW wc{};wc.hInstance=GetModuleHandleW(nullptr);wc.lpfnWndProc=StudentProc;
    wc.lpszClassName=L"InkStudentView";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    RegisterClassW(&wc);
    lesson.student=CreateWindowExW(WS_EX_APPWINDOW,wc.lpszClassName,L"InkStudio · 学生画面",
        WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,960,600,nullptr,nullptr,wc.hInstance,this);
    if(!lesson.student){ShowToast(L"学生窗口创建失败");return;}
    lesson.frozen=false;
    if(visible)ShowWindow(lesson.student,SW_SHOWNOACTIVATE);
    RequestRender();
}

bool InkApp::Thumbs(int start) {
    auto& l=lesson;
    if(start<0 || m_doc.pdfPages.empty()){
        l.thumbs.clear();l.thumbStart=-1;return true;
    }
    int total=int(m_doc.pdfPages.size());
    int n=std::clamp(int(((m_renderer.Height()-m_renderer.ToolbarBottom())/m_renderer.DpiScale()-76)/154),0,total);
    start=std::clamp(start,0,total-std::max(1,n));
    if(l.thumbStart==start && int(l.thumbs.size())==n)return false;
    std::vector<PdfPageItem> next;
    next.reserve(n);
    for(int j=start;j<start+n;++j) {
        int old=j-l.thumbStart;
        if(old>=0 && old<int(l.thumbs.size()))next.push_back(std::move(l.thumbs[old]));
        else {
            auto p=m_doc.pdfPages[j];p.bitmap.Reset();MakeThumbnail(m_renderer,m_doc,p);
            next.push_back(std::move(p));
        }
    }
    l.thumbPick=-1;
    l.thumbStart=start;l.thumbs=std::move(next);return true;
}

void InkApp::ClassMenu() {
    if(lesson.guard.Contact())return;
    ClearSideGuard();
    auto& l=lesson;
    auto add=[&](HMENU menu,int id,LPCWSTR title,bool on=false) {
        AppendMenuW(menu,MF_STRING|(on?MF_CHECKED:0),id,m_keys.Menu(id,title).c_str());
    };
    auto group=[](HMENU menu,LPCWSTR title) {
        HMENU sub=CreatePopupMenu();AppendMenuW(menu,MF_POPUP,UINT_PTR(sub),title);return sub;
    };
    auto sep=[](HMENU m){AppendMenuW(m,MF_SEPARATOR,0,nullptr);};
    auto m=CreatePopupMenu();
    add(m,SolveQuestion,L"AI 框选解题",l.mode==Mode::Solve);
    add(m,ShowAi,L"解题助手 · 教师端");
    add(m,AiSettings,L"AI 接口设置");
    auto replay=group(m,L"笔迹回放");
    add(replay,ReplayAgent,L"回放最近一轮 AI 书写");
    add(replay,ReplayView,L"回放选区或当前画面");
    add(replay,404,L"每个作答块后暂停",m_pauseSteps);
    sep(replay);
    for(int i=0;i<4;++i)add(replay,410+i,std::array<LPCWSTR,4>{L"0.5 倍速",L"原速",L"2 倍速",L"4 倍速"}[i],
        m_playSpeed==std::array<float,4>{.5f,1,2,4}[i]);
    add(replay,403,L"撤销最近一轮 AI 操作");
    sep(m);
    add(m,Project,l.student?L"关闭学生窗口":L"打开学生窗口");
    add(m,Freeze,l.frozen?L"同步最新画面":L"冻结学生画面",l.frozen);
    add(m,Private,L"教师私人层",l.privateInk);
    add(m,HideNotes,L"在老师端显示私人笔迹",l.showPrivate);
    add(m,Thumbnails,L"讲义缩略图",l.thumbStart>=0);
    sep(m);
    add(m,Laser,L"渐隐激光笔",l.mode==Mode::Laser);
    add(m,Mask,L"幕布 · 框选或点按揭开",l.mode==Mode::Cover);
    add(m,Reveal,L"揭开全部幕布");add(m,Spotlight,L"聚光灯",l.mode==Mode::Spot);
    auto t=group(m,L"课堂计时");
    for(int n:{1,3,5,10,15,20,30,45,60})add(t,Minutes+n,(std::to_wstring(n)+L" 分钟").c_str());
    add(t,ToggleTime,L"学生可见",l.clockPublic);add(t,FinishTime,L"关闭计时器");
    sep(m);
    auto g=group(m,L"几何作图");
    add(g,Ruler,L"直尺和量角器",l.ruler);add(g,Straight,L"直线工具",l.mode==Mode::Line);
    add(g,Dashes,L"虚线 / 切换选中线型",l.dash);add(g,Vertex,L"拖动顶点",l.mode==Mode::Vertex);
    sep(g);add(g,Normal,L"无箭头",l.arrows==0);add(g,Single,L"单箭头",l.arrows==1);add(g,Double,L"双向箭头",l.arrows==2);
    auto stamps=group(m,L"矢量模板");
    int n=0;
    for(auto name:Lesson::templates)
        add(stamps,StampBase+(++n),name);
    auto p=group(m,L"笔型与底色");
    add(p,Pen,L"钢笔",l.pen==0);add(p,Ball,L"圆珠笔",l.pen==1);add(p,Chalk,L"粉笔",l.pen==2);
    add(p,Guide,L"书写参考线",l.guide);sep(p);
    add(p,Light,L"浅色纸张",!l.theme);add(p,Green,L"墨绿黑板",l.theme==1);add(p,Night,L"深灰夜览",l.theme==2);
    add(m,ErasePart,L"局部橡皮",l.mode==Mode::Cut);
    auto e=group(m,L"选区与剪贴板");
    add(e,Smaller,L"缩小");add(e,Larger,L"放大");
    add(e,Left,L"逆时针 15°");add(e,Right,L"顺时针 15°");
    add(e,Duplicate,L"原生复制一份");add(e,Crop,L"框选裁剪图片");
    add(e,CopyNormal,L"复制含底图");add(e,CopyAlpha,L"复制透明笔迹");
    add(e,PasteAny,L"粘贴");add(e,PastePicture,L"只粘贴图片");
    add(e,Remove,L"删除选区");
    sep(m);add(m,Insert,L"向下拉开空白");add(m,Blank,L"当前页后插空白页");
    add(m,PdfOut,L"导出批注 PDF");add(m,ExitSpecial,L"返回普通笔");
    auto pos=m_menuAnchor.value_or(POINT{});if(!m_menuAnchor)GetCursorPos(&pos);
    int id=TrackPopupMenu(m,TPM_RETURNCMD,pos.x,pos.y,0,m_hwnd,nullptr);
    DestroyMenu(m);if(id)DoCommand(id);
}

void InkApp::DoCommand(int id) {
    auto& l=lesson;
    auto mode=[&](Mode next,bool toggle=true){
        if(toggle && l.mode==next)next=Mode::Write;
        if(next!=Mode::Write && next!=Mode::Crop)ClearSelection();
        l.mode=next;
    };
    switch(id) {
    case SolveQuestion:
        if(l.mode==Mode::Solve)l.mode=Mode::Write;
        else if(m_ai.Prepare(m_hwnd)){
            Thumbs(-1);mode(Mode::Solve,false);
            ShowToast(L"框住一道题，松笔发送公开内容 · Esc 取消");
        }
        break;
    case ShowAi:case AiSettings:
        if(l.mode==Mode::Solve)l.mode=Mode::Write;
        m_ai.Show(m_hwnd,id==AiSettings);break;
    case ReplayAgent:case ReplayView:StartReplay(id==ReplayAgent);break;
    case 403:UndoRun();break;
    case 404:m_pauseSteps=!m_pauseSteps;break;
    case 410:case 411:case 412:case 413:m_playSpeed=std::array<float,4>{.5f,1,2,4}[id-410];break;
    case Teach: ClassMenu();break;
    case Project:ToggleProject();break;
    case Freeze:if(l.student)l.frozen=!l.frozen;else ShowToast(L"请先打开学生窗口");break;
    case Private:ClearSelection();l.privateInk=!l.privateInk;l.showPrivate=true;SelectTool(ToolKind::Pen);break;
    case HideNotes:l.showPrivate=!l.showPrivate;if(!l.showPrivate && l.privateInk){l.privateInk=false;ClearSelection();}break;
    case Laser:mode(Mode::Laser);break;
    case Mask:mode(Mode::Cover);break;
    case Reveal:l.covers.clear();break;
    case Spotlight:mode(Mode::Spot);break;
    case Ruler:
        l.ruler=!l.ruler;
        if(l.ruler) {
            l.axis={m_renderer.Width()*.5f,m_renderer.Height()*.55f};
            if(l.mode!=Mode::Line)SelectTool(m_tool==ToolKind::Highlighter?ToolKind::Highlighter:ToolKind::Pen);
        }
        break;
    case Straight:mode(Mode::Line);break;
    case Dashes:if(m_selected.empty())l.dash=!l.dash;else ChangeSelection(1,0,true);break;
    case Vertex:mode(Mode::Vertex);break;
    case Guide:l.guide=!l.guide;break;
    case ErasePart:mode(Mode::Cut);break;
    case Crop:
        if(m_selected.size()==1 && m_doc.strokes[*m_selected.begin()].image)mode(Mode::Crop);
        else ShowToast(L"请先用套索圈住一张图片的中心");
        break;
    case Insert:mode(Mode::Gap);break;
    case Blank:SpaceAt(0,0,true);break;
    case Thumbnails:if(m_doc.pdfPages.empty())ShowToast(L"请先打开讲义");else Thumbs(l.thumbStart<0?CurrentPage():-1);break;
    case PdfOut:ExportPdf();break;
    case ToggleTime:l.clockPublic=!l.clockPublic;break;
    case FinishTime:l.endTime=0;KillTimer(m_hwnd,13);break;
    case Pen:case Ball:case Chalk:l.pen=id-Pen; SelectTool(ToolKind::Pen);break;
    case Light:case Green:case Night:
        l.theme=id-Light;
        if(l.theme && !m_doc.pdfPath.empty()) ShowToast(L"讲义保持原色，黑板底色用于无 PDF 的板书");
        m_renderer.MarkDryDirty();break;
    case Normal:case Single:case Double:l.arrows=id-Normal;mode(Mode::Line,false);break;
    case Smaller:case Larger:ChangeSelection(id==Smaller?.8f:1.25f,0);break;
    case Left:case Right:ChangeSelection(1,id==Left?-15.f:15.f);break;
    case Duplicate:{
        std::vector<Stroke> group;
        for(size_t i=0;i<m_doc.strokes.size();++i)if(m_selected.contains(i)){
            auto a=m_doc.strokes[i];if(!Transform(a,{},Pt{32,32}*(1/m_doc.camZ),1,0))return;
            group.push_back(std::move(a));
        }
        AddGroup(std::move(group),true);break;}
    case CopyNormal:case CopyAlpha:
        if(l.privateInk) ShowToast(L"私人层禁止复制到系统剪贴板");
        else ShowToast(CopyInk(m_hwnd,m_renderer,m_doc,m_selected,id==CopyAlpha)?L"已复制笔迹和高清图片":L"请检查选区及剪贴板");
        break;
    case PasteAny:case PastePicture:Paste(id==PastePicture);break;
    case ExitSpecial:SelectTool(ToolKind::Pen);break;
    case Remove:DeleteSelection();break;
    default:
        if(id>StampBase && id<=StampBase+9){l.stamp=id-StampBase;mode(Mode::Stamp,false);ShowToast(L"点按画布放置模板");}
        if(id>Minutes && id<=Minutes+60){l.endTime=NowMs()+60000.*(id-Minutes);SetTimer(m_hwnd,13,250,nullptr);}
    }
    RequestRender();
}

void InkApp::RefreshLesson() {
    auto& l=lesson;
    l.Tick(NowMs());
    std::wstring status;
    auto add=[&](std::wstring t){if(!status.empty())status+=L"  ·  ";status+=t;};
    if(l.student)add(l.frozen?L"已冻结 "+m_keys.Label(Freeze):L"同步中");
    if(l.privateInk)add(L"私人层 "+m_keys.Label(Private));
    else if(!l.showPrivate)add(L"已隐藏私人笔迹");
    // The top-left hint owns tool names. Keep sharing and privacy status separate.
    if(l.dash && l.mode!=Mode::Line)add(L"虚线 "+m_keys.Label(Dashes));
    if(l.arrows)add(l.arrows==1?L"单箭头":L"双箭头");
    if(m_play.Active() && l.frozen)add(L"回放待同步 · "+m_keys.Label(Freeze)+L" 同步 · Esc 退出");
    else if(m_play.Active())add((m_play.paused?std::wstring(L"暂停 "):std::wstring(L"回放 "))+
        std::to_wstring(m_play.position)+L"/"+std::to_wstring(m_play.order.size())+L" · "+
        (m_playSpeed<1?L"0.5":std::to_wstring(int(m_playSpeed)))+L"× · 空格暂停 · ←→ 步进 · ↑↓ 调速");
    else if(!m_task.empty())add(L"AI 书写 "+std::to_wstring(m_round)+L" / 24 · Esc 接管");
    else if(m_agentEnabled)add(L"本机 Agent 已授权 · Esc 接管");
    l.label=std::move(status);
}

bool InkApp::BarrelPressed(const POINTER_PEN_INFO& pen) {
    m_barrelHeld=(pen.penFlags&PEN_FLAG_BARREL)!=0;
    if(!m_barrelHeld)m_blockBarrel=false;
    return (pen.penFlags&PEN_FLAG_BARREL) && !m_blockBarrel && !PenIsEraser(pen);
}

void InkApp::ClearSideGuard(){
    if(!lesson.guard.Active())return;
    KillTimer(m_hwnd,kTimerSideGuard);
    bool release=lesson.guard.mouse && !m_mouseButton && GetCapture()==m_hwnd;
    lesson.guard={};
    if(release)ReleaseCapture();
    RequestRender();
}
void InkApp::GuardSwipeEnd(){
    // Hover-only and right-click drivers may promote the tip to a new down event
    // just after release. Only shield the swipe area while this transition settles.
    if(lesson.sideMode!=Lesson::SideMode::Swipe || lesson.guard.Contact())return;
    constexpr UINT settleMs=160;
    if(SetTimer(m_hwnd,kTimerSideGuard,settleMs,nullptr))lesson.guard.until=NowMs()+settleMs;
}
bool InkApp::InSwipeGuard(Pt p){
    if(!lesson.guard.until)return false;
    auto area=lesson.SwipeArea(float(m_renderer.Width()),float(m_renderer.Height()),m_renderer.DpiScale());
    if(NowMs()>=lesson.guard.until || !Contains(area,p)){ClearSideGuard();return false;}
    return true;
}
bool InkApp::GuardTipDown(Pt p){
    if(!InSwipeGuard(p))return false;
    lesson.guard.until=0;
    KillTimer(m_hwnd,kTimerSideGuard);
    RequestRender();return true;
}

void InkApp::StartRadial(Pt p) {
    ClearSideGuard();
    auto& l=lesson;
    float w=float(m_renderer.Width()),h=float(m_renderer.Height());
    l.wheelScale=std::min({m_renderer.DpiScale(),w/304.f,h/300.f});
    float dx=152*l.wheelScale,dy=150*l.wheelScale;
    l.hub={std::clamp(p.x,dx,std::max(dx,w-dx)),std::clamp(p.y,dy,std::max(dy,h-dy))};
    m_penRadial=m_activePointerId!=0;
    l.sector=-1;l.radial=true;l.down=l.cursor=p;
    l.sideMode=Lesson::SideMode::Pending;l.swipe=Lesson::Swipe::None;
    l.menuAt=NowMs()+Lesson::holdMs;
    if(!SetTimer(m_hwnd,kTimerSideMenu,Lesson::holdMs,nullptr))l.sideMode=Lesson::SideMode::Menu;
    RequestRender();
}

bool InkApp::StartLesson(Pt p) {
    auto& l=lesson;auto s=m_renderer.DpiScale();
    auto q=ScreenToWorld(p.x,p.y);
    l.down=l.last=q;l.cursor=l.guideStart=p;l.thumbPick=-1;
    if(l.ruler && (l.mode==Mode::Line || (l.mode==Mode::Write && (m_tool==ToolKind::Pen || m_tool==ToolKind::Highlighter)))) {
        auto local=p-l.axis,u=Axis(l.angle);
        if(std::abs(Dot(local,u))<235*s && Dot(local,ink::Normal(u))>14*s && Dot(local,ink::Normal(u))<42*s) {
            l.rulerStart=l.axis;l.moveRuler=l.dragging=true;return true;
        }
        if(l.Near(p,s)){
            l.guideSnap=true;auto snapped=l.Project(p);
            l.down=l.last=ScreenToWorld(snapped.x,snapped.y);
        }
    }
    if(l.mode==Mode::Write && !l.guideSnap)return false;
    l.dragging=true;
    switch(l.mode) {
    case Mode::Laser:l.beams.push_back({{q}});break;
    case Mode::Cut:l.sweep={q};break;
    case Mode::Vertex:{
        l.edit=SIZE_MAX;float best=15*s/m_doc.camZ;
        m_doc.Query({q.x-best,q.y-best,q.x+best,q.y+best},[&](size_t i,Stroke& a,bool,bool) {
            if(a.image || a.teacher!=l.privateInk || !a.isSharpPoly)return;
            for(size_t j=0;j<a.samples.size();++j) {
                float distance=Len(q-Pos(a.samples[j]));
                if(distance<best){best=distance;l.edit=i;l.vertex=j;}
            }
        });
        if(l.edit!=SIZE_MAX)l.preview=m_doc.strokes[l.edit];break;}
    default:break;
    }
    RequestRender();return true;
}

bool InkApp::MoveLesson(Pt p) {
    auto& l=lesson;l.cursor=p;
    if(l.radial){
        l.SidePoint(p,m_renderer.DpiScale(),NowMs());
        RequestRender();return true;
    }
    if(l.mode==Mode::Spot || l.mode==Mode::Cut || l.mode==Mode::Laser)RequestRender();
    if(!l.dragging)return false;
    if(l.moveRuler){l.axis=l.rulerStart+p-l.guideStart;RequestRender();return true;}
    if(l.guideSnap)p=l.Project(p);
    auto q=ScreenToWorld(p.x,p.y);l.last=q;
    if(l.mode==Mode::Laser && !l.beams.empty()) {
        auto& pts=l.beams.back().points;
        if(Len(pts.back()-q)*m_doc.camZ>=1)pts.push_back(q);
    }
    if(l.mode==Mode::Cut && Len(l.sweep.back()-q)*m_doc.camZ>=1)l.sweep.push_back(q);
    if(l.mode==Mode::Line || l.guideSnap) {
        auto& line=l.preview.emplace(Line(l.down,q,m_currentWidth,m_currentColor,l.dash));
        auto& brush=kPresets[m_activePreset];
        line.highlighter=brush.highlighter;
        line.chalk=l.pen==2 && !brush.highlighter;
        line.opacity=line.chalk?.72f:brush.opacity;
    }
    if(l.mode==Mode::Vertex && l.preview) {
        auto& pts=l.preview->samples;
        const auto& original=m_doc.strokes[l.edit].samples;
        bool closed=original.size()>2 && Len(Pos(original.front())-Pos(original.back()))<.01f;
        pts[l.vertex].x=q.x;pts[l.vertex].y=q.y;
        if(closed && l.vertex==0)pts.back()=pts.front();
        else if(closed && l.vertex==pts.size()-1)pts.front()=pts.back();
        l.preview->InvalidateGpu();
    }
    RequestRender();return true;
}

void InkApp::CaptureQuestion(D2D1_RECT_F b){
    float z=m_doc.camZ,s=m_renderer.DpiScale();
    auto tl=ScreenToWorld(0,m_focusMode?0:m_renderer.ToolbarBottom());
    auto br=ScreenToWorld(float(m_renderer.Width()),float(m_renderer.Height()));
    b.left=std::max(b.left,tl.x);b.top=std::max(b.top,tl.y);
    b.right=std::min(b.right,br.x);b.bottom=std::min(b.bottom,br.y);
    if((b.right-b.left)*z<28*s || (b.bottom-b.top)*z<18*s){
        ShowToast(L"选区太小，未发送");return;
    }
    for(auto c:lesson.covers)if(c.left<b.right && c.right>b.left && c.top<b.bottom && c.bottom>b.top){
        ShowToast(L"选区包含幕布，未发送");return;
    }
    if(m_pdfTask.valid()){ShowToast(L"讲义正在加载，未发送");return;}
    try {
        std::vector<unsigned char> png;std::wstring error;
        if(CaptureQuestionPng(m_renderer,m_doc,b,png,error)){
            if(!m_ai.Submit(m_hwnd,std::move(png)))ShowToast(L"题图编码或面板初始化失败，未发送");
        }
        else ShowToast(error.empty()?L"生成题图失败，未发送":error);
    }catch(...){ShowToast(L"无法生成题图，请稍后重试");}
}

bool InkApp::EndLesson(bool cancelled) {
    auto& l=lesson;
    if(l.radial){
        KillTimer(m_hwnd,kTimerSideMenu);
        if(m_penRadial)m_blockBarrel=m_barrelHeld;
        m_hoverVisible=m_hoverEraser=false;m_hoveredBtn=-1;
        m_penRadial=l.radial=l.hoverBarrel=false;
        if(cancelled)return true;
        auto undo=[&]{if(m_doc.undoStack.empty())ShowToast(L"没有可撤销的操作");else Undo();};
        if(l.sideMode==Lesson::SideMode::Swipe){
            switch(l.swipe){
            case Lesson::Swipe::Left:
                undo();
                break;
            case Lesson::Swipe::Right:
                if(m_doc.redoStack.empty())ShowToast(L"没有可重做的操作");else Redo();
                break;
            case Lesson::Swipe::Up:DoCommand(ExitSpecial);break;
            case Lesson::Swipe::Down:SelectTool(ToolKind::Eraser);break;
            case Lesson::Swipe::None:break;
            }
            return true;
        }
        if(l.sideMode==Lesson::SideMode::Menu)switch(l.sector) {
            case 0:SelectPreset(0);break;case 1:SelectPreset(2);break;case 2:SelectPreset(3);break;
            case 3:DoCommand(Laser);break;case 4:SelectTool(ToolKind::Lasso);break;
            case 5:SelectTool(ToolKind::Eraser);break;case 6:undo();break;case 7:SelectPreset(1);break;
            case 8:DoCommand(SolveQuestion);break;
            case 9:DoCommand(ExitSpecial);break;
        }
        return true;
    }
    if(l.thumbPick>=0) {
        int hit=m_renderer.ThumbnailAt(l,l.cursor);
        if(!cancelled && hit==l.thumbPick && hit<int(l.thumbs.size())) {
            if(l.student)l.frozen=true;
            JumpPdfPage(l.thumbStart+hit-CurrentPage());Thumbs(-1);
        }
        l.thumbPick=-1;return true;
    }
    if(!l.dragging)return false;
    l.dragging=false;
    if(l.mode==Mode::Solve){
        if(l.pickingArea){
            if(cancelled)StopWriter(L"已取消框选，未发送");
            else PickWriterArea(Box(l.down,l.last));
            return true;
        }
        l.mode=Mode::Write;
        if(!cancelled)CaptureQuestion(Box(l.down,l.last));
        return true;
    }
    if(l.moveRuler) {if(cancelled)l.axis=l.rulerStart;l.moveRuler=false;return true;}
    if(l.mode==Mode::Laser && !l.beams.empty()) {
        if(cancelled)l.beams.pop_back();
        else {l.beams.back().ended=NowMs();SetTimer(m_hwnd,12,16,nullptr);}
    }
    if(!cancelled) {
        auto b=Box(l.down,l.last);
        if(l.mode==Mode::Cover) {
            auto it=std::find_if(l.covers.rbegin(),l.covers.rend(),[&](auto rect){return Contains(rect,l.down);});
            if(l.CoverDrag(m_doc.camZ,m_renderer.DpiScale()))l.covers.push_back(b);
            else if(it!=l.covers.rend() && l.CoverTap(m_doc.camZ,m_renderer.DpiScale()))l.covers.erase(std::next(it).base());
        } else if(l.mode==Mode::Stamp) {
            AddGroup(Stamp(l.stamp,l.last,std::max(.002f,m_doc.camZ/m_renderer.DpiScale()),m_currentColor),true);
        } else if(l.mode==Mode::Cut)SliceInk();
        else if(l.mode==Mode::Gap) {
            SpaceAt(l.down.y,std::max(l.last.y-l.down.y,60.f/m_doc.camZ),false);l.mode=Mode::Write;
        } else if(l.mode==Mode::Crop && m_selected.size()==1) {
            size_t i=*m_selected.begin();auto a=m_doc.strokes[i];
            if(CropImage(a,b))Edit({i},{std::move(a)},{i},{},true);
        } else if(l.mode==Mode::Vertex && l.preview) {
            if(Len(l.last-l.down)*m_doc.camZ>.5f)Edit({l.edit},{*l.preview},{l.edit});
        }
        else if(l.preview && Len(l.down-l.last)*m_doc.camZ>1) AddLineGroup(*l.preview);
    }
    l.sweep.clear();l.preview.reset();l.guideSnap=false;return true;
}

} // namespace ink
