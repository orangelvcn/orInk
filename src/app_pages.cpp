#include "ink_app.h"

namespace ink {

void InkApp::ZoomAt(float factor, float sx, float sy) {
    float newZ = std::clamp(m_doc.camZ * factor, std::min(.001f, m_doc.camZ), 10.0f);
    if (newZ == m_doc.camZ) return;
    m_doc.camX = sx - (sx - m_doc.camX) * (newZ / m_doc.camZ);
    m_doc.camY = sy - (sy - m_doc.camY) * (newZ / m_doc.camZ);
    m_doc.camZ = newZ;
    ScheduleAutoSave();
    m_renderer.MarkDryDirty();
    RequestRender();
}

void InkApp::FitToContent() {
    float W = float(m_renderer.Width()), H = float(m_renderer.Height());
    D2D1_RECT_F b;
    if (!ComputeDocumentBounds(m_doc, b, lesson.showPrivate)) {
        m_doc.camZ = m_renderer.DpiScale();
        m_doc.camX = W * 0.5f;
        m_doc.camY = 80.0f * m_renderer.DpiScale();
    } else {
        float bw = std::max(240.0f, b.right - b.left);
        float bh = std::max(180.0f, b.bottom - b.top);
        float dpi = m_renderer.DpiScale();
        float padX = std::min(80.0f*dpi, W*.25f);
        float padTop = std::min(m_renderer.ToolbarBottom()+30*dpi,H*.6f);
        float padBot = std::min(60*dpi,H*.25f);
        float z = std::min({(W-2*padX)/bw, (H-padTop-padBot)/bh, 2.5f*dpi});
        m_doc.camZ = z;
        m_doc.camX = (W - (b.left+b.right)*z)*.5f;
        m_doc.camY = (H + padTop - padBot - (b.top+b.bottom)*z)*.5f;
    }
    ScheduleAutoSave();
    m_renderer.MarkDryDirty();
    RequestRender();
}

int InkApp::CurrentPage() const {
    // A change in toolbar height can move the reading anchor into the previous
    // page. Ignore drag jitter after a jump, bounded by the displayed page size.
    const auto& pages = m_doc.pdfPages;
    if (m_alignedPage < pages.size() && m_alignedZoom == m_doc.camZ) {
        const float jitter=std::min(float(GetSystemMetrics(SM_CYDRAG)),
                                    pages[m_alignedPage].h*m_doc.camZ*.25f);
        if (std::abs(m_alignedY-m_doc.camY)<=jitter) return int(m_alignedPage);
    }
    const double anchor = m_renderer.ToolbarBottom()+14*m_renderer.DpiScale();
    const double top = (anchor-double(m_doc.camY))/m_doc.camZ;
    const double tolerance = .01 + std::abs(top)*std::numeric_limits<float>::epsilon();
    auto it = std::upper_bound(pages.begin(), pages.end(), top+tolerance,
        [](double y, const PdfPageItem& p) { return y < p.y; });
    int current=std::max(0,int(it-pages.begin())-1);
    if (current+1<int(pages.size()) && top>double(pages[current].y)+pages[current].h) {
        auto visible = [&](const PdfPageItem& p) {
            double y=double(m_doc.camY)+double(p.y)*m_doc.camZ;
            return std::max(0.,std::min(double(m_renderer.Height()),y+double(p.h)*m_doc.camZ)
                -std::max(double(m_renderer.ToolbarBottom()),y));
        };
        if (visible(pages[current+1])>visible(pages[current])) ++current;
    }
    return current;
}

void InkApp::AlignPage(size_t index) {
    m_alignedPage = index;
    m_alignedZoom = m_doc.camZ;
    m_alignedY = m_doc.camY;
}

void InkApp::JumpPdfPage(int delta) {
    auto oldX = m_doc.camX, oldY = m_doc.camY;
    if (m_doc.pdfPages.empty()) {
        ScheduleAutoSave();
        m_doc.camY -= float(delta) * float(m_renderer.Height()) * 0.78f;
        m_renderer.MarkDryDirty();
        RequestRender();
        return;
    }
    int cur = CurrentPage();
    int next = std::clamp(cur + delta, 0, int(m_doc.pdfPages.size()) - 1);
    const auto& pg = m_doc.pdfPages[next];
    m_doc.camX = float(m_renderer.Width()) * 0.5f - (pg.x + pg.w * 0.5f) * m_doc.camZ;
    m_doc.camY = m_renderer.ToolbarBottom() + 14.0f * m_renderer.DpiScale() - pg.y * m_doc.camZ;
    m_renderer.MarkDryDirty();
    AlignPage(size_t(next));
    if (oldX != m_doc.camX || oldY != m_doc.camY) ScheduleAutoSave();
    ShowToast(L"第 " + std::to_wstring(next + 1) + L" / " + std::to_wstring(m_doc.pdfPages.size()) + L" 页");
    RequestRender();
}

void InkApp::CancelImport() {
    if (!m_pdfTask.valid()) return;
    *m_pdfStop = true;
    KillTimer(m_hwnd,kTimerPdf);
    // The task owns its inputs and promise. Releasing this future cannot join its worker.
    m_pdfTask = {};
}

bool InkApp::HasPageEdits() const {
    return !m_doc.layout.empty() || m_doc.undoStack.HasLayout() || m_doc.redoStack.HasLayout();
}

void InkApp::DoImportPdf(const std::wstring& path,bool automatic) {
    if (path.empty()) return;
    if (m_pdfTask.valid()) { ShowToast(L"正在读取 PDF，按 Esc 可取消"); return; }
    if(!m_doc.pdfPages.empty() && path==m_doc.pdfPath && PinPdfSource(m_doc)) {
        ShowToast(L"当前讲义已打开");return;
    }
    m_confirmedPageReset=false;
    if ((!m_doc.strokes.empty() || HasPageEdits()) && !m_doc.pdfPages.empty() && m_doc.pdfPath != path) {
        int answer = MessageBoxW(m_hwnd,
            !HasPageEdits()?L"保留当前笔迹和撤销历史并更换底图吗？选择“否”可新建独立板书。":
            L"更换讲义会保留笔迹，并清除插空、空白页和撤销历史。继续吗？选择“否”可新建独立板书。",
            L"导入讲义", MB_YESNOCANCEL|MB_DEFBUTTON3);
        if (answer == IDCANCEL) return;
        m_confirmedPageReset=answer==IDYES && HasPageEdits();
        if (answer == IDNO) {
            SwitchDocument(FileAction::New);
            if (!m_doc.pdfPages.empty() || !m_doc.strokes.empty()) return;
        }
    }
    ShowToast(L"正在读取 PDF，按 Esc 可取消");
    m_autoLink=automatic;
    m_pdfStop = std::make_shared<std::atomic_bool>(false);
    try {
        std::packaged_task<PdfLoad()> task([path,stop=m_pdfStop] {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            struct Scope { ~Scope() { winrt::uninit_apartment(); } } scope;
            return ReadPdf(path,stop);
        });
        auto result = task.get_future();
        std::thread(std::move(task)).detach();
        m_pdfTask = std::move(result);
    } catch (...) {
        ShowToast(L"无法启动 PDF 读取任务，已保留原画布");
        return;
    }
    SetTimer(m_hwnd,kTimerPdf,16,nullptr);
    UpdateTitle();
}

void InkApp::CompleteImport() {
    if (!m_pdfTask.valid() || m_pdfTask.wait_for(std::chrono::seconds(0)) != std::future_status::ready ||
        HasGesture()) return;
    KillTimer(m_hwnd,kTimerPdf);
    PdfLoad result;
    try { result = m_pdfTask.get(); }
    catch (...) { result.error = L"读取 PDF 失败，已保留原画布"; }
    if (*m_pdfStop) return;
    bool reconnect = !m_doc.pdfPath.empty() && m_doc.pdfPages.empty();
    bool restored = reconnect && m_doc.pdfPath == result.path;
    std::wstring error;
    bool samePath=!m_doc.pdfPages.empty() && result.path==m_doc.pdfPath;
    bool layoutHistory=HasPageEdits();
    if(result.source && !samePath && !reconnect && layoutHistory && !m_confirmedPageReset) {
        if(MessageBoxW(m_hwnd,L"读取期间页面布局已变更。继续将清除插空、空白页和撤销历史。是否继续？",
            L"更换讲义",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) {
            UpdateTitle();ShowToast(L"已保留原讲义和布局");return;
        }
    }
    bool resetLayout=false;
    if(result.source && !result.pages.empty() && !m_doc.layout.empty() &&
       (reconnect || result.path==m_doc.pdfPath) && !PdfLayoutMatches(m_doc,result)) {
        if(m_autoLink || MessageBoxW(m_hwnd,
            L"新 PDF 与原讲义的页数或尺寸不同。继续会保留笔迹，清除旧的插空、空白页和撤销历史。笔迹可能与新讲义错位。是否继续？",
            L"更换讲义",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING)!=IDYES) {
            UpdateTitle();ShowToast(L"原布局和笔迹已保留，请从文件菜单重新关联");return;
        }
        resetLayout=true;restored=false;reconnect=false;
    }
    if (!AttachPdf(m_renderer, m_doc, std::move(result), error,resetLayout)) {
        UpdateTitle();
        ShowToast(reconnect ? L"已保留笔迹和底图路径，请从文件菜单重新关联" : L"导入失败：" + error);
        return;
    }
    m_ai.ChangeDocument();
    if(lesson.mode==Mode::Solve)lesson.mode=Mode::Write;
    if(samePath && !resetLayout) {
        // Refresh the source without resetting camera, selection, masks or history.
        m_renderer.MarkDryDirty();SetTimer(m_hwnd,kTimerPrefetch,300,nullptr);
        UpdateTitle();ShowToast(L"已刷新讲义");return;
    }
    if(reconnect && !restored && lesson.student)lesson.frozen=true;
    if(!reconnect) {
        ClearSelection();lesson.ResetTransient();
        if(layoutHistory || resetLayout){m_doc.undoStack.clear();m_doc.redoStack.clear();}
    }
    m_alignedPage = SIZE_MAX;
    if (!reconnect) {
        const auto& pg = m_doc.pdfPages.front();
        float W = float(m_renderer.Width());
        m_doc.camZ = std::clamp((W - 140.0f * m_renderer.DpiScale()) / pg.w, 0.3f, 2.0f * m_renderer.DpiScale());
        m_doc.camX = W * .5f - (pg.x + pg.w * .5f) * m_doc.camZ;
        m_doc.camY = m_renderer.ToolbarBottom() + 14.0f * m_renderer.DpiScale() - pg.y * m_doc.camZ;
    }
    m_renderer.MarkDryDirty();
    if (restored) SetTimer(m_hwnd,kTimerPrefetch,300,nullptr);
    else ScheduleAutoSave();
    UpdateTitle();
    ShowToast(L"已导入 " + std::to_wstring(m_doc.pdfPages.size()) + L" 页 PDF" + (m_keys.Label(PrevSheet).empty() || m_keys.Label(NextSheet).empty()?std::wstring{}:L" · "+m_keys.Label(PrevSheet)+L" / "+m_keys.Label(NextSheet)+L" 翻页"));
}

} // namespace ink
