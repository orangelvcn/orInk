#pragma once
#include "classroom.h"
#include "agent.h"
#include <d3d11.h>
#include <dxgi1_3.h>
#include <dcomp.h>
#include <dwrite.h>
#include <unordered_set>
#include <string_view>
#include <array>

namespace ink {

enum class HudAction {
    None = 0,
    SelectPreset,
    SelectTool,
    WidthDown,
    WidthUp,
    Undo,
    Redo,
    ClearAll,
    TogglePaper,
    TogglePressure,
    ToggleShapeHold,
    ImportPdf,
    ExportPng,
    ToggleFocus,
    ZoomOut,
    ZoomFit,
    ZoomIn,
    PrevPage,
    NextPage,
    FileMenu, Classroom, AiHelp,
};

struct HudButton {
    D2D1_RECT_F rect{};
    HudAction action = HudAction::None;
    int param = 0;
    std::wstring label;
    uint32_t swatch = 0;
    bool active = false;
    bool primary = false;
};

// Views refer to static labels, so pointer updates require no string allocation.
struct ToolHint {
    std::wstring_view name,key,detail;
    std::wstring_view actionKey=L"B",action=L"返回普通笔";
    uint32_t swatch=0;
};
enum class Nib {None,Ink,Eraser,Laser};
struct RenderState {
    Lesson* lesson=nullptr;
    const Tutorial* tutorial=nullptr;
    const KeyMap* keys=nullptr;
    const ShortcutEditor* editor=nullptr;
    const AgentPreview* proposal=nullptr;
    ToolKind tool = ToolKind::Pen;
    int activePreset = 0;
    float currentWidth = 3.6f;
    float eraserWidth = 28.0f;
    uint32_t currentColor = 0xFF1E1E2Eu;
    bool interacting = false;
    bool focusMode = false;
    bool pressureEnabled = true;
    bool shapeHoldEnabled = true;

    Stroke* activeStroke = nullptr;
    bool isErasing = false;
    const std::vector<unsigned char>* eraseMask=nullptr;
    bool Erased(size_t i)const{return eraseMask && i<eraseMask->size() && (*eraseMask)[i];}
    bool isPanning = false;
    bool invertedPen = false;
    bool spaceHeld = false;
    ToolHint CurrentHint() const;
    bool hoverVisible = false;
    float hoverX = 0.0f;
    float hoverY = 0.0f;

    const std::vector<Pt>* lassoPoly = nullptr;
    const std::unordered_set<size_t>* selected = nullptr;
    bool draggingSelection = false;
    float dragDx = 0.0f;
    float dragDy = 0.0f;
    D2D1_RECT_F selectionBounds{};

    std::wstring toastText;
    float toastAlpha = 0.0f;

    int hoveredBtn = -1, pressedBtn = -1;
    Nib Cursor() const {
        if(!hoverVisible || activeStroke || isPanning || hoveredBtn>=0 || (lesson && lesson->radial))return Nib::None;
        if(isErasing)return Nib::Eraser;
        auto mode=lesson?lesson->mode:Mode::Write;
        if(mode==Mode::Laser)return Nib::Laser;
        if(mode==Mode::Line)return Nib::Ink;
        if(mode==Mode::Cut)return Nib::Eraser;
        if(mode!=Mode::Write)return Nib::None;
        if(tool==ToolKind::Eraser)return Nib::Eraser;
        return tool==ToolKind::Pen || tool==ToolKind::Highlighter?Nib::Ink:Nib::None;
    }
};

class Renderer {
public:
    ~Renderer() { if (m_frameWaitable) CloseHandle(m_frameWaitable); }
    HANDLE FrameReady() const { return Ready() && !DeviceLost() ? m_frameWaitable : nullptr; }
    uint64_t LayoutVersion() const { return m_layoutVersion; }
    bool Init(HWND hwnd, UINT width, UINT height, float dpiScale);
    void Resize(UINT width, UINT height, float dpiScale);
    bool Ready() const { return m_d3dDevice && m_dc && m_targetBitmap && m_dryBitmap; }
    bool PdfPending() const { return m_pdfPending; }
    bool PdfIncomplete() const { return m_pdfIncomplete; }
    bool DeviceLost() const { return !m_d3dDevice || FAILED(m_d3dDevice->GetDeviceRemovedReason()); }
    bool RestoreDevice(Document& doc);
    void MarkDryDirty() { m_dryDirty = true; }

    std::shared_ptr<BoardImage> MakeCard(const std::wstring&,const std::wstring&,bool);
    void Disconnect();
    void CommitStrokeToDry(const Document& doc, Stroke& stroke);
    void RenderFrame(Document& doc, const RenderState& state);

    int HitTestHud(float px, float py) const;
    bool NearHint(float x,float y) const {
        const float pad=12*m_dpiScale;
        auto r=m_hintRect;
        return r.right>r.left && x>=r.left-pad && x<=r.right+pad && y>=r.top-pad && y<=r.bottom+pad;
    }
    std::optional<D2D1_RECT_F> ThumbnailPanel(const Lesson& l) const {
        float s=m_dpiScale,y=ToolbarBottom()+10*s;
        if(l.thumbStart<0 || l.thumbs.empty() || y+154*s>m_height-64*s)return {};
        return D2D1::RectF(8*s,y,172*s,m_height-64*s);
    }
    // -1 is outside. A row beyond the last thumbnail consumes the click as padding.
    int ThumbnailAt(const Lesson& l,Pt p) const {
        auto panel=ThumbnailPanel(l);
        if(!panel || !Contains(*panel,p))return -1;
        return int((p.y-panel->top)/(154*m_dpiScale));
    }
    const HudButton* GetHudButton(int idx) const;

