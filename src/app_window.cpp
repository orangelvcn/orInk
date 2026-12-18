#include "ink_app.h"
#include <commdlg.h>
#include <imm.h>
#pragma comment(lib,"imm32.lib")

namespace ink {

bool InkApp::Init(HINSTANCE hInst, int show) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = 0; // Repeated taps must produce two complete down/up pairs.
    wc.lpfnWndProc = StaticWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"InkStudioMainWnd";
    if (!RegisterClassExW(&wc)) return false;

    m_hwnd = CreateWindowExW(
        WS_EX_NOREDIRECTIONBITMAP | WS_EX_ACCEPTFILES,
        wc.lpszClassName,
        L"InkStudio · 原生极速手写板",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 1440, 900,
        nullptr, nullptr, hInst, this
    );
    if (!m_hwnd) return false;
    // The canvas has no editable text. Keep the WebView and dialog IME contexts intact.
    ImmAssociateContext(m_hwnd,nullptr);

    UINT dpi = GetDpiForWindow(m_hwnd);
    float dpiScale = float(dpi) / 96.0f;
    RECT rc{};
    GetClientRect(m_hwnd, &rc);
    if (!m_renderer.Init(m_hwnd, UINT(std::max<LONG>(1, rc.right - rc.left)), UINT(std::max<LONG>(1, rc.bottom - rc.top)), dpiScale)) {
        MessageBoxW(m_hwnd, L"Direct2D / DirectComposition 初始化失败。", L"InkStudio", MB_ICONERROR);
        return false;
    }

    // Default camera puts origin slightly below top toolbar
    m_doc.camX = float(rc.right - rc.left) * 0.5f;
    m_doc.camY = 80.0f * dpiScale;
    m_doc.camZ = dpiScale;

    LoadShortcuts();
    if (!RestoreAtStartup()) return false;
    m_renderer.MarkDryDirty();

#ifdef AI_TEST
    SetWindowPos(m_hwnd,nullptr,-12000,-12000,0,0,SWP_NOACTIVATE|SWP_NOSIZE|SWP_NOZORDER);
#endif
    ShowWindow(m_hwnd, show);
    if(IsWindowVisible(m_hwnd))OpenTutorial(true);
    UpdateWindow(m_hwnd);
    RequestRender();
    return true;
}

bool InkApp::ShouldRender(bool minimized) const {
    return m_needRender && (!minimized || (lesson.student && !IsIconic(lesson.student) &&
            (!lesson.frozen || lesson.repaintStudent)));
}

