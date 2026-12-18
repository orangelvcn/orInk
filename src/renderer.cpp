#include "renderer.h"
#include "pdf_io.h"
#include "ink_engine.h"
#include <cstdio>

namespace ink {

bool Renderer::Init(HWND hwnd, UINT width, UINT height, float dpiScale) {
    m_hwnd = hwnd;
    m_width = std::max(1u, width);
    m_height = std::max(1u, height);
    m_dpiScale = std::max(1.0f, dpiScale);

    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1 };
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
        &m_d3dDevice, nullptr, nullptr
    );
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
            levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
            &m_d3dDevice, nullptr, nullptr
        );
    }
    if (FAILED(hr)) return false;

    if (FAILED(m_d3dDevice.As(&m_dxgiDevice))) return false;

    D2D1_FACTORY_OPTIONS opts{};
    ComPtr<ID2D1Factory1> baseFactory;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory3), &opts, &baseFactory))) return false;
    if (FAILED(baseFactory.As(&m_d2dFactory))) return false;

    ComPtr<ID2D1Device> d2dDevBase;
    if (FAILED(m_d2dFactory->CreateDevice(m_dxgiDevice.Get(), &d2dDevBase))) return false;
    if (FAILED(d2dDevBase.As(&m_d2dDevice))) return false;

    ComPtr<ID2D1DeviceContext> dcBase;
    if (FAILED(m_d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dcBase))) return false;
    if (FAILED(dcBase.As(&m_dc))) return false;
    m_dc->SetDpi(96.0f, 96.0f);
    m_dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    m_dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    if (hwnd && !BindWindow(hwnd)) return false;

    D2D1_INK_STYLE_PROPERTIES inkProps = D2D1::InkStyleProperties(D2D1_INK_NIB_SHAPE_ROUND, D2D1::Matrix3x2F::Identity());
    if (FAILED(m_dc->CreateInkStyle(&inkProps, &m_inkStyle))) return false;

    D2D1_STROKE_STYLE_PROPERTIES1 sharpProps = D2D1::StrokeStyleProperties1(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
        D2D1_LINE_JOIN_ROUND, 4.0f, D2D1_DASH_STYLE_SOLID, 0.0f,
        D2D1_STROKE_TRANSFORM_TYPE_NORMAL
    );
    m_d2dFactory->CreateStrokeStyle(&sharpProps, nullptr, 0, &m_sharpStrokeStyle);

    float dashes[] = { 6.0f, 4.0f };
    D2D1_STROKE_STYLE_PROPERTIES1 dashProps = D2D1::StrokeStyleProperties1(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
        D2D1_LINE_JOIN_ROUND, 4.0f, D2D1_DASH_STYLE_CUSTOM, 0.0f,
        D2D1_STROKE_TRANSFORM_TYPE_NORMAL
    );
    m_d2dFactory->CreateStrokeStyle(&dashProps, dashes, ARRAYSIZE(dashes), &m_dashStrokeStyle);

    if (FAILED(m_dc->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &m_brush))) return false;

    if (!hwnd) return true; // Off-screen renderer owned by the PNG export worker.
    if (SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(m_dwrite.GetAddressOf())))) {
        auto makeFont = [&](float sz, DWRITE_FONT_WEIGHT w, ComPtr<IDWriteTextFormat>& out) {
            m_dwrite->CreateTextFormat(L"Microsoft YaHei UI", nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, sz * m_dpiScale, L"zh-CN", &out);
            if (out) {
                out->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            }
        };
        makeFont(13.0f, DWRITE_FONT_WEIGHT_MEDIUM, m_fontUi);
        makeFont(12.0f, DWRITE_FONT_WEIGHT_NORMAL, m_fontSmall);
        makeFont(14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, m_fontToast);
    }

    return CreateWindowSizeResources();
}

bool Renderer::BindWindow(HWND hwnd) {
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> dxgiFactory;
    if (FAILED(m_dxgiDevice->GetAdapter(&adapter))) return false;
    if (FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory)))) return false;

    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.Width = m_width;
    scDesc.Height = m_height;
    scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scDesc.SampleDesc.Count = 1;
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.BufferCount = 2;
    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    scDesc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    scDesc.Scaling = DXGI_SCALING_STRETCH;
    scDesc.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    if (FAILED(dxgiFactory->CreateSwapChainForComposition(m_dxgiDevice.Get(), &scDesc, nullptr, &m_swapChain))) {
        scDesc.Flags = 0;
        if (FAILED(dxgiFactory->CreateSwapChainForComposition(m_dxgiDevice.Get(), &scDesc, nullptr, &m_swapChain)))
            return false;
    }
    if (SUCCEEDED(m_swapChain.As(&m_swapChain2))) {
        m_swapChain2->SetMaximumFrameLatency(1);
        m_frameWaitable = m_swapChain2->GetFrameLatencyWaitableObject();
    }

    if (FAILED(DCompositionCreateDevice(m_dxgiDevice.Get(), IID_PPV_ARGS(&m_compDevice)))) return false;
    if (FAILED(m_compDevice->CreateTargetForHwnd(hwnd, TRUE, &m_compTarget))) return false;
    if (FAILED(m_compDevice->CreateVisual(&m_compVisual))) return false;
    if (FAILED(m_compVisual->SetContent(m_swapChain.Get()))) return false;
    if (FAILED(m_compTarget->SetRoot(m_compVisual.Get()))) return false;
    if (FAILED(m_compDevice->Commit())) return false;

    return true;
}

