#include "ink_app.h"

namespace ink {

LRESULT InkApp::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    if(msg==WM_TIMER && wp==kTimerWriter){WriterTick();return 0;}
    if(msg==WM_TIMER && wp==kTimerPlay){ReplayTick();return 0;}
    if(msg==ai::RunMessage){
        auto task=m_ai.TakeTask();
        if(!task.empty())StartWriter(std::move(task),UINT(wp));
        return 0;
    }
    if(msg==ai::StopMessage){if(!m_task.empty())StopWriter(L"已停止 AI 书写");return 0;}
    bool keyDown=msg==WM_KEYDOWN || msg==WM_SYSKEYDOWN;
    bool takeover=msg==WM_LBUTTONDOWN || msg==WM_MBUTTONDOWN || msg==WM_RBUTTONDOWN ||
        msg==WM_POINTERDOWN || msg==WM_MOUSEWHEEL || msg==WM_DROPFILES || msg==WM_CLOSE || msg==WM_ENDSESSION ||
        msg==ai::PickMessage || msg==ai::InsertMessage || msg==ai::AgentMessage;
    if(keyDown || takeover)m_ai.TakeTask();
    bool picking=lesson.pickingArea && (msg==WM_LBUTTONDOWN || msg==WM_POINTERDOWN);
    if(lesson.pickingArea && (msg==WM_SIZE || msg==WM_DPICHANGED || msg==WM_KILLFOCUS)){
        FinishGesture(true);
        if(lesson.pickingArea)StopWriter(L"框选已取消");
    }
    auto toggleReplayFreeze=[&]{
        lesson.frozen=!lesson.frozen;m_play.paused=lesson.frozen;
        m_play.next=NowMs()+350;lesson.repaintStudent=true;RequestRender();
    };
    if(msg==ai::ClassKeyMessage){
        int id=m_keys.Lookup(UINT(wp));
        if(!KeyMap::PanelAction(id) || m_editor.Visible() || m_tour.Visible() || m_proposal.Visible() ||
           !IsWindowEnabled(m_hwnd) || m_agentEnabled || !m_task.empty() || m_agentBusy || m_hudCaptured ||
           HasGesture() || lesson.dragging || lesson.radial || lesson.AwaitingLift() || lesson.mode==Mode::Solve)return 0;
        if(id==ShowAi){m_ai.SetVisible(false);SetForegroundWindow(m_hwnd);}
        else if(m_play.Active()){
            if(id==Freeze && lesson.student)toggleReplayFreeze();
        }else{
            if(id==ReplayAgent || id==ReplayView)SetForegroundWindow(m_hwnd);
            DoCommand(id);
        }
        return 0;
    }
    if(m_play.Active() && (keyDown || takeover)){
        if(keyDown && (wp==VK_CONTROL || wp==VK_SHIFT || wp==VK_MENU))return 0;
        UINT mods=KeyMap::EventMods(msg,lp);
        if(keyDown && lesson.student && m_keys.Lookup(UINT(wp)|mods)==Freeze){
            if(!(lp&(1<<30)))toggleReplayFreeze();
            return 0;
        }
        if(keyDown && (wp==VK_LEFT || wp==VK_RIGHT)){
            if(!mods || mods==KeyMap::shift)ReplayStep(wp==VK_RIGHT,mods==KeyMap::shift);
            return 0;
        }
        if(keyDown && (wp==VK_SPACE || wp==VK_UP || wp==VK_DOWN)){
            if(mods || lesson.frozen)return 0;
            if(!(lp&(1<<30))){
                if(wp==VK_SPACE){m_play.paused=!m_play.paused;m_play.next=NowMs();}
                else m_playSpeed=std::clamp(m_playSpeed*(wp==VK_UP?2.f:.5f),.5f,4.f);
                RequestRender();
            }
            return 0;
        }
        StopReplay();if(keyDown && wp==VK_ESCAPE)return 0;
    }
    bool menuKey=keyDown && (wp==VK_CONTROL || wp==VK_SHIFT || wp==VK_MENU ||
        m_keys.Lookup(UINT(wp)|KeyMap::EventMods(msg,lp))==FilePopup);
    bool fileButton=false;
    if(m_agentEnabled && !m_focusMode && (msg==WM_LBUTTONDOWN || msg==WM_POINTERDOWN)){
        POINT pt{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if(msg==WM_POINTERDOWN)ScreenToClient(m_hwnd,&pt);
        auto b=m_renderer.GetHudButton(m_renderer.HitTestHud(float(pt.x),float(pt.y)));
        fileButton=b && b->action==HudAction::FileMenu;
    }
    if(!picking && (m_agentEnabled || !m_task.empty()) && !m_proposal.Visible() && (keyDown || takeover) &&
       !(m_agentEnabled && (fileButton || menuKey))){
        if(lesson.pickingArea && HasGesture())FinishGesture(true);
        if(m_agentEnabled || !m_task.empty())StopWriter(L"已交还画板控制权");
        if(keyDown && wp==VK_ESCAPE && !m_editor.Visible() && !m_tour.Visible())return 0;
    }
    if(msg==WM_COPYDATA)return ReceiveAgent(reinterpret_cast<const COPYDATASTRUCT*>(lp));
    if(msg==ai::AgentMessage){
        auto json=m_ai.TakeAgent();
        if(!json.empty())m_ai.AgentNotice(PreviewAgent(json,false));
        return 0;
    }
    if((m_tour.Visible() || m_editor.Visible() || m_proposal.Visible()) && TourMessage(msg,wp,lp))return 0;
    switch (msg) {
        case ai::InsertMessage:
            InsertPlot();return 0;
        case ai::PickMessage:
            if(!HasGesture() && lesson.mode!=Mode::Solve)DoCommand(SolveQuestion);
            return 0;
        case WM_SIZE: {
            if(lesson.radial)FinishGesture(true);
            UINT w = LOWORD(lp), h = HIWORD(lp);
            if (w > 0 && h > 0) {
                m_renderer.Resize(w, h, float(GetDpiForWindow(m_hwnd)) / 96.0f);
                RequestRender();
            }
            return 0;
        }
        case WM_DPICHANGED: {
            if(lesson.radial)FinishGesture(true);
            auto* rc = reinterpret_cast<RECT*>(lp);
            SetWindowPos(m_hwnd, nullptr, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top, SWP_NOZORDER | SWP_NOACTIVATE);
            m_renderer.Resize(m_renderer.Width(),m_renderer.Height(),float(LOWORD(wp))/96);
            RequestRender();
            return 0;
        }
        case WM_PAINT: {
            ValidateRect(m_hwnd, nullptr);
            RequestRender();
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;

        case WM_DROPFILES: {
            FinishGesture();
            HDROP hDrop = reinterpret_cast<HDROP>(wp);
            UINT len = DragQueryFileW(hDrop, 0, nullptr, 0);
            std::wstring p(len+1,0);
            bool valid=len && DragQueryFileW(hDrop,0,p.data(),len+1)==len;
            DragFinish(hDrop);
            if(valid && len>=4 && !_wcsicmp(p.c_str()+len-4,L".pdf")) {
                p.resize(len);DoImportPdf(p);
            }
            return 0;
        }

        case WM_TIMER: {
            if(wp==kTimerSideGuard){
                KillTimer(m_hwnd,kTimerSideGuard);
                if(lesson.guard.until && !lesson.guard.Contact()){
                    double remaining=lesson.guard.until-NowMs();
                    if(remaining<=0 || !SetTimer(m_hwnd,kTimerSideGuard,UINT(std::ceil(remaining)),nullptr))
                        ClearSideGuard();
                }
                return 0;
            }
            if(wp==kTimerSideMenu){
                if(lesson.radial && lesson.sideMode==Lesson::SideMode::Pending){
                    auto now=NowMs();
                    if(now<lesson.menuAt){
                        SetTimer(m_hwnd,kTimerSideMenu,UINT(std::ceil(lesson.menuAt-now)),nullptr);
                        return 0;
                    }
                    lesson.SidePoint(lesson.cursor,m_renderer.DpiScale(),now);
                    RequestRender();
                }
                KillTimer(m_hwnd,kTimerSideMenu);
                return 0;
            }
            if(wp==12 || wp==13) {
                lesson.Tick(NowMs());
                if(lesson.beams.empty())KillTimer(m_hwnd,12);
                if(lesson.now>=lesson.endTime)KillTimer(m_hwnd,13);
                RequestRender();return 0;
            }
            if (wp == kTimerBatch) {
                CompleteBatch();
            } else if (wp == kTimerPdf) {
                CompleteImport();
            } else if (wp == kTimerPdfRetry) {
                if (!HasGesture() && m_renderer.PdfIncomplete()) {
                    m_renderer.MarkDryDirty();
                    RequestRender();
                }
            } else if (wp == kTimerPrefetch) {
                if (!HasGesture() && m_renderer.Ready() && !m_renderer.PdfIncomplete() && !m_renderer.PdfPending()) {
                    KillTimer(m_hwnd,kTimerPrefetch);
                    if (!PreparePdfPages(m_renderer,m_doc,true)) ShowToast(L"PDF 部分页面未能加载");
                }
            } else if (wp == kTimerShapeHold) {
                KillTimer(m_hwnd, kTimerShapeHold);
                if (m_input && m_shapeHoldEnabled) {
                    auto label = m_input->Snap(m_sampleLimit);
                    if (!label.empty()) {
                        m_input->Preview().dashed=lesson.dash;
                        BuildStrokeGpu(m_renderer.D2DFactory(), m_renderer.DC(), m_input->Preview());
                        ShowToast(L"已转为" + label + (m_input->AimingLine() ? L" · 拖动调整终点" : L" · 继续移动恢复手绘"));
                    }
                }
            } else if (wp == kTimerAutoSave || wp == kTimerCheckpoint) {
                BeginAutoSave();
            } else if (wp == kTimerSaveComplete) {
                CompleteSave(false);
            } else if (wp == kTimerToast) {
                if(NowMs()>=m_toastUntilMs)KillTimer(m_hwnd,kTimerToast);
                if(!IsIconic(m_hwnd))RequestRender();
            } else if (wp == kTimerRenderRetry) {
                RequestRender();
            }
            return 0;
        }

        case WM_POINTERDOWN:
        case WM_POINTERUPDATE:
        case WM_POINTERUP: {
            UINT32 pid = GET_POINTERID_WPARAM(wp);
            POINTER_INPUT_TYPE type{};
            auto& guard=lesson.guard;
            if (pid && (m_activePointerId==pid || guard.pen==pid)) type=PT_PEN;
            else if (!GetPointerType(pid, &type)) return DefWindowProcW(m_hwnd, msg, wp, lp);
            if (type == PT_TOUCH) return 0;
            if (type != PT_PEN) return DefWindowProcW(m_hwnd, msg, wp, lp);
            if ((m_mouseButton && !lesson.radial) || (m_activePointerId && m_activePointerId!=pid)) return 0;
            m_mouseTracked = false;

            POINTER_PEN_INFO pen{};
            bool available = GetPointerPenInfo(pid, &pen) != FALSE;
            // Generic pointer packets can still carry position, cancellation and barrel state.
            if(!available && GetPointerInfo(pid,&pen.pointerInfo) && pen.pointerInfo.pointerType==PT_PEN){
                pen.penMask=PEN_MASK_NONE;
                pen.penFlags=(pen.pointerInfo.pointerFlags&POINTER_FLAG_SECONDBUTTON)?PEN_FLAG_BARREL:PEN_FLAG_NONE;
                available=true;
            }
            bool barrel=available && BarrelPressed(pen);
            const auto flags=pen.pointerInfo.pointerFlags;
            const bool contact=msg==WM_POINTERDOWN || IS_POINTER_INCONTACT_WPARAM(wp) ||
                               (flags&POINTER_FLAG_INCONTACT);
            if((barrel || (contact && !lesson.pickingArea)) && !fileButton && !(m_hudCaptured && m_pressedAction==HudAction::FileMenu)){
                if(m_play.Active())StopReplay();
                if(!m_task.empty() || m_agentEnabled)StopWriter(L"已交还画板控制权");
            }
            if(flags&POINTER_FLAG_CANCELED) {
                if(guard.pen==pid)ClearSideGuard();
                if(m_activePointerId==pid)FinishGesture(true);
                return 0;
            }
            if(msg==WM_POINTERUP){
                if(guard.pen==pid)ClearSideGuard();
                if(m_activePointerId==pid){
                    if(available)ProcessPenSample(pen,true);
                    FinishGesture(false,available);
                }
                return 0;
            }
            // The tip and the barrel can be delivered on different input channels.
            // Keep one owner for the lift, even when a compatibility mouse event follows.
            if(lesson.radial){
                if(contact && !guard.Contact())guard.pen=pid;
                if(m_mouseButton || !available)return 0;
                ProcessPenSample(pen,false);
                if(!(pen.penFlags&PEN_FLAG_BARREL)){
                    GuardSwipeEnd();
                    FinishGesture(false,true);
                }
                return 0;
            }
            if(guard.Contact()){
                // Some drivers report return to hover instead of a separate UP.
                if(guard.pen==pid && !contact && (flags&POINTER_FLAG_INRANGE) && !pen.pressure)
                    ClearSideGuard();
                return 0;
            }
            if (available) {
                if (msg == WM_POINTERDOWN) {
                    if (m_activePointerId || (m_blockBarrel && !PenIsEraser(pen)))return 0;
                    Pt c = PointerToClientFloat(m_hwnd, pen.pointerInfo);
                    if(!barrel && GuardTipDown(c)){guard.pen=pid;return 0;}
                    m_activePointerId=pid;
                    if(barrel){StartRadial(c);guard.pen=pid;return 0;}
                    BeginInput(c.x, c.y, true, PenPressure(pen), PenIsEraser(pen), false, PenTime(pen));
                } else if (!m_activePointerId) {
                    if(barrel) {
                        m_activePointerId=pid;lesson.hoverBarrel=true;
                        StartRadial(PointerToClientFloat(m_hwnd,pen.pointerInfo));
                        if(contact)guard.pen=pid;
                        return 0;
                    }
                    if(lesson.AwaitingLift()){
                        auto c=PointerToClientFloat(m_hwnd,pen.pointerInfo);
                        if(contact){
                            if(GuardTipDown(c))guard.pen=pid;
                            return 0;
                        }
                        if(InSwipeGuard(c))return 0;
                    }
                    if (m_hoverEraser != PenIsEraser(pen)) RequestRender();
                    m_hoverEraser = PenIsEraser(pen);
                    ProcessPenSample(pen, false);
                } else {
                    // Per-pointer history is newest first. Reuse storage across packets.
                    UINT32 count = pen.pointerInfo.historyCount;
                    if (count > 1) {
                        m_penHistory.resize(count);
                        if (GetPointerPenInfoHistory(pid, &count, m_penHistory.data()) && count) {
                            while (count) ProcessPenSample(m_penHistory[--count], false);
                            return 0;
                        }
                    }
                    ProcessPenSample(pen, false);
                }
            }
            return 0;
        }
        case WM_POINTERCAPTURECHANGED:
            if(lesson.guard.pen && lesson.guard.pen==GET_POINTERID_WPARAM(wp))ClearSideGuard();
            if (m_activePointerId && m_activePointerId == GET_POINTERID_WPARAM(wp)) FinishGesture();
            return 0;
        case WM_POINTERLEAVE:
        case WM_MOUSELEAVE:
            if(msg==WM_POINTERLEAVE && !IS_POINTER_INCONTACT_WPARAM(wp)){
                if(lesson.guard.pen && lesson.guard.pen==GET_POINTERID_WPARAM(wp))ClearSideGuard();
                if(lesson.hoverBarrel && m_activePointerId==GET_POINTERID_WPARAM(wp))FinishGesture(true);
            }
            if (msg == WM_MOUSELEAVE) m_mouseTracked = false;
            if (!HasGesture()) {
                m_hoverVisible = m_hoverEraser = false;
                m_hoveredBtn = -1;
                RequestRender();
            }
            return 0;

        case WM_RBUTTONDOWN:
            if(!HasGesture() && !lesson.guard.Contact()) {
                m_mouseButton=msg;SetCapture(m_hwnd);
                StartRadial({float(GET_X_LPARAM(lp)),float(GET_Y_LPARAM(lp))});
                lesson.guard.mouse=(wp&MK_LBUTTON)!=0;
            }
            return 0;
        case WM_RBUTTONUP:
            if(m_mouseButton==WM_RBUTTONDOWN) {
                if((wp&MK_LBUTTON) && !lesson.guard.pen)lesson.guard.mouse=true;
                MoveLesson({float(GET_X_LPARAM(lp)),float(GET_Y_LPARAM(lp))});
                GuardSwipeEnd();
                FinishGesture(false,true);
            }
            return 0;
        case WM_LBUTTONDOWN:
        case WM_MBUTTONDOWN: {
            if(lesson.radial && msg==WM_LBUTTONDOWN && !lesson.guard.Contact()){
                lesson.guard.mouse=true;
                if(GetCapture()!=m_hwnd)SetCapture(m_hwnd);
            }
            if(HasGesture() || lesson.guard.Contact())return 0;
            if(msg==WM_LBUTTONDOWN && GuardTipDown({float(GET_X_LPARAM(lp)),float(GET_Y_LPARAM(lp))})){
                lesson.guard.mouse=true;
                SetCapture(m_hwnd);
                return 0;
            }
            if(lesson.AwaitingLift())ClearSideGuard();
            m_mouseButton = msg;
            SetCapture(m_hwnd);
            BeginInput(float(GET_X_LPARAM(lp)), float(GET_Y_LPARAM(lp)), false, 0, false,
                msg == WM_MBUTTONDOWN, NowMs());
            return 0;
        }
        case WM_MOUSEMOVE: {
            if(lesson.guard.mouse && !(wp&MK_LBUTTON))ClearSideGuard();
            if(m_activePointerId)return 0;
            if(lesson.AwaitingLift() && (lesson.guard.Contact() ||
               InSwipeGuard({float(GET_X_LPARAM(lp)),float(GET_Y_LPARAM(lp))})))return 0;
            if(lesson.radial && !lesson.guard.pen && (wp&MK_LBUTTON))lesson.guard.mouse=true;
            if (!m_mouseTracked || !m_hoverVisible) {
                TRACKMOUSEEVENT track{ sizeof(track), TME_LEAVE, m_hwnd, 0 };
                m_mouseTracked = TrackMouseEvent(&track) != FALSE;
                m_hoverVisible = true;
            }
            if (m_hoverEraser) RequestRender();
            m_hoverEraser = false;
            ContinueInput(float(GET_X_LPARAM(lp)), float(GET_Y_LPARAM(lp)), 0, NowMs());
            return 0;
        }
        case WM_LBUTTONUP:
        case WM_MBUTTONUP: {
            if(msg==WM_LBUTTONUP && lesson.guard.mouse){ClearSideGuard();return 0;}
            if (m_mouseButton == UINT(msg == WM_LBUTTONUP ? WM_LBUTTONDOWN : WM_MBUTTONDOWN)) {
                ContinueInput(float(GET_X_LPARAM(lp)), float(GET_Y_LPARAM(lp)), 0, NowMs(), true);
                FinishGesture(false,true);
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            if(lesson.guard.mouse)ClearSideGuard();
            if (m_mouseButton) FinishGesture();
            return 0;
        case WM_CANCELMODE:
            FinishGesture();
            m_blockBarrel=m_barrelHeld=false;
            ClearSideGuard();
            return DefWindowProcW(m_hwnd, msg, wp, lp);
        case WM_MOUSEWHEEL: {
            if (HasGesture()) return 0;
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(m_hwnd, &pt);
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            if (!delta) return 0;
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if(!ctrl && m_renderer.ThumbnailAt(lesson,{float(pt.x),float(pt.y)})>=0) {
                if(Thumbs(std::max(0,lesson.thumbStart+(delta>0?-1:1))))RequestRender();
            } else if(!ctrl && !shift && lesson.mode==Mode::Spot) {
                lesson.spotRadius=std::clamp(lesson.spotRadius+delta/6.f,45.f,500.f);RequestRender();
            } else if(!ctrl && !shift && lesson.ruler) {
                lesson.Turn(5.f*delta/WHEEL_DELTA);RequestRender();
            } else if(ctrl && !m_selected.empty()) {
                ChangeSelection(std::pow(1.12f,float(delta)/WHEEL_DELTA),0);
            } else if (ctrl) {
                ZoomAt(std::pow(1.14f, float(delta)/WHEEL_DELTA), float(pt.x), float(pt.y));
            } else if (shift) {
                m_doc.camX += float(delta) * 0.65f;
                ScheduleAutoSave();
                m_renderer.MarkDryDirty();
                RequestRender();
            } else {
                m_doc.camY += float(delta) * 0.65f;
                ScheduleAutoSave();
                m_renderer.MarkDryDirty();
                RequestRender();
            }
            return 0;
        }

        case WM_SYSCHAR:
            if(m_altCommand)return 0;
            return DefWindowProcW(m_hwnd,msg,wp,lp);
        case WM_SYSKEYUP:
            if(wp==VK_F10 || m_altCommand){if(wp==VK_MENU)m_altCommand=false;return 0;}
            return DefWindowProcW(m_hwnd,msg,wp,lp);
        case WM_SYSKEYDOWN:
        case WM_KEYDOWN: {
            UINT mods=KeyMap::EventMods(msg,lp);
            if(msg==WM_SYSKEYDOWN && wp!=VK_MENU)m_altCommand=(mods&KeyMap::alt) && m_keys.Lookup(UINT(wp)|mods);
            bool repeat=(lp&(1<<30))!=0;
            if(!(mods&2048) && LessonKey(wp,mods&KeyMap::ctrl,mods&KeyMap::shift,repeat,mods&KeyMap::alt))return 0;
            if(msg==WM_SYSKEYDOWN || mods)return DefWindowProcW(m_hwnd,msg,wp,lp);
            if(HasGesture()){
                if(wp==VK_ESCAPE)FinishGesture(true);
                return 0;
            }
            if(wp==VK_SPACE){if(!repeat){m_spaceDown=true;RequestRender();}return 0;}
            if (wp == VK_ESCAPE) {
                if (repeat) return 0;
                if(lesson.mode==Mode::Solve){lesson.mode=Mode::Write;RequestRender();return 0;}
                if(m_ai.Cancel()){ShowToast(L"已停止解题");return 0;}
                if (m_pdfTask.valid()) {
                    CancelImport();
                    UpdateTitle();
                    ShowToast(L"已取消导入");
                    return 0;
                }
                if (m_exportTask.valid()) {
                    *m_exportStop=true;
                    ShowToast(L"正在取消导出");
                    return 0;
                }
                if(lesson.thumbStart>=0){Thumbs(-1);RequestRender();}
                else if(lesson.mode!=Mode::Write){lesson.mode=Mode::Write;RequestRender();}
                else if(lesson.ruler){lesson.ruler=false;RequestRender();}
                else if (!m_selected.empty()) ClearSelection();
                else if (m_focusMode) { m_focusMode = false; RequestRender(); }
                return 0;
            }
            return 0;
        }
        case WM_KEYUP: {
            if (wp == VK_SPACE && m_spaceDown) {m_spaceDown=false;RequestRender();}
            return 0;
        }
        case WM_KILLFOCUS: {
            m_altCommand=false;
            FinishGesture();
            m_blockBarrel=m_barrelHeld=false;
            ClearSideGuard();
            m_hoverVisible = m_hoverEraser = false;
            m_hoveredBtn = -1;
            RequestRender();
            m_mouseTracked = false;
            m_spaceDown = false;
            return 0;
        }
        case WM_ENDSESSION:
            if(wp)StopExports();
            return 0;
        case WM_QUERYENDSESSION:
            FinishGesture();
            return FlushDocument() ? TRUE : FALSE;
        case WM_CLOSE: {
            FinishGesture();
            if (!FlushDocument()) {
                if (MessageBoxW(m_hwnd, L"自动保存失败。仍要退出并放弃未保存的笔迹吗？",
                        L"InkStudio", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return 0;
            }
            CancelImport();
            StopExports();
            if(lesson.student)DestroyWindow(lesson.student);
            DestroyWindow(m_hwnd);
            return 0;
        }
        case WM_DESTROY: {
            m_ai.Reset();
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(m_hwnd, msg, wp, lp);
}

} // namespace ink