int InkApp::Run() {
    MSG msg{};
    for (;;) {
        // Service input while DXGI is busy, but don't starve rendering under heavy pen traffic.
        for (int i = 0; i < 128 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); ++i) {
            if (msg.message == WM_QUIT) {StopExports();return int(msg.wParam);}
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        bool minimized=IsIconic(m_hwnd)!=FALSE;
        if (ShouldRender(minimized)) {
            if (HANDLE ready = minimized ? nullptr : m_renderer.FrameReady()) {
                DWORD event = MsgWaitForMultipleObjectsEx(1, &ready, 100, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                if (event == WAIT_OBJECT_0 + 1) continue;
            }
            m_needRender = false;
            RenderNow();
        } else {
            MsgWaitForMultipleObjectsEx(0, nullptr, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        }
    }
}

LRESULT CALLBACK InkApp::StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    InkApp* app = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        app = reinterpret_cast<InkApp*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        app->m_hwnd = hwnd;
    } else {
        app = reinterpret_cast<InkApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return app ? app->HandleMessage(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

Pt InkApp::ScreenToWorld(float sx, float sy) const {
    return { (sx - m_doc.camX) / m_doc.camZ, (sy - m_doc.camY) / m_doc.camZ };
}

void InkApp::RequestRender() { m_needRender = true; }

void InkApp::ShowToast(const std::wstring& text) {
    if(m_tour.Visible())m_tour.pendingToast=true;
    m_toastText = text;
    m_toastUntilMs = NowMs() + 1800.0;
    SetTimer(m_hwnd, kTimerToast, 33, nullptr);
    RequestRender();
}

void InkApp::RenderNow() {
    RefreshLesson();
    RenderState st{};st.lesson=&lesson;st.interacting=HasGesture();
    st.keys=&m_keys;
    if(m_editor.Visible())st.editor=&m_editor;
    if(m_proposal.Visible())st.proposal=&m_proposal;
    if(m_tour.Visible())st.tutorial=&m_tour;
    st.tool = m_tool;
    st.activePreset = m_activePreset;
    st.currentWidth = UseEraserWidth() ? m_eraserWidth : m_currentWidth;
    st.eraserWidth = m_eraserWidth;
    if(!m_eraseMask.empty())st.eraseMask=&m_eraseMask;
    if(m_play.Active()){st.eraseMask=&m_play.hidden;st.selected=nullptr;}
    st.currentColor = m_currentColor;
    st.focusMode = m_focusMode;
    st.pressureEnabled = m_pressureEnabled;
    st.shapeHoldEnabled = m_shapeHoldEnabled;
    st.activeStroke = m_input ? &m_input->Preview() : nullptr;
    st.isErasing = m_isErasing || m_hoverEraser || lesson.mode==Mode::Cut;
    st.isPanning = m_isPanning;
    st.spaceHeld = m_spaceDown;
    st.invertedPen = m_hoverEraser;
    st.hoverVisible = !lesson.AwaitingLift() && m_hoverVisible && !m_rejected && lesson.thumbPick<0 &&
        m_renderer.ThumbnailAt(lesson,{m_hoverX,m_hoverY})<0;
    st.hoverX = m_hoverX;
    st.hoverY = m_hoverY;
    st.lassoPoly = m_lassoActive ? &m_lassoPoly : nullptr;
    st.selected = m_play.Active() || m_selected.empty() ? nullptr : &m_selected;
    st.draggingSelection = m_draggingSel;
    st.dragDx = m_dragDx;
    st.dragDy = m_dragDy;
    st.selectionBounds = m_selectionBounds;
    st.hoveredBtn = m_hoveredBtn;
    if (m_hudCaptured) {
        if (m_pressedLayout!=m_renderer.LayoutVersion()) st.hoveredBtn=-1;
        else st.pressedBtn=m_pressedBtn;
    }

    double rem = m_toastUntilMs - NowMs();
    if (rem > 0.0 && !m_tour.Visible()) {
        st.toastText = m_toastText;
        st.toastAlpha = float(std::min(1.0, rem / 350.0));
    } else {
        KillTimer(m_hwnd, kTimerToast);
    }

    bool retrying = m_renderer.PdfIncomplete();
    m_renderer.RenderFrame(m_doc, st);
    if(lesson.thumbStart>=0 && m_renderer.Ready() && !HasGesture() && Thumbs(lesson.thumbStart))RequestRender();
    if (!retrying && m_renderer.PdfIncomplete()) {
        SetTimer(m_hwnd, kTimerPdfRetry, 2000, nullptr);
        ShowToast(L"PDF 部分页面暂时无法显示，正在重试");
    } else if (retrying && !m_renderer.PdfIncomplete()) {
        KillTimer(m_hwnd, kTimerPdfRetry);
    }
    if (m_renderer.PdfPending() && !HasGesture() && m_renderer.Ready()) RequestRender();
    if (!m_renderer.Ready()) {
        if (m_renderer.DeviceLost() && !HasGesture()) {
            auto dpi=GetDpiForWindow(m_hwnd);
            if (dpi) m_renderer.Resize(m_renderer.Width(),m_renderer.Height(),float(dpi)/96);
            lesson.thumbs.clear();lesson.thumbStart=-1;
            if(lesson.preview)lesson.preview->InvalidateGpu();
            if (m_renderer.RestoreDevice(m_doc)) RequestRender();
        }
        SetTimer(m_hwnd, kTimerRenderRetry, 250, nullptr);
    } else KillTimer(m_hwnd, kTimerRenderRetry);
}

} // namespace ink