bool Renderer::RestoreDevice(Document& doc) {
    for (auto& page : doc.pdfPages) page.bitmap.Reset();
    for (auto& stroke : doc.strokes) stroke.InvalidateGpu();
    ResetStudentDevice();
    // Release the old HWND binding before attaching a new DirectComposition tree.
    m_compTarget.Reset();
    m_compVisual.Reset();
    m_compDevice.Reset();
    m_targetBitmap.Reset();
    m_dryBitmap.Reset();
    m_swapChain2.Reset();
    m_swapChain.Reset();
    if (m_frameWaitable) { CloseHandle(m_frameWaitable); m_frameWaitable=nullptr; }
    m_dc.Reset();
    m_brush.Reset();
    m_inkStyle.Reset();
    m_sharpStrokeStyle.Reset();
    m_dashStrokeStyle.Reset();
    m_d2dDevice.Reset();
    m_d2dFactory.Reset();
    m_dxgiDevice.Reset();
    m_d3dDevice.Reset();
    m_dwrite.Reset();
    m_fontUi.Reset(); m_fontSmall.Reset(); m_fontToast.Reset();
    m_dryDirty = true;
    if (Init(m_hwnd,m_width,m_height,m_dpiScale)) return true;
    m_d3dDevice.Reset();
    return false;
}

bool Renderer::CreateWindowSizeResources() {
    m_dc->SetTarget(nullptr);
    m_targetBitmap.Reset();
    m_dryBitmap.Reset();

    ComPtr<IDXGISurface> backBuffer;
    if (FAILED(m_swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer)))) return false;

    D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        96.0f, 96.0f
    );
    if (FAILED(m_dc->CreateBitmapFromDxgiSurface(backBuffer.Get(), &bp, &m_targetBitmap))) return false;

    D2D1_BITMAP_PROPERTIES1 dryProps = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f
    );
    if (FAILED(m_dc->CreateBitmap(D2D1::SizeU(m_width, m_height), nullptr, 0, &dryProps, &m_dryBitmap))) return false;

    m_dryDirty = true;
    return true;
}

void Renderer::Resize(UINT width, UINT height, float dpiScale) {
    width = std::max(1u, width);
    height = std::max(1u, height);
    if (Ready() && width == m_width && height == m_height && std::abs(dpiScale - m_dpiScale) < 0.01f) return;

    m_width = width;
    m_height = height;
    ++m_layoutVersion;
    bool dpiChanged = std::abs(dpiScale - m_dpiScale) >= 0.01f;
    m_dpiScale = std::max(1.0f, dpiScale);
    if (!m_d3dDevice || !m_dc || !m_swapChain) return;

    m_dc->SetTarget(nullptr);
    m_targetBitmap.Reset();
    m_dryBitmap.Reset();

    UINT flags = m_frameWaitable ? DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT : 0;
    if (SUCCEEDED(m_swapChain->ResizeBuffers(2, m_width, m_height, DXGI_FORMAT_B8G8R8A8_UNORM, flags))) {
        CreateWindowSizeResources();
    }

    if (dpiChanged && m_dwrite) {
        m_fontUi.Reset(); m_fontSmall.Reset(); m_fontToast.Reset();
        auto makeFont = [&](float sz, DWRITE_FONT_WEIGHT w, ComPtr<IDWriteTextFormat>& out) {
            m_dwrite->CreateTextFormat(L"Microsoft YaHei UI", nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, sz * m_dpiScale, L"zh-CN", &out);
            if (out) {
                out->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            }
        };
        makeFont(13.0f, DWRITE_FONT_WEIGHT_MEDIUM, m_fontUi);
        makeFont(12.0f, DWRITE_FONT_WEIGHT_NORMAL, m_fontSmall);
        makeFont(14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, m_fontToast);
    }
    m_dryDirty = true;
}

bool Renderer::DrawPaperBackground(ID2D1DeviceContext2* dc, PaperKind paper, float wx0, float wy0, float wx1, float wy1, float camZ) {
    ComPtr<ID2D1SolidColorBrush> b;
    if (dc == m_dc.Get() && m_brush) {
        b = m_brush;
        b->SetColor(D2D1::ColorF(1,1,1,1));
    } else if (FAILED(dc->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &b))) return false;
    if(dc==m_dc.Get() && m_theme) {
        b->SetColor(ArgbToD2D(m_theme==1?0xff103d36:0xff222631));
        dc->FillRectangle(D2D1::RectF(wx0,wy0,wx1,wy1),b.Get());
        return true;
    }
    dc->FillRectangle(D2D1::RectF(wx0, wy0, wx1, wy1), b.Get());
    if (paper == PaperKind::Plain) return true;

    float gap = (paper == PaperKind::Lines) ? 56.0f : 36.0f;
    while (gap * camZ < 14.0f) gap *= 2.0f;

    float sx = std::floor(wx0 / gap) * gap;
    float sy = std::floor(wy0 / gap) * gap;

    if (paper == PaperKind::Dots) {
        b->SetColor(D2D1::ColorF(0.80f, 0.78f, 0.88f, 1.0f));
        float r = std::max(1.2f, 1.4f / std::min(1.0f, camZ));
        for (double x = sx; x <= wx1; x += gap) {
            for (double y = sy; y <= wy1; y += gap) {
                dc->FillRectangle(D2D1::RectF(float(x)-r, float(y)-r, float(x)+r, float(y)+r), b.Get());
            }
        }
        return true;
    }

    b->SetColor(D2D1::ColorF(0.90f, 0.89f, 0.95f, 1.0f));
    float lw = 1.0f / std::max(0.25f, camZ);
    if (paper == PaperKind::Grid) {
        for (double x = sx; x <= wx1; x += gap)
            dc->DrawLine(D2D1::Point2F(float(x), wy0), D2D1::Point2F(float(x), wy1), b.Get(), lw);
    }
    for (double y = sy; y <= wy1; y += gap)
        dc->DrawLine(D2D1::Point2F(wx0, float(y)), D2D1::Point2F(wx1, float(y)), b.Get(), lw);
    return true;
}

