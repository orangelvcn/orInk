#include "ink_app.h"

namespace ink {

void InkApp::SelectPreset(int idx) {
    lesson.mode=Mode::Write;
    idx = std::clamp(idx, 0, 3);
    // If strokes are selected via lasso, recolor them!
    if (!kPresets[idx].highlighter && std::any_of(m_selected.begin(),m_selected.end(),
        [&](size_t i){return i<m_doc.strokes.size() && !m_doc.strokes[i].image;})) {
        RecolorSelection(kPresets[idx].argb);
        return;
    }
    m_activePreset = idx;
    m_currentColor = kPresets[idx].argb;
    m_currentWidth = m_presetWidths[idx];
    if (!kPresets[idx].highlighter) m_lastPen = idx;
    m_tool = kPresets[idx].highlighter ? ToolKind::Highlighter : ToolKind::Pen;
    ClearSelection();
    RequestRender();
}

void InkApp::SelectTool(ToolKind t) {
    lesson.mode=Mode::Write;
    if (t != ToolKind::Lasso) ClearSelection();
    m_tool = t;
    if (t == ToolKind::Pen) {
        if (kPresets[m_activePreset].highlighter) SelectPreset(m_lastPen);
    } else if (t == ToolKind::Highlighter) {
        SelectPreset(3);
        return;
    }
    RequestRender();
}

bool InkApp::UseEraserWidth() const {
    return lesson.mode==Mode::Cut || (lesson.mode==Mode::Write && m_tool==ToolKind::Eraser);
}

void InkApp::AdjustWidth(float delta) {
    if (UseEraserWidth()) {
        m_eraserWidth = std::clamp(m_eraserWidth + delta * 2, 4.0f, 100.0f);
        ShowToast(L"橡皮 " + std::to_wstring(int(m_eraserWidth)) + L" px");
        return;
    }
    m_currentWidth = std::clamp(m_currentWidth + delta, 1.0f, 60.0f);
    m_presetWidths[m_activePreset] = m_currentWidth;
    ShowToast(L"笔宽 " + std::to_wstring(int(std::round(m_currentWidth))) + L" px");
    RequestRender();
}

void InkApp::ClearSelection() {
    if(lesson.mode==Mode::Crop)lesson.mode=Mode::Write;
    if (!m_selected.empty()) {
        m_selected.clear();
        m_draggingSel = false;
        m_dragDx = m_dragDy = 0.0f;
        m_renderer.MarkDryDirty();
        RequestRender();
    }
}

void InkApp::UpdateSelectionBounds() {
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (size_t idx : m_selected) {
        if (idx < m_doc.strokes.size()) {
            const auto& b = m_doc.strokes[idx].bounds;
            x0 = std::min(x0, b.left); y0 = std::min(y0, b.top);
            x1 = std::max(x1, b.right); y1 = std::max(y1, b.bottom);
        }
    }
    m_selectionBounds = (x0 <= x1) ? D2D1::RectF(x0, y0, x1, y1) : D2D1::RectF(0, 0, 0, 0);
}

void InkApp::RecolorSelection(uint32_t newColor) {
    if (m_selected.empty()) return;
    UndoEntry e;
    e.type = UndoEntry::Type::RecolorStrokes;
    e.newColor = newColor;
    for (size_t idx : m_selected) {
        if (idx < m_doc.strokes.size() && !m_doc.strokes[idx].image && m_doc.strokes[idx].argb!=newColor) {
            e.indices.push_back(idx);
            e.oldColors.push_back(m_doc.strokes[idx].argb);
            m_doc.strokes[idx].argb = newColor;
            if (idx/StrokeIndex::stride<m_doc.index.blocks.size()) m_doc.index.blocks[idx/StrokeIndex::stride].bytes.reset();
        }
    }
    if (e.indices.empty()) return;
    m_doc.undoStack.push_back(std::move(e));
    m_doc.redoStack.clear();
    m_renderer.MarkDryDirty();
    ScheduleAutoSave();
    ShowToast(L"已更改选中笔迹颜色");
    RequestRender();
}

void InkApp::DeleteSelection() {
    if (m_selected.empty()) return;
    UndoEntry e;
    e.type = UndoEntry::Type::DeleteStrokes;
    for (size_t idx : m_selected)
        if (idx < m_doc.strokes.size()) e.indices.push_back(idx);
    std::sort(e.indices.begin(), e.indices.end());
    if (e.indices.empty()) { ClearSelection(); return; }
    RemoveIndexedStrokes(m_doc.strokes, e);
    m_doc.index.InvalidateFrom(e.indices.front());
    m_doc.undoStack.push_back(std::move(e));
    m_doc.redoStack.clear();
    ClearSelection();
    ScheduleAutoSave();
    ShowToast(L"已删除选中笔迹");
    RequestRender();
}

void InkApp::Undo() {
    if (m_doc.undoStack.empty()) return;
    ClearSelection();
    UndoEntry e = std::move(m_doc.undoStack.back());
    m_doc.undoStack.pop_back();

    switch (e.type) {
        case UndoEntry::Type::Replace:
            SwapEdit(m_doc,e);
            if(e.swapPages)LayoutChanged();
            break;
        case UndoEntry::Type::AddStroke:
            if (!m_doc.strokes.empty()) {
                e.savedStrokes.clear();
                m_doc.strokes.back().InvalidateGpu();
                e.savedStrokes.push_back(std::move(m_doc.strokes.back()));
                m_doc.strokes.pop_back();
            }
            break;
        case UndoEntry::Type::DeleteStrokes:
            RestoreIndexedStrokes(m_doc.strokes, e);
            break;
        case UndoEntry::Type::MoveStrokes:
            for (size_t idx : e.indices) {
                if (idx < m_doc.strokes.size()) {
                    for (auto& pt : m_doc.strokes[idx].samples) { pt.x -= e.dx; pt.y -= e.dy; }
                    m_doc.strokes[idx].InvalidateGpu();
                    m_doc.strokes[idx].UpdateBounds();
                }
            }
            break;
        case UndoEntry::Type::RecolorStrokes:
            for (size_t i = 0; i < e.indices.size(); ++i) {
                if (e.indices[i] < m_doc.strokes.size())
                    m_doc.strokes[e.indices[i]].argb = e.oldColors[i];
            }
            break;
        case UndoEntry::Type::ClearAll:
            m_doc.strokes = std::move(e.savedStrokes);
            break;
    }
    if (e.type==UndoEntry::Type::AddStroke) m_doc.index.InvalidateFrom(m_doc.strokes.size());
    else m_doc.index.Invalidate();
    m_doc.redoStack.push_back(std::move(e));
    m_renderer.MarkDryDirty();
    ScheduleAutoSave();
    RequestRender();
}

void InkApp::Redo() {
    if (m_doc.redoStack.empty()) return;
    ClearSelection();
    UndoEntry e = std::move(m_doc.redoStack.back());
    m_doc.redoStack.pop_back();

    switch (e.type) {
        case UndoEntry::Type::Replace:
            SwapEdit(m_doc,e);
            if(e.swapPages)LayoutChanged();
            break;
        case UndoEntry::Type::AddStroke:
            if (!e.savedStrokes.empty()) {
                m_doc.strokes.push_back(std::move(e.savedStrokes[0]));
                e.savedStrokes.clear();
            }
            break;
        case UndoEntry::Type::DeleteStrokes:
            RemoveIndexedStrokes(m_doc.strokes, e);
            break;
        case UndoEntry::Type::MoveStrokes:
            for (size_t idx : e.indices) {
                if (idx < m_doc.strokes.size()) {
                    for (auto& pt : m_doc.strokes[idx].samples) { pt.x += e.dx; pt.y += e.dy; }
                    m_doc.strokes[idx].InvalidateGpu();
                    m_doc.strokes[idx].UpdateBounds();
                }
            }
            break;
        case UndoEntry::Type::RecolorStrokes:
            for (size_t idx : e.indices) {
                if (idx < m_doc.strokes.size())
                    m_doc.strokes[idx].argb = e.newColor;
            }
            break;
        case UndoEntry::Type::ClearAll:
            for (auto& s : m_doc.strokes) s.InvalidateGpu();
            e.savedStrokes = std::move(m_doc.strokes);
            m_doc.strokes.clear();
            break;
    }
    if (e.type!=UndoEntry::Type::AddStroke) m_doc.index.Invalidate();
    m_doc.undoStack.push_back(std::move(e));
    m_renderer.MarkDryDirty();
    ScheduleAutoSave();
    RequestRender();
}

void InkApp::ClearAllStrokes() {
    if (m_doc.strokes.empty()) return;
    ClearSelection();
    m_doc.index.Sync(m_doc.strokes);
    if(m_doc.index.extended || lesson.privateInk) {
        for(size_t i=0;i<m_doc.strokes.size();++i)
            if(m_doc.strokes[i].teacher==lesson.privateInk)m_selected.insert(i);
        DeleteSelection();return;
    }
    UndoEntry e;
    e.type = UndoEntry::Type::ClearAll;
    for (auto& s : m_doc.strokes) s.InvalidateGpu();
    e.savedStrokes = std::move(m_doc.strokes);
    m_doc.strokes.clear();
    m_doc.index.Invalidate();
    m_doc.undoStack.push_back(std::move(e));
    m_doc.redoStack.clear();
    m_renderer.MarkDryDirty();
    ScheduleAutoSave();
    ShowToast(L"笔迹已清空，可撤销");
    RequestRender();
}

void InkApp::ShowFileMenu() {
    if(lesson.guard.Contact())return;
    ClearSideGuard();
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu,MF_STRING,1,m_keys.Menu(NewBoard,L"新建板书").c_str());
    AppendMenuW(menu,MF_STRING,2,m_keys.Menu(OpenBoard,L"打开板书").c_str());
    AppendMenuW(menu,MF_STRING,3,m_keys.Menu(SaveBoard,L"板书另存为").c_str());
    AppendMenuW(menu,MF_STRING,11,m_keys.Menu(LastBoard,L"恢复最近一次保存到副本").c_str());
    AppendMenuW(menu,MF_STRING,4,m_keys.Menu(RecoverBoard,L"恢复之前的备份到副本").c_str());
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,5,m_keys.Menu(ImportBook,L"导入或重新关联 PDF").c_str());
    AppendMenuW(menu,MF_STRING,6,m_keys.Menu(OptionsPng,L"导出 PNG 选项").c_str());
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING | (m_pressureEnabled ? MF_CHECKED : 0),7,m_keys.Menu(Pressure,L"笔锋压感").c_str());
    AppendMenuW(menu,MF_STRING | (m_shapeHoldEnabled ? MF_CHECKED : 0),8,m_keys.Menu(ShapeHold,L"长按转图形").c_str());
    AppendMenuW(menu,MF_STRING,9,m_keys.Menu(PaperStyle,L"切换纸张").c_str());
    AppendMenuW(menu,MF_STRING,10,L"清空笔迹");
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,13,L"自定义快捷键\tCtrl+,");
    AppendMenuW(menu,MF_STRING|(m_agentEnabled?MF_CHECKED:0),14,L"本机 Agent · 公开画板读写…");
    if(m_defaults!=PenDefaults{})AppendMenuW(menu,MF_STRING,15,L"清除 Agent 设定的启动偏好…");
    AppendMenuW(menu,MF_STRING,12,m_keys.Menu(HelpTour,L"使用教程").c_str());
    POINT pt = m_menuAnchor.value_or(POINT{});
    if (!m_menuAnchor) GetCursorPos(&pt);
    int pick = TrackPopupMenu(menu,TPM_RETURNCMD,pt.x,pt.y,0,m_hwnd,nullptr);
    DestroyMenu(menu);
    if(m_agentEnabled && pick && pick!=14)StopWriter(L"已交还画板控制权");
    switch (pick) {
        case 1: SwitchDocument(FileAction::New); break;
        case 2: SwitchDocument(FileAction::Open); break;
        case 3: SwitchDocument(FileAction::SaveAs); break;
        case 4: SwitchDocument(FileAction::Recover); break;
        case 11: SwitchDocument(FileAction::LastSaved); break;
        case 5: DoImportPdf(OpenPdfDialog(m_hwnd)); break;
        case 6: DoExportPng(true); break;
        case 7: ExecuteHudButton({{},HudAction::TogglePressure}); break;
        case 8: ExecuteHudButton({{},HudAction::ToggleShapeHold}); break;
        case 9: ExecuteHudButton({{},HudAction::TogglePaper}); break;
        case 10: ClearAllStrokes(); break;
        case 14:
            if(m_agentEnabled)StopWriter(L"本机 Agent 已关闭");
            else if(AgentAvailable() && MessageBoxW(m_hwnd,
                L"授权本机 Agent 读取当前板书的公开画面、翻页、书写、插空并修正自己的笔迹？\n\n"
                L"本机其他程序也能调用。请确认板书可供分享，外部模型可能接收截图。按 Esc、落笔或切换文档结束授权。",
                L"InkStudio · 本次任务",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES){
                ++m_agentRun;m_agentEnabled=true;m_viewId.clear();ShowToast(L"本机 Agent 已授权 · Esc 接管");
            }else if(!AgentAvailable())ShowToast(L"请先结束当前操作，切到公开层并移除幕布");
            break;
        case 15:
            if(MessageBoxW(m_hwnd,L"清除笔型、笔宽、压感等启动偏好？下次启动生效，保留自定义快捷键。",L"InkStudio",
                MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION)==IDYES)
                ShowToast(SavePreferences(m_keys,{})?L"已清除启动偏好":L"保存设置失败");
            break;
        case 12: OpenTutorial(); break;
        case 13: OpenShortcuts(); break;
    }
}

