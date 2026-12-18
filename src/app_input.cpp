#include "ink_app.h"

namespace ink {

void InkApp::ArmHoldTimer(float sx, float sy) {
    KillTimer(m_hwnd, kTimerShapeHold);
    if (!m_input || m_input->Snapped() || !m_shapeHoldEnabled) return;
    m_holdAnchor = { sx, sy };
    SetTimer(m_hwnd, kTimerShapeHold, 450, nullptr);
}

void InkApp::EraseAtWorld(float wx, float wy) {
    float hitR = (0.5f * m_eraserWidth * m_renderer.DpiScale()) / m_doc.camZ;
    Pt from = m_eraseFrom;
    m_eraseFrom = { wx, wy };
    RequestRender(); // The eraser outline follows movement over blank areas too.
    auto& strokes = m_doc.strokes;
    auto& log = m_eraseBatch;
    // Large boards keep stable indices during the gesture. Hide hits in both
    // render passes, then compact once on lift. An Esc just drops the mask.
    if(!m_eraseMask.empty()){
        size_t before=log.indices.size();
        D2D1_RECT_F area={std::min(from.x,wx)-hitR,std::min(from.y,wy)-hitR,
                         std::max(from.x,wx)+hitR,std::max(from.y,wy)+hitR};
        m_doc.Query(area,[&](size_t i,Stroke& s,bool,bool){
            if(!m_eraseMask[i] && !s.image && s.teacher==lesson.privateInk && HitTestSweep(s,from,m_eraseFrom,hitR)){
                log.indices.push_back(i);m_eraseMask[i]=1;
            }
        });
        if(before!=log.indices.size() && !lesson.privateInk)m_renderer.MarkDryDirty();
        return;
    }
    size_t first = log.indices.size(), out = 0;
    m_doc.index.Sync(strokes);
    for (size_t i = 0; i < strokes.size(); ++i) {
        if (i%StrokeIndex::stride==0) {
            const auto& b = m_doc.index.blocks[i/StrokeIndex::stride].box;
            if (std::max(from.x,wx)+hitR < b.left || std::min(from.x,wx)-hitR > b.right ||
                std::max(from.y,wy)+hitR < b.top || std::min(from.y,wy)-hitR > b.bottom) {
                size_t end = std::min(i+StrokeIndex::stride,strokes.size());
                if (out==i) out=end;
                else for (size_t j=i;j<end;++j) strokes[out++]=std::move(strokes[j]);
                i=end-1;
                continue;
            }
        }
        if (!strokes[i].image && strokes[i].teacher==lesson.privateInk && HitTestSweep(strokes[i], from, m_eraseFrom, hitR)) {
            log.indices.push_back(i);
            strokes[i].InvalidateGpu();
            log.savedStrokes.push_back(std::move(strokes[i]));
        } else {
            if (out != i) strokes[out] = std::move(strokes[i]);
            ++out;
        }
    }
    if (out == strokes.size()) return;
    strokes.resize(out);
    m_doc.index.InvalidateFrom(log.indices[first]);
    // Preserve reverse deletion order for each distinct segment in this gesture.
    std::reverse(log.indices.begin() + first, log.indices.end());
    std::reverse(log.savedStrokes.begin() + first, log.savedStrokes.end());
    m_renderer.MarkDryDirty();
}

void InkApp::BeginInput(float sx, float sy, bool isPen, float pressure, bool forceErase, bool forcePan, double tsMs) {
    m_hoverVisible = true;
    m_hoverX = sx; m_hoverY = sy;

    m_hoveredBtn = -1;
    m_hoverEraser = forceErase;
    if(lesson.pickingArea){
        if(forceErase || forcePan || m_renderer.HitTestHud(sx,sy)>=0){StopWriter(L"已取消框选");return;}
        StartLesson({sx,sy});return;
    }
    // Check HUD button click first (when not panning with Space/Middle)
    if (!forcePan && !m_spaceDown) {
        int hit = m_renderer.HitTestHud(sx, sy);
        if (hit >= 0) {
            m_hudCaptured = true;
            m_hoveredBtn = hit;
            m_pressedBtn = hit;
            m_pressedLayout = m_renderer.LayoutVersion();
            if (auto b=m_renderer.GetHudButton(hit)) {
                m_pressedAction=b->action;
                m_pressedParam=b->param;
            } else m_pressedAction=HudAction::None;
            RequestRender();
            return;
        }
    }

    int row=m_renderer.ThumbnailAt(lesson,{sx,sy});
    if(row>=0) {
        lesson.thumbPick=row;lesson.cursor={sx,sy};
        RequestRender();return;
    }
    if (forcePan || m_spaceDown || (!forceErase && lesson.mode==Mode::Write && m_tool == ToolKind::Hand)) {
        m_isPanning = true;
        m_panStartX = sx;
        m_panStartY = sy;
        m_panOrigin = {m_doc.camX,m_doc.camY};
        RequestRender();
        return;
    }

    Pt wpt = ScreenToWorld(sx, sy);

    if(!forceErase && StartLesson({sx,sy}))return;
    if (forceErase || m_tool == ToolKind::Eraser) {
        ClearSelection();
        m_isErasing = true;
        m_eraseFrom = wpt;
        if(m_doc.strokes.size()>=8192)m_eraseMask.assign(m_doc.strokes.size(),0);
        m_eraseBatch = UndoEntry{};
        m_eraseBatch.type = UndoEntry::Type::DeleteStrokes;
        EraseAtWorld(wpt.x, wpt.y);
        return;
    }

    if (m_tool == ToolKind::Lasso) {
        // Check if clicking inside existing selection box -> start dragging selection!
        if (!m_selected.empty()) {
            float pad = 12.0f / m_doc.camZ;
            if (wpt.x >= m_selectionBounds.left - pad && wpt.x <= m_selectionBounds.right + pad &&
                wpt.y >= m_selectionBounds.top - pad && wpt.y <= m_selectionBounds.bottom + pad) {
                m_draggingSel = true;
                m_dragStartWorld = wpt;
                m_dragDx = m_dragDy = 0.0f;
                RequestRender();
                return;
            }
        }
        ClearSelection();
        m_lassoActive = true;
        m_lassoPoly.clear();
        m_lassoPoly.push_back(wpt);
        RequestRender();
        return;
    }

    if (m_doc.strokes.size()>=kMaxStrokes) {
        m_rejected=true;
        ShowToast(L"已达 100 万笔上限，请新建板书或删除部分笔迹");
        return;
    }
    m_doc.index.Sync(m_doc.strokes);
    if (m_doc.index.points>=kTotalPoints) {
        m_rejected=true;
        ShowToast(L"采样总量已满，请新建板书或删除部分笔迹");
        return;
    }
    m_sampleLimit = std::min(kMaxPoints,kTotalPoints-m_doc.index.points);
    // Start Pen / Highlighter wet stroke
    ClearSelection();
    auto brush = kPresets[m_activePreset];
    brush.width = m_currentWidth;
    m_input.emplace(brush, isPen, m_pressureEnabled && lesson.pen!=1, m_doc.camZ / m_renderer.DpiScale(), wpt, pressure, tsMs);
    if(lesson.pen==2 && !brush.highlighter){m_input->Preview().chalk=true;m_input->Preview().opacity=.72f;}
    AppendActiveSampleGpu(m_renderer.DC(), m_input->Preview());
    ArmHoldTimer(sx, sy);
    RequestRender();
}

void InkApp::ContinueInput(float sx, float sy, float pressure, double tsMs, bool final) {
    if (!m_hoverVisible) m_mouseTracked = false;
    if(m_renderer.NearHint(sx,sy)!=m_renderer.NearHint(m_hoverX,m_hoverY))RequestRender();
    m_hoverVisible = true;
    m_hoverX = sx; m_hoverY = sy;
    if (m_rejected) return;
    if(lesson.thumbPick>=0){lesson.cursor={sx,sy};return;}
    if (m_hudCaptured) {
        int hit=m_renderer.HitTestHud(sx,sy);
        if (hit!=m_pressedBtn || m_pressedLayout!=m_renderer.LayoutVersion()) hit=-1;
        if (hit!=m_hoveredBtn) { m_hoveredBtn=hit; RequestRender(); }
        return;
    }

    if (m_isPanning) {
        m_doc.camX = m_panOrigin.x + (sx - m_panStartX);
        m_doc.camY = m_panOrigin.y + (sy - m_panStartY);
        m_renderer.MarkDryDirty();
        RequestRender();
        return;
    }

    Pt wpt = ScreenToWorld(sx, sy);

    if(MoveLesson({sx,sy}))return;
    if (m_isErasing) {
        EraseAtWorld(wpt.x, wpt.y);
        return;
    }

    if (m_draggingSel) {
        float dx=wpt.x-m_dragStartWorld.x, dy=wpt.y-m_dragStartWorld.y;
        if (dx!=m_dragDx || dy!=m_dragDy) {
            m_dragDx=dx; m_dragDy=dy;
            m_renderer.MarkDryDirty();
            RequestRender();
        }
        return;
    }

    if (m_lassoActive) {
        if (final || m_lassoPoly.empty() || std::hypot(wpt.x - m_lassoPoly.back().x, wpt.y - m_lassoPoly.back().y) > 4.0f / m_doc.camZ) {
            m_lassoPoly.push_back(wpt);
            RequestRender();
        }
        return;
    }

    if (!m_input) {
        int h = m_renderer.HitTestHud(sx, sy);
        if (h != m_hoveredBtn) { m_hoveredBtn = h; RequestRender(); }
        else if (lesson.mode==Mode::Line || m_hoverEraser || m_tool == ToolKind::Pen || m_tool == ToolKind::Highlighter || m_tool == ToolKind::Eraser) {
            RequestRender();
        }
        return;
    }

    if (m_input->RawSampleCount() >= m_sampleLimit && !m_input->Snapped()) {
        if (!final) ShowToast(L"本笔已达采样上限，请抬笔");
        return;
    }
    bool snapped = m_input->Snapped();
    auto change = m_input->Add(wpt, pressure, tsMs, final);
    if (snapped && !m_input->Snapped()) { m_toastUntilMs = 0; RequestRender(); }
    if (!final && m_shapeHoldEnabled && !m_input->Snapped() &&
        std::hypot(sx - m_holdAnchor.x, sy - m_holdAnchor.y) > 6.0f * m_renderer.DpiScale()) {
        ArmHoldTimer(sx, sy);
    }
    if (change == StrokeInput::Change::None) return;
    auto& preview = m_input->Preview();
    if (change == StrokeInput::Change::Append) AppendActiveSampleGpu(m_renderer.DC(), preview);
    else BuildStrokeGpu(m_renderer.D2DFactory(), m_renderer.DC(), preview);
    RequestRender();
}

bool InkApp::HasGesture() const { return m_activePointerId || m_mouseButton; }

bool InkApp::PenIsEraser(const POINTER_PEN_INFO& pen) {
    return (pen.penFlags & (PEN_FLAG_ERASER | PEN_FLAG_INVERTED)) != 0;
}

float InkApp::PenPressure(const POINTER_PEN_INFO& pen) {
    return (pen.penMask & PEN_MASK_PRESSURE) ? float(std::min<UINT32>(pen.pressure,1024)) / 1024.0f : 0.5f;
}

double InkApp::PenTime(const POINTER_PEN_INFO& pen) {
    static const double msPerTick = [] {
        LARGE_INTEGER frequency{};
        QueryPerformanceFrequency(&frequency);
        return 1000.0 / double(frequency.QuadPart);
    }();
    const auto& pi = pen.pointerInfo;
    if (pi.PerformanceCount) return double(pi.PerformanceCount) * msPerTick;
    return pi.dwTime ? double(pi.dwTime) : NowMs();
}

void InkApp::ProcessPenSample(const POINTER_PEN_INFO& pen, bool final) {
    Pt c = PointerToClientFloat(m_hwnd, pen.pointerInfo);
    ContinueInput(c.x, c.y, PenPressure(pen), PenTime(pen), final);
}

void InkApp::ReverseEraseBatch() {
    std::reverse(m_eraseBatch.indices.begin(), m_eraseBatch.indices.end());
    std::reverse(m_eraseBatch.savedStrokes.begin(), m_eraseBatch.savedStrokes.end());
}

void InkApp::FinishGesture(bool cancel, bool lifted) {
    if (!HasGesture()) return;
    std::optional<HudButton> clicked;
    if (!cancel && lifted && m_hudCaptured && m_pressedLayout==m_renderer.LayoutVersion() &&
        m_renderer.HitTestHud(m_hoverX,m_hoverY)==m_pressedBtn) {
        auto b=m_renderer.GetHudButton(m_pressedBtn);
        if (b && b->action==m_pressedAction && b->param==m_pressedParam) clicked=*b;
    }
    m_rejected=false;
    m_pressedBtn = -1;
    bool release = m_mouseButton && GetCapture() == m_hwnd;
    m_mouseButton = 0;
    m_activePointerId = 0;
    KillTimer(m_hwnd, kTimerShapeHold);
    if(EndLesson(cancel || !lifted)) {
        // Keep collecting the mapped left button until the tip actually lifts.
        if(release && !lesson.guard.mouse)ReleaseCapture();
        RequestRender();return;
    }
    if (!cancel) {
        EndInput();
    } else {
        // Small erases compact in place. A deferred erase still has all original strokes.
        if (m_isErasing) {
            if(m_eraseMask.empty()){
                ReverseEraseBatch();
                RestoreIndexedStrokes(m_doc.strokes, m_eraseBatch);
                m_doc.index.Invalidate();
            }else m_eraseMask.clear();
            m_eraseBatch = {};
            m_renderer.MarkDryDirty();
        }
        if (m_isPanning) {
            m_doc.camX = m_panOrigin.x;
            m_doc.camY = m_panOrigin.y;
            m_renderer.MarkDryDirty();
        }
        if (m_draggingSel) m_renderer.MarkDryDirty();
        m_dragDx = m_dragDy = 0;
        m_lassoPoly.clear();
        m_lassoActive = m_draggingSel = m_hudCaptured = m_isPanning = m_isErasing = false;
        m_input.reset();
        m_toastUntilMs = 0;
    }
    if (release) ReleaseCapture();
    if (clicked) {
        POINT anchor{LONG(clicked->rect.left),LONG(clicked->rect.bottom+6*m_renderer.DpiScale())};
        ClientToScreen(m_hwnd,&anchor);
        m_menuAnchor = anchor;
        ExecuteHudButton(*clicked);
        m_menuAnchor.reset();
    }
    RequestRender();
}

void InkApp::EndInput() {
    if (m_hudCaptured) {
        m_hudCaptured = false;
        m_hoveredBtn = m_renderer.HitTestHud(m_hoverX, m_hoverY);
        return;
    }
    if (m_isPanning) {
        m_isPanning = false;
        if (m_doc.camX != m_panOrigin.x || m_doc.camY != m_panOrigin.y) ScheduleAutoSave();
        return;
    }

    if (m_isErasing) {
        m_isErasing = false;
        bool deferred=!m_eraseMask.empty();
        m_eraseMask.clear();
        if (!m_eraseBatch.indices.empty()) {
            if(deferred){
                auto& ids=m_eraseBatch.indices;
                std::sort(ids.begin(),ids.end());
                RemoveIndexedStrokes(m_doc.strokes,m_eraseBatch);
                m_doc.index.InvalidateFrom(ids.front());
                m_doc.index.Sync(m_doc.strokes);
            }else ReverseEraseBatch();
            m_doc.undoStack.push_back(std::move(m_eraseBatch));
            m_doc.redoStack.clear();
            ScheduleAutoSave();
        }
        RequestRender();
        return;
    }

    if (m_draggingSel) {
        m_draggingSel = false;
        if (m_dragDx != 0 || m_dragDy != 0) {
            auto b=m_selectionBounds;
            if(!(std::abs(b.left+m_dragDx)<=1e9f && std::abs(b.right+m_dragDx)<=1e9f &&
                std::abs(b.top+m_dragDy)<=1e9f && std::abs(b.bottom+m_dragDy)<=1e9f)) {
                m_dragDx=m_dragDy=0;m_renderer.MarkDryDirty();ShowToast(L"移动超出范围，已取消");return;
            }
            UndoEntry e;
            e.type = UndoEntry::Type::MoveStrokes;
            e.dx = m_dragDx;
            e.dy = m_dragDy;
            for (size_t idx : m_selected) {
                if (idx < m_doc.strokes.size()) {
                    e.indices.push_back(idx);
                    for (auto& pt : m_doc.strokes[idx].samples) { pt.x += m_dragDx; pt.y += m_dragDy; }
                    m_doc.strokes[idx].InvalidateGpu();
                    m_doc.strokes[idx].UpdateBounds();
                }
            }
            m_doc.undoStack.push_back(std::move(e));
            m_doc.redoStack.clear();
            UpdateSelectionBounds();
            m_doc.index.Invalidate();
            ScheduleAutoSave();
        }
        m_dragDx = m_dragDy = 0.0f;
        m_renderer.MarkDryDirty();
        RequestRender();
        return;
    }

    if (m_lassoActive) {
        m_lassoActive = false;
        m_selected.clear();
        if (m_lassoPoly.size() >= 3) {
            const auto bounds = LassoBounds(m_lassoPoly);
            m_doc.Query(bounds,[&](size_t i,Stroke& stroke,bool,bool){
                if(stroke.teacher==lesson.privateInk && StrokeInLasso(stroke,m_lassoPoly,bounds))m_selected.insert(i);
            });
            UpdateSelectionBounds();
            if (!m_selected.empty()) {
                ShowToast(L"已选中 " + std::to_wstring(m_selected.size()) + L" 笔 · 拖动移动，选笔色改色" + (m_keys.Label(Remove).empty()?std::wstring{}:L" · "+m_keys.Label(Remove)+L" 删除"));
            }
        }
        m_lassoPoly.clear();
        RequestRender();
        return;
    }

    if (!m_input) return;
    Stroke s = std::move(*m_input).Finish();
    m_input.reset();
    if (s.samples.size()>m_sampleLimit) {
        s.samples.resize(m_sampleLimit);
        s.InvalidateGpu();
        ShowToast(L"本笔已达采样上限，请新建板书");
    }
    if(!std::all_of(s.samples.begin(),s.samples.end(),[](InkSample q){
        return std::abs(q.x)<=1e9f && std::abs(q.y)<=1e9f;
    })) {ShowToast(L"超出书写范围，请放大后重试");return;}
    s.teacher=lesson.privateInk;
    if(s.isSharpPoly && s.samples.size()==2 && lesson.arrows) {AddLineGroup(std::move(s));return;}
    if (!s.d2dInk && !s.d2dPoly) BuildStrokeGpu(m_renderer.D2DFactory(), m_renderer.DC(), s);
    m_doc.strokes.push_back(std::move(s));
    m_doc.index.Sync(m_doc.strokes);
    UndoEntry e;
    e.type = UndoEntry::Type::AddStroke;
    e.indices.push_back(m_doc.strokes.size() - 1);
    m_doc.undoStack.push_back(std::move(e));
    m_doc.redoStack.clear();

    // O(1) commit directly to cached dry bitmap!
    m_renderer.CommitStrokeToDry(m_doc, m_doc.strokes.back());
    ScheduleAutoSave();
    RequestRender();
}

} // namespace ink