bool Renderer::DrawSingleStroke(ID2D1DeviceContext2* dc, Stroke& s, float offsetX, float offsetY,int theme) {
    if (s.samples.empty()) return true;
    if(s.image) {
        auto& im=*s.image;
        if(!s.imageGpu) {
            auto prop=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
            if(FAILED(dc->CreateBitmap(D2D1::SizeU(im.w,im.h),im.pixels.data(),4*im.w,&prop,&s.imageGpu))) return false;
        }
        auto o=Pos(s.samples[0]),a=Pos(s.samples[1])-o,b=Pos(s.samples[3])-o;
        D2D1_MATRIX_3X2_F prev; dc->GetTransform(&prev);
        dc->SetTransform(D2D1::Matrix3x2F(a.x/im.w,a.y/im.w,b.x/im.h,b.y/im.h,o.x+offsetX,o.y+offsetY)*prev);
        dc->DrawBitmap(s.imageGpu.Get(),nullptr,1.f,D2D1_INTERPOLATION_MODE_LINEAR);
        dc->SetTransform(prev);return true;
    }
    if (!s.d2dInk && !s.d2dPoly) BuildStrokeGpu(m_d2dFactory.Get(), dc, s);

    D2D1_MATRIX_3X2_F savedTransform;
    bool shifted = (offsetX != 0.0f || offsetY != 0.0f);
    if (shifted) {
        dc->GetTransform(&savedTransform);
        dc->SetTransform(D2D1::Matrix3x2F::Translation(offsetX, offsetY) * savedTransform);
    }

    ID2D1SolidColorBrush* useBrush = nullptr;
    ComPtr<ID2D1SolidColorBrush> tempBrush;
    if (dc == m_dc.Get() && m_brush) {
        m_brush->SetColor(ArgbToD2D(BoardColor(s.argb,m_theme), s.opacity));
        useBrush = m_brush.Get();
    } else {
        dc->CreateSolidColorBrush(ArgbToD2D(BoardColor(s.argb,theme), s.opacity), &tempBrush);
        useBrush = tempBrush.Get();
    }
    if (!useBrush || (!s.d2dInk && !s.d2dPoly)) {
        if (shifted) dc->SetTransform(savedTransform);
        return false;
    }

    if (s.d2dPoly) {
        dc->DrawGeometry(s.d2dPoly.Get(), useBrush, s.baseWidth, s.dashed ? m_dashStrokeStyle.Get() : m_sharpStrokeStyle.Get());
    } else if (s.d2dInk) {
        dc->DrawInk(s.d2dInk.Get(), useBrush, m_inkStyle.Get());
    }
    if(s.chalk) {
        auto color=useBrush->GetColor();color.a*=.46f;useBrush->SetColor(color);
        ForEachChalkGrain(s,[&](Pt q,float r) {
            dc->FillEllipse(D2D1::Ellipse({q.x,q.y},r,r),useBrush);
        });
    }

    if (shifted) dc->SetTransform(savedTransform);
    return true;
}