void InkApp::ExecuteHudButton(const HudButton& b) {
    switch (b.action) {
        case HudAction::AiHelp: DoCommand(SolveQuestion);break;
        case HudAction::Classroom:ClassMenu();break;
        case HudAction::FileMenu: ShowFileMenu(); break;
        case HudAction::SelectPreset: SelectPreset(b.param); break;
        case HudAction::SelectTool: SelectTool(ToolKind(b.param)); break;
        case HudAction::WidthDown: AdjustWidth(-1.0f); break;
        case HudAction::WidthUp: AdjustWidth(1.0f); break;
        case HudAction::Undo: Undo(); break;
        case HudAction::Redo: Redo(); break;
        case HudAction::ClearAll: ClearAllStrokes(); break;
        case HudAction::TogglePaper:
            m_doc.paper = PaperKind((int(m_doc.paper) + 1) % 4);
            m_renderer.MarkDryDirty();
            ScheduleAutoSave();
            RequestRender();
            break;
        case HudAction::TogglePressure:
            m_pressureEnabled = !m_pressureEnabled;
            ShowToast(m_pressureEnabled ? L"笔锋压感：开" : L"笔锋压感：关");
            RequestRender();
            break;
        case HudAction::ToggleShapeHold:
            m_shapeHoldEnabled = !m_shapeHoldEnabled;
            ShowToast(m_shapeHoldEnabled ? L"长按转图形：开" : L"长按转图形：关");
            RequestRender();
            break;
        case HudAction::ImportPdf: DoImportPdf(OpenPdfDialog(m_hwnd)); break;
        case HudAction::ExportPng: DoExportPng(true); break;
        case HudAction::ToggleFocus:
            m_focusMode = !m_focusMode;
            RequestRender();
            break;
        case HudAction::ZoomOut: ZoomAt(1.0f / 1.2f, float(m_renderer.Width()) * 0.5f, float(m_renderer.Height()) * 0.5f); break;
        case HudAction::ZoomIn: ZoomAt(1.2f, float(m_renderer.Width()) * 0.5f, float(m_renderer.Height()) * 0.5f); break;
        case HudAction::ZoomFit: FitToContent(); break;
        case HudAction::PrevPage: JumpPdfPage(-1); break;
        case HudAction::NextPage: JumpPdfPage(1); break;
        default: break;
    }
}

} // namespace ink