    ID3D11Device* D3DDevice() const { return m_d3dDevice.Get(); }
    IDXGIDevice* DxgiDevice() const { return m_dxgiDevice.Get(); }
    ID2D1Factory3* D2DFactory() const { return m_d2dFactory.Get(); }
    ID2D1Device2* D2DDevice() const { return m_d2dDevice.Get(); }
    ID2D1DeviceContext2* DC() const { return m_dc.Get(); }
    ID2D1InkStyle* RoundInkStyle() const { return m_inkStyle.Get(); }
    ID2D1StrokeStyle1* SharpStrokeStyle() const { return m_sharpStrokeStyle.Get(); }
    float ToolbarBottom() const { return m_topBarRect.bottom; }
    UINT Width() const { return m_width; }
    UINT Height() const { return m_height; }
    float DpiScale() const { return m_dpiScale; }

    // Shared drawing routine also reused by PNG export!
    bool DrawPaperBackground(ID2D1DeviceContext2* dc, PaperKind paper, float wx0, float wy0, float wx1, float wy1, float camZ);
    bool DrawSingleStroke(ID2D1DeviceContext2* dc, Stroke& s, float offsetX = 0.0f, float offsetY = 0.0f,int theme=0);

private:
    friend struct RendererProbe;
    bool BindWindow(HWND hwnd);
    bool CreateWindowSizeResources();
    void RebuildDryCache(Document& doc, const RenderState& state);
    void BuildHudLayout(const Document& doc, const RenderState& state);
    void DrawLesson(Document&,const RenderState&,bool teacher);
    void PresentLesson(Document&,const RenderState&);
    void DrawTutorial(const Tutorial&,const KeyMap*);
    void DrawShortcuts(const ShortcutEditor&);
    void DrawProposal(const AgentPreview&);
    void DrawToolHint(const RenderState&,bool dark);
    void DrawSideMenu(const Lesson&);
    void DrawHud(const Document& doc, const RenderState& state);

    int m_theme=0;
    ComPtr<IDXGISwapChain1> m_studentSwap;
    ComPtr<ID2D1Bitmap1> m_studentTarget,m_publicFrame;
    BoardImage m_frozenFrame;
    void CacheFrozenFrame();
    void ResetStudentDevice();
#ifdef LESSON_TEST
    unsigned teacherComposites=0,teacherPresents=0;
    void (*onTeacherFrame)(Renderer&)=nullptr;
    void (*onFrozenFrame)(Renderer&)=nullptr;
    void (*onPublicFrame)(Renderer&)=nullptr;
#endif
    HWND m_hwnd = nullptr;
    UINT m_width = 1;
    UINT m_height = 1;
    float m_dpiScale = 1.0f;
    bool m_dryDirty = true;
    bool m_publicDirty=true;
    std::array<float,10> m_publicOverlay{};
    std::vector<D2D1_RECT_F> m_publicCovers;
    bool m_pdfIncomplete = false, m_pdfPending = false;

    ComPtr<ID3D11Device> m_d3dDevice;
    ComPtr<IDXGIDevice> m_dxgiDevice;
    ComPtr<IDXGISwapChain1> m_swapChain;
    ComPtr<IDXGISwapChain2> m_swapChain2;
    HANDLE m_frameWaitable = nullptr;

    ComPtr<IDCompositionDevice> m_compDevice;
    ComPtr<IDCompositionTarget> m_compTarget;
    ComPtr<IDCompositionVisual> m_compVisual;

    ComPtr<ID2D1Factory3> m_d2dFactory;
    ComPtr<ID2D1Device2> m_d2dDevice;
    ComPtr<ID2D1DeviceContext2> m_dc;
    ComPtr<ID2D1Bitmap1> m_targetBitmap;
    ComPtr<ID2D1Bitmap1> m_dryBitmap;

    ComPtr<ID2D1InkStyle> m_inkStyle;
    ComPtr<ID2D1StrokeStyle1> m_sharpStrokeStyle;
    ComPtr<ID2D1StrokeStyle1> m_dashStrokeStyle;
    ComPtr<ID2D1SolidColorBrush> m_brush;

    ComPtr<IDWriteFactory> m_dwrite;
    ComPtr<IDWriteTextFormat> m_fontUi;
    ComPtr<IDWriteTextFormat> m_fontSmall;
    ComPtr<IDWriteTextFormat> m_fontToast;

    struct HudKey {
        UINT width, height;
        float dpiScale, zoom;
        PaperKind paper;
        bool hasPages;
        ToolKind tool;
        int preset;
        float brushWidth;
        bool focus, pressure, shapeHold;
        Mode mode;
        bool operator==(const HudKey&) const = default;
    };
    HudKey m_hudKey{};
    uint64_t m_layoutVersion = 0, m_dryBuilds = 0;
    std::vector<HudButton> m_buttons;
    D2D1_RECT_F m_hintRect{};
    D2D1_RECT_F m_topBarRect{};
    D2D1_RECT_F m_zoomBarRect{};
};

} // namespace ink