void Renderer::RebuildDryCache(Document& doc, const RenderState& state) {
    if (!m_dryBitmap) return;
    ++m_dryBuilds;
    m_dc->SetTarget(m_dryBitmap.Get());
    m_dc->BeginDraw();

    float invZ = 1.0f / doc.camZ;
    float wx0 = -doc.camX * invZ;
    float wy0 = -doc.camY * invZ;
    float wx1 = (float(m_width) - doc.camX) * invZ;
    float wy1 = (float(m_height) - doc.camY) * invZ;

    D2D1_MATRIX_3X2_F cam = D2D1::Matrix3x2F::Scale(doc.camZ, doc.camZ) * D2D1::Matrix3x2F::Translation(doc.camX, doc.camY);
    m_dc->SetTransform(cam);

    bool complete = DrawPaperBackground(m_dc.Get(), doc.paper, wx0, wy0, wx1, wy1, doc.camZ);

    // Draw visible PDF pages
    for (const auto& pg : doc.pdfPages) {
        if (pg.x + pg.w < wx0 || pg.x > wx1 || pg.y + pg.h < wy0 || pg.y > wy1) continue;
        // Soft drop shadow
        m_brush->SetColor(D2D1::ColorF(0.28f, 0.24f, 0.45f, 0.12f));
        float sh = 6.0f / doc.camZ;
        m_dc->FillRectangle(D2D1::RectF(pg.x + sh, pg.y + sh, pg.x + pg.w + sh, pg.y + pg.h + sh), m_brush.Get());
        m_brush->SetColor(D2D1::ColorF(1,1,1,1));
        m_dc->FillRectangle(D2D1::RectF(pg.x,pg.y,pg.x+pg.w,pg.y+pg.h),m_brush.Get());
        DrawPage(m_dc.Get(),pg);
        m_brush->SetColor(D2D1::ColorF(0.84f, 0.82f, 0.92f, 1.0f));
        m_dc->DrawRectangle(D2D1::RectF(pg.x, pg.y, pg.x + pg.w, pg.y + pg.h), m_brush.Get(), 1.2f / doc.camZ);
    }

    // Composite dragged and stationary strokes in their original document order.
    doc.index.Sync(doc.strokes);
    for (size_t i = 0; i < doc.strokes.size(); ++i) {
        if (i%StrokeIndex::stride==0) {
            const auto& box=doc.index.blocks[i/StrokeIndex::stride].box;
            auto outside=[&](float dx,float dy) {
                return box.right+dx<wx0 || box.left+dx>wx1 || box.bottom+dy<wy0 || box.top+dy>wy1;
            };
            if (outside(0,0) && (!state.draggingSelection || outside(state.dragDx,state.dragDy))) {
                i+=StrokeIndex::stride-1;
                continue;
            }
        }
        bool dragged = state.draggingSelection && state.selected && state.selected->count(i);
        float dx = dragged ? state.dragDx : 0, dy = dragged ? state.dragDy : 0;
        Stroke& s = doc.strokes[i];
        if(s.teacher || state.Erased(i))continue;
        if (s.bounds.right+dx < wx0 || s.bounds.left+dx > wx1 || s.bounds.bottom+dy < wy0 || s.bounds.top+dy > wy1) continue;
        if (!DrawSingleStroke(m_dc.Get(), s, dx, dy)) complete = false;
    }

    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dryDirty = FAILED(m_dc->EndDraw()) || !complete;
    if (m_dryDirty) m_targetBitmap.Reset();
}

void Renderer::CommitStrokeToDry(const Document& doc, Stroke& stroke) {
    if(stroke.teacher) return;
    m_publicDirty=true;
    if (m_dryDirty || !m_dryBitmap) {
        m_dryDirty = true;
        return;
    }
    m_dc->SetTarget(m_dryBitmap.Get());
    m_dc->BeginDraw();
    D2D1_MATRIX_3X2_F cam = D2D1::Matrix3x2F::Scale(doc.camZ, doc.camZ) * D2D1::Matrix3x2F::Translation(doc.camX, doc.camY);
    m_dc->SetTransform(cam);
    if (!DrawSingleStroke(m_dc.Get(), stroke)) m_dryDirty = true;
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    if (FAILED(m_dc->EndDraw())) m_dryDirty = true;
}

void Renderer::BuildHudLayout(const Document& doc, const RenderState& state) {
    m_buttons.clear();
    float s = m_dpiScale;
    float W = float(m_width), H = float(m_height);

    if (!state.focusMode) {
        float bh = 34.0f * s;
        float pad = 7.0f * s;
        float gap = 4.0f * s;
        float y = 12.0f * s;

        struct Item { HudAction act; int param; float w; std::wstring text; uint32_t sw; bool active; bool prim; bool newRow=false; };
        std::vector<Item> items;
        items.push_back({ HudAction::FileMenu, 0, 55.0f * s, L"文件", 0, false, false });
        bool standard=!state.lesson || state.lesson->mode==Mode::Write;
        items.push_back({ HudAction::Classroom, 0, 56.0f*s,L"教学",0,!standard && state.lesson->mode!=Mode::Solve,false });
        items.push_back({ HudAction::AiHelp,0,78*s,L"AI 解题",0,state.lesson && state.lesson->mode==Mode::Solve,true });

        for (int i = 0; i < 4; ++i) {
            bool act = standard && (state.tool == ToolKind::Pen || state.tool == ToolKind::Highlighter) && state.activePreset == i;
            items.push_back({ HudAction::SelectPreset, i, 54.0f * s, kPresets[i].label, kPresets[i].argb, act, false });
        }
        items.push_back({ HudAction::WidthDown, 0, 28.0f * s, L"-", 0, false, false });
        wchar_t wbuf[16];
        std::swprintf(wbuf, 16, L"%.0fpx", state.currentWidth);
        items.push_back({ HudAction::None, 0, 42.0f * s, wbuf, 0, false, false });
        items.push_back({ HudAction::WidthUp, 0, 28.0f * s, L"+", 0, false, false });

        items.push_back({ HudAction::SelectTool, int(ToolKind::Eraser), 54.0f * s, L"橡皮", 0, standard && state.tool == ToolKind::Eraser, false });
        items.push_back({ HudAction::SelectTool, int(ToolKind::Lasso), 54.0f * s, L"套索", 0, standard && state.tool == ToolKind::Lasso, false });
        items.push_back({ HudAction::SelectTool, int(ToolKind::Hand), 54.0f * s, L"抓手", 0, standard && state.tool == ToolKind::Hand, false });
        items.push_back({ HudAction::Undo, 0, 48.0f * s, L"撤销", 0, false, false });
        items.push_back({ HudAction::Redo, 0, 48.0f * s, L"重做", 0, false, false });
        items.push_back({ HudAction::ClearAll, 0, 48.0f * s, L"清空", 0, false, false });

        const wchar_t* paperNames[] = { L"方格", L"横线", L"点阵", L"白纸" };
        items.push_back({ HudAction::TogglePaper, 0, 48.0f * s, paperNames[int(doc.paper)], 0, false, false });
        items.push_back({ HudAction::TogglePressure, 0, 52.0f * s, L"压感", 0, state.pressureEnabled, false });
        items.push_back({ HudAction::ToggleShapeHold, 0, 52.0f * s, L"图形", 0, state.shapeHoldEnabled, false });
        items.push_back({ HudAction::ImportPdf, 0, 68.0f * s, L"导入 PDF", 0, false, false });
        items.push_back({ HudAction::ExportPng, 0, 70.0f * s, L"导出 PNG", 0, false, false });
        items.push_back({ HudAction::ToggleFocus, 0, 48.0f * s, L"专注", 0, false, false });

        // Wrap the floating toolbar rather than losing the rightmost buttons on high DPI.
        float available = W - 16.0f * s - 2 * pad;
        auto fits = [&] {
            float width = 0, bottom = y + bh + 2*pad;
            for (const auto& it : items) {
                if (it.w > available) return false;
                if (width && width + gap + it.w > available) {
                    bottom += bh + gap;
                    width = 0;
                }
                width += (width ? gap : 0) + it.w;
            }
            return bottom + 88*s <= H;
        };
        if (!fits()) {
            std::erase_if(items, [](const Item& it) {
                return !(it.act == HudAction::FileMenu || it.act == HudAction::Classroom || it.act == HudAction::SelectPreset || it.act == HudAction::Undo ||
                         it.act == HudAction::Redo || it.act == HudAction::ToggleFocus ||
                         it.act == HudAction::SelectTool);
            });
        }
        if (!fits()) {
            std::erase_if(items, [](const Item& it) {
                return !(it.act == HudAction::FileMenu || it.act == HudAction::Classroom || it.act == HudAction::SelectPreset || it.act == HudAction::Undo ||
                         (it.act == HudAction::SelectTool && it.param == int(ToolKind::Eraser)));
            });
        }
        while (!items.empty() && !fits()) items.pop_back();
        // Balance partially filled second rows, keeping related actions together.
        float total=-gap;
        for(const auto& item:items)total+=item.w+gap;
        if(total>available && total<1.85f*available){
            float best=available,split=0,cost=total;
            for(size_t i=1;i<items.size();++i){
                split+=items[i-1].w+(i>1?gap:0);
                auto a=items[i].act;
                float right=total-split-gap;
                bool boundary=a==HudAction::SelectTool && items[i-1].act!=a;
                boundary|=a==HudAction::WidthDown || a==HudAction::Undo || a==HudAction::TogglePaper;
                float c=std::abs(split-right)+(boundary?0:120*s);
                if(split<=available && right<=available && c<cost){cost=c;best=split;}
            }
            if(cost<total){
                float first=0;
                for(auto& item:items){
                    if(first>=best){item.newRow=true;break;}
                    first+=item.w+(first?gap:0);
                }
            }
        }
        float lineWidth = 0, maxWidth = 0;
        float top = y + pad;
        for (auto& it : items) {
            if (lineWidth && (it.newRow || lineWidth + gap + it.w > available)) {
                top += bh + gap;
                lineWidth = 0;
            }
            if (lineWidth) lineWidth += gap;
            m_buttons.push_back({
                D2D1::RectF(lineWidth, top, lineWidth + it.w, top + bh),
                it.act, it.param, it.text, it.sw, it.active, it.prim
            });
            lineWidth += it.w;
            maxWidth = std::max(maxWidth, lineWidth);
        }
        float x0 = std::max(8.0f * s, (W - maxWidth - 2 * pad) * 0.5f);
        m_topBarRect = items.empty() ? D2D1::RectF() : D2D1::RectF(x0, y, x0 + maxWidth + 2 * pad, top + bh + pad);
        for(size_t i=0;i<m_buttons.size();){
            size_t end=i+1;
            while(end<m_buttons.size()&&m_buttons[end].rect.top==m_buttons[i].rect.top)++end;
            float offset=std::round(x0+pad+(maxWidth-m_buttons[end-1].rect.right)/2);
            for(;i<end;++i){m_buttons[i].rect.left+=offset;m_buttons[i].rect.right+=offset;}
        }
    } else {
        float bw = 72.0f * s, bh = 32.0f * s;
        if (W < bw+14*s || H < bh+12*s) {
            m_topBarRect = m_zoomBarRect = D2D1::RectF();
            return;
        }
        m_topBarRect = D2D1::RectF(W - bw - 14.0f * s, 12.0f * s, W - 14.0f * s, 12.0f * s + bh);
        m_buttons.push_back({ m_topBarRect, HudAction::ToggleFocus, 0, L"退出专注", 0, false, false });
    }

    // Bottom-right zoom & PDF pager pill (hidden in focus mode)
    if (!state.focusMode) {
        float bh = 30.0f * s, pad = 6.0f * s, gap = 4.0f * s;
        struct ZItem { HudAction act; float w; std::wstring text; };
        std::vector<ZItem> zitems;
        if (!doc.pdfPages.empty()) {
            zitems.push_back({ HudAction::PrevPage, 34.0f * s, L"上页" });
            zitems.push_back({ HudAction::NextPage, 34.0f * s, L"下页" });
        }
        zitems.push_back({ HudAction::ZoomOut, 26.0f * s, L"-" });
        wchar_t zbuf[16];
        std::swprintf(zbuf, 16, L"%d%%", int(std::round(doc.camZ * 100.0f)));
        zitems.push_back({ HudAction::ZoomFit, 52.0f * s, zbuf });
        zitems.push_back({ HudAction::ZoomIn, 26.0f * s, L"+" });

        float zw = pad * 2.0f + gap * float(zitems.size() - 1);
        for (auto& it : zitems) zw += it.w;
        if (zw + 8*s > W) {
            zitems = {{HudAction::ZoomFit, 54*s, zbuf}};
            zw = 2*pad + 54*s;
        }
        if (zw > W || H < bh+2*pad) { m_zoomBarRect = {}; return; }
        float zx0 = std::max(0.f, W - zw - 16.0f * s);
        float zy0 = std::max(0.f, H - bh - pad * 2.0f - 14.0f * s);
        m_zoomBarRect = D2D1::RectF(zx0, zy0, zx0 + zw, zy0 + bh + pad * 2.0f);

        float cx = zx0 + pad;
        for (auto& it : zitems) {
            m_buttons.push_back({ D2D1::RectF(cx, zy0 + pad, cx + it.w, zy0 + pad + bh), it.act, 0, it.text, 0, false, false });
            cx += it.w + gap;
        }
    } else {
        m_zoomBarRect = D2D1::RectF(0, 0, 0, 0);
    }
}

#include "tutorial_render.inl"
#include "shortcut_render.inl"
#include "agent_render.inl"
#include "tool_hint.inl"
#include "side_menu.inl"

void Renderer::DrawHud(const Document& doc, const RenderState& state) {
    // Pointer moves affect hover painting, not button geometry or labels.
    const HudKey key{ m_width, m_height, m_dpiScale, doc.camZ, doc.paper, !doc.pdfPages.empty(),
        state.tool, state.activePreset, state.currentWidth, state.focusMode,
        state.pressureEnabled, state.shapeHoldEnabled, state.lesson?state.lesson->mode:Mode::Write };
    if (m_buttons.empty() || key != m_hudKey) {
        ++m_layoutVersion;
        BuildHudLayout(doc, state);
        m_hudKey = key;
    }
    float s = m_dpiScale;

    bool dark=state.lesson && IsDark(state.lesson->theme,doc);
    auto ink=[&](uint32_t c,float alpha=1.f){m_brush->SetColor(ArgbToD2D(c,alpha));return m_brush.Get();};
    auto surface=[&](D2D1_RECT_F r,float radius){
        if(r.right<=r.left)return;
        for(int n=4;n>=1;--n){
            float delta=n*s;
            m_dc->FillRoundedRectangle(D2D1::RoundedRect({r.left-delta,r.top+2*s-delta,r.right+delta,r.bottom+2*s+delta},
                radius+delta,radius+delta),ink(0xff3d2e73,.028f));
        }
        auto rr=D2D1::RoundedRect(r,radius,radius);
        m_dc->FillRoundedRectangle(rr,ink(dark?0xff29263b:ui::white,.985f));
        m_dc->DrawRoundedRectangle(rr,ink(dark?0xff514a70:ui::line),s);
    };
    surface(m_topBarRect,14*s);surface(m_zoomBarRect,13*s);
    for(size_t i=0;i<m_buttons.size();++i){
        auto& b=m_buttons[i];auto a=b.action;
        bool hot=int(i)==state.hoveredBtn && a!=HudAction::None;
        bool pressed=hot&&int(i)==state.pressedBtn;
        auto tr=b.rect;
        float cy=(tr.top+tr.bottom)/2;
        bool toggle=a==HudAction::TogglePressure||a==HudAction::ToggleShapeHold;
        bool menu=a==HudAction::FileMenu||a==HudAction::Classroom;
        uint32_t fg=dark?0xfff1edff:ui::ink;
        if(a==HudAction::ClearAll)fg=dark?0xffffaba8:ui::danger;
        if(a==HudAction::None)fg=dark?0xffc4bcde:ui::muted;
        if(i&&m_buttons[i-1].rect.top==tr.top && (a==HudAction::WidthDown || a==HudAction::Undo ||
            a==HudAction::TogglePaper || a==HudAction::ImportPdf || (a==HudAction::SelectTool && m_buttons[i-1].action!=a))){
            float dx=tr.left-2*s;
            m_dc->DrawLine({dx,cy-9*s},{dx,cy+9*s},ink(dark?0xff564f6b:ui::line),s);
        }
        auto rr=D2D1::RoundedRect(tr,8*s,8*s);
        if(b.primary){
            m_dc->FillRoundedRectangle(rr,ink(pressed||b.active?ui::pressed:hot?ui::bright:ui::accent));
            fg=ui::white;
            float cx=tr.left+14*s;
            auto star=[&](float x,float y,float size){
                for(float d:{-1.f,1.f}){
                    m_dc->DrawLine({x-size,y},{x,y+d*size},ink(fg),1.3f*s);
                    m_dc->DrawLine({x,y+d*size},{x+size,y},ink(fg),1.3f*s);
                }
            };
            star(cx,cy+s,5*s);star(cx+6*s,cy-5*s,1.7f*s);
            tr.left+=17*s;
        }else if(b.active||hot){
            auto fill=dark?(pressed?0xff594981:b.active?0xff473770:0xff3c3555):
                (pressed?0xffd6c9fa:b.active?ui::soft:ui::hover);
            m_dc->FillRoundedRectangle(rr,ink(fill));
            if(b.active){
                fg=dark?0xffe3d9ff:ui::deep;
                m_dc->DrawRoundedRectangle(rr,ink(dark?0xffbba2ff:ui::outline),1.35f*s);
            }
        }
        if(b.swatch){
            auto dot=D2D1::Ellipse({tr.left+11*s,cy},5*s,5*s);
            m_dc->FillEllipse(dot,ink(BoardColor(b.swatch,dark?state.lesson->theme:0)));
            m_dc->DrawEllipse(dot,ink(0xff29203c,.15f),s);
            tr.left+=14*s;
        }
        if(menu){
            float x=tr.right-11*s;
            m_dc->DrawLine({x-3*s,cy-s},{x,cy+2*s},ink(fg),1.2f*s);
            m_dc->DrawLine({x,cy+2*s},{x+3*s,cy-s},ink(fg),1.2f*s);
            tr.right-=11*s;
        }
        if(toggle&&b.active){
            m_dc->FillEllipse(D2D1::Ellipse({tr.left+9*s,cy},2.6f*s,2.6f*s),ink(fg));
            tr.left+=8*s;
        }
        auto fmt=(tr.bottom-tr.top<=31*s && m_fontSmall)?m_fontSmall.Get():m_fontUi.Get();
        if(fmt)m_dc->DrawText(b.label.c_str(),UINT32(b.label.size()),fmt,tr,ink(fg),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    DrawToolHint(state,dark);

    // Toast notification pill
    if (state.toastAlpha > 0.01f && !state.toastText.empty() && m_fontToast) {
        float tw = std::max(140.0f * s, float(state.toastText.size()) * 16.0f * s + 36.0f * s);
        float th = 36.0f * s;
        float tx = (float(m_width) - tw) * 0.5f;
        float ty = state.focusMode ? 20.0f * s : m_topBarRect.bottom + 12.0f * s;
        if(m_hintRect.right>m_hintRect.left && tx<m_hintRect.right+6*s && tx+tw>m_hintRect.left-6*s &&
           ty<m_hintRect.bottom+6*s && ty+th>m_hintRect.top-6*s)
            ty=m_hintRect.bottom+8*s;
        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(D2D1::RectF(tx, ty, tx + tw, ty + th), 18.0f * s, 18.0f * s);
        m_dc->FillRoundedRectangle(rr,ink(dark?ui::navy:ui::white,.96f*state.toastAlpha));
        m_dc->DrawRoundedRectangle(rr,ink(0xffdbd1f5,state.toastAlpha),s);
        m_dc->DrawText(state.toastText.c_str(),UINT32(state.toastText.size()),m_fontToast.Get(),rr.rect,
                       ink(dark?ui::white:0xff6140a6,state.toastAlpha),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
}

void Renderer::RenderFrame(Document& doc, const RenderState& state) {
    if (!m_d3dDevice) return;
    if (!Ready()) Resize(m_width, m_height, m_dpiScale);
    if (!Ready()) return;

    int theme=state.lesson && IsDark(state.lesson->theme,doc)?state.lesson->theme:0;
    if(theme!=m_theme){m_theme=theme;m_dryDirty=true;}
    bool busy=state.interacting || state.activeStroke || state.draggingSelection ||
              state.isPanning || state.lassoPoly || (state.lesson && (state.lesson->dragging || state.lesson->radial));
    if (m_dryDirty || (m_pdfPending && !busy)) {
        if(!busy)m_pdfIncomplete = !PreparePdfPages(*this,doc,false,&m_pdfPending);
        else if(doc.pdfSource)m_pdfPending=true;
        RebuildDryCache(doc, state);
        m_publicDirty=true;
        if (!Ready()) return;
    }

    if(state.lesson && state.lesson->student) PresentLesson(doc,state);
    // Student-only refresh must never wait on the minimized teacher swap chain.
    if(m_hwnd && IsIconic(m_hwnd))return;
#ifdef LESSON_TEST
    ++teacherComposites;
#endif
    m_dc->SetTarget(m_targetBitmap.Get());
    m_dc->BeginDraw();
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());

    // 1. Blit cached dry layer (1 GPU fullscreen copy!)
    m_dc->DrawBitmap(m_dryBitmap.Get(), D2D1::RectF(0, 0, float(m_width), float(m_height)));

    // 2. Wet pass in world coordinates
    D2D1_MATRIX_3X2_F cam = D2D1::Matrix3x2F::Scale(doc.camZ, doc.camZ) * D2D1::Matrix3x2F::Translation(doc.camX, doc.camY);
    m_dc->SetTransform(cam);

    if(doc.index.extended && (!state.lesson || state.lesson->showPrivate)) {
        D2D1_RECT_F area={-doc.camX/doc.camZ,-doc.camY/doc.camZ,
                          (m_width-doc.camX)/doc.camZ,(m_height-doc.camY)/doc.camZ};
        D2D1_RECT_F moved={area.left-state.dragDx,area.top-state.dragDy,
                           area.right-state.dragDx,area.bottom-state.dragDy};
        doc.Query(area,[&](size_t i,Stroke& stroke,bool visible,bool afterMove){
            if(!stroke.teacher || state.Erased(i))return;
            bool moving=state.draggingSelection && state.selected && state.selected->count(i);
            if(moving?afterMove:visible)
                DrawSingleStroke(m_dc.Get(),stroke,moving?state.dragDx:0,moving?state.dragDy:0);
        },true,state.draggingSelection?&moved:nullptr);
    }
    // Active selection bounding box
    if (state.selected && !state.selected->empty()) {
        D2D1_RECT_F sr = state.selectionBounds;
        if (state.draggingSelection) {
            sr.left += state.dragDx; sr.right += state.dragDx;
            sr.top += state.dragDy; sr.bottom += state.dragDy;
        }
        float pad = 8.0f / doc.camZ;
        D2D1_RECT_F box = D2D1::RectF(sr.left - pad, sr.top - pad, sr.right + pad, sr.bottom + pad);
        m_brush->SetColor(ArgbToD2D(ui::accent, 0.08f));
        m_dc->FillRectangle(box, m_brush.Get());
        m_brush->SetColor(ArgbToD2D(ui::accent, 0.85f));
        m_dc->DrawRectangle(box, m_brush.Get(), 1.5f * m_dpiScale / doc.camZ, m_dashStrokeStyle.Get());
    }

    // Active live wet stroke (O(1) DrawInk!)
    if (state.activeStroke) {
        DrawSingleStroke(m_dc.Get(), *state.activeStroke);
    }

    // Active lasso polygon
    if (state.lassoPoly && state.lassoPoly->size() >= 2) {
        ComPtr<ID2D1PathGeometry> geo;
        if (SUCCEEDED(m_d2dFactory->CreatePathGeometry(&geo))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(geo->Open(&sink))) {
                sink->BeginFigure(D2D1::Point2F((*state.lassoPoly)[0].x, (*state.lassoPoly)[0].y), D2D1_FIGURE_BEGIN_FILLED);
                for (size_t i = 1; i < state.lassoPoly->size(); ++i)
                    sink->AddLine(D2D1::Point2F((*state.lassoPoly)[i].x, (*state.lassoPoly)[i].y));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                m_brush->SetColor(ArgbToD2D(ui::accent, 0.10f));
                m_dc->FillGeometry(geo.Get(), m_brush.Get());
                m_brush->SetColor(ArgbToD2D(ui::accent, 0.90f));
                m_dc->DrawGeometry(geo.Get(), m_brush.Get(), 1.5f * m_dpiScale / doc.camZ, m_dashStrokeStyle.Get());
            }
        }
    }

    // 3. Screen-space cursor nib & floating HUD
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());

    auto cursor=state.Cursor();
    if (cursor==Nib::Laser) {
        m_brush->SetColor(ArgbToD2D(0xffff2848,.95f));
        m_dc->FillEllipse(D2D1::Ellipse({state.hoverX,state.hoverY},4*m_dpiScale,4*m_dpiScale),m_brush.Get());
    } else if(cursor==Nib::Ink || cursor==Nib::Eraser) {
        bool eraser=cursor==Nib::Eraser;
        float r = eraser
            ? (state.eraserWidth * 0.5f * m_dpiScale)
            : std::max(3.5f * m_dpiScale, state.currentWidth * 0.5f * doc.camZ);
        D2D1_ELLIPSE el = D2D1::Ellipse(D2D1::Point2F(state.hoverX, state.hoverY), r, r);
        m_brush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f));
        m_dc->DrawEllipse(el, m_brush.Get(), 2.6f * m_dpiScale);
        m_brush->SetColor(eraser ? D2D1::ColorF(0.30f, 0.28f, 0.38f, 0.9f) : ArgbToD2D(state.currentColor, 0.9f));
        m_dc->DrawEllipse(el, m_brush.Get(), 1.4f * m_dpiScale);
    }

    if(state.lesson) DrawLesson(doc,state,true);
    DrawHud(doc, state);
    if(state.lesson && (state.lesson->radial || state.lesson->AwaitingLift()))DrawSideMenu(*state.lesson);
    if(state.tutorial)DrawTutorial(*state.tutorial,state.keys);
    if(state.editor)DrawShortcuts(*state.editor);
    if(state.proposal)DrawProposal(*state.proposal);

    HRESULT hr = m_dc->EndDraw();
    if (SUCCEEDED(hr)) {
#ifdef LESSON_TEST
        if(onTeacherFrame)onTeacherFrame(*this);
        ++teacherPresents;
#endif
        hr=m_swapChain->Present(1,0);
    }
    if (FAILED(hr)) {
        m_dc->SetTarget(nullptr);
        m_targetBitmap.Reset();
        m_dryDirty = true;
    }
}

int Renderer::HitTestHud(float px, float py) const {
    for (size_t i = m_buttons.size(); i-- > 0;) {
        const auto& r = m_buttons[i].rect;
        if (px >= r.left && px <= r.right && py >= r.top && py <= r.bottom)
            return int(i);
    }
    // Consume clicks in the padding and gaps between buttons too.
    for (const auto& r : { m_topBarRect, m_zoomBarRect }) {
        if (r.right > r.left && px >= r.left && px <= r.right && py >= r.top && py <= r.bottom)
            return int(m_buttons.size());
    }
    return -1;
}

const HudButton* Renderer::GetHudButton(int idx) const {
    if (idx < 0 || idx >= int(m_buttons.size())) return nullptr;
    return &m_buttons[idx];
}

#include "lesson_render.inl"
} // namespace ink
