#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <winrt/base.h>
#include <algorithm>
#include <chrono>
#include <limits>
#include <future>
#include <thread>
#include <utility>
#include <atomic>
#include <cmath>
#include <string>
#include <unordered_set>
#include <vector>

#include "ink_types.h"
#include "ink_engine.h"
#include "renderer.h"
#include "pdf_io.h"
#include "ai_panel.h"
#include "ai_client.h"

namespace ink {

constexpr UINT_PTR kTimerShapeHold = 1;
constexpr UINT_PTR kTimerAutoSave  = 2;
constexpr UINT_PTR kTimerRenderRetry = 5;
constexpr UINT_PTR kTimerPdf = 6;
constexpr UINT_PTR kTimerPrefetch = 7;
constexpr UINT_PTR kTimerPdfRetry = 8;
constexpr UINT_PTR kTimerSaveComplete = 9;
constexpr UINT_PTR kTimerBatch = 10;
constexpr UINT_PTR kTimerSideMenu = 11;
constexpr UINT_PTR kTimerSideGuard = 14;
constexpr UINT_PTR kTimerWriter=15,kTimerPlay=16;
constexpr UINT_PTR kTimerCheckpoint = 4;
constexpr UINT_PTR kTimerToast     = 3;

inline double NowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

inline std::wstring GetExeDir() {
    wchar_t path[32768]{};
    GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    std::wstring s(path);
    auto pos = s.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"." : s.substr(0, pos);
}

inline Pt PointerToClientFloat(HWND hwnd, const POINTER_INFO& pi) {
    RECT devRect{}, dispRect{};
    if (pi.sourceDevice && GetPointerDeviceRects(pi.sourceDevice, &devRect, &dispRect) &&
        devRect.right > devRect.left && devRect.bottom > devRect.top) {
        double sx = double(dispRect.left) +
            double(pi.ptHimetricLocation.x - devRect.left) * double(dispRect.right - dispRect.left) / double(devRect.right - devRect.left);
        double sy = double(dispRect.top) +
            double(pi.ptHimetricLocation.y - devRect.top) * double(dispRect.bottom - dispRect.top) / double(devRect.bottom - devRect.top);
        // Some tablet drivers report a stale HIMETRIC rectangle after remapping a monitor.
        // Accept subpixel precision only when it describes the same on-screen point.
        if(std::abs(sx-pi.ptPixelLocation.x)<=2 && std::abs(sy-pi.ptPixelLocation.y)<=2){
            POINT origin{};
            ClientToScreen(hwnd,&origin);
            return {float(sx-origin.x),float(sy-origin.y)};
        }
    }
    POINT pt = pi.ptPixelLocation;
    ScreenToClient(hwnd, &pt);
    return { float(pt.x), float(pt.y) };
}

class InkApp : private Commands {
public:
    bool Init(HINSTANCE hInst, int show = SW_SHOW);
    int Run();

private:
    friend struct InkRegression;
    enum class FileAction { New, Open, SaveAs, Recover, LastSaved };
    KeyMap m_keys;
    bool m_altCommand=false;
    ShortcutEditor m_editor;
    void OpenShortcuts();
    void LoadShortcuts();
    void SyncShortcuts();
    PenDefaults m_defaults;
    bool SavePreferences(KeyMap keys,PenDefaults defaults);
    void ApplyPenDefaults(const PenDefaults& patch);
    AgentPreview m_proposal;
    bool m_agentEnabled=false,m_agentBusy=false;
    PlayState m_play;
    float m_playSpeed=1;
    void StartReplay(bool lastOnly=true);
    bool m_pauseSteps=false;
    void ReplayStep(bool forward,bool group);
    void ReplayTick();
    void StopReplay();
    uint64_t m_agentRun=0,m_viewSerial=0;
    AgentView m_view;
    std::wstring m_viewId,m_task,m_progress;
    std::shared_ptr<ai::Job> m_writer;
    ai::Settings m_writerSettings;
    int m_round=0,m_retries=0;
    bool m_autoPlay=false;
    std::optional<D2D1_RECT_F> m_allowed;
    void PickWriterArea(D2D1_RECT_F box);
    bool AgentAvailable() const;
    AgentView ViewNow() const;
    std::wstring BoardOperation(const std::wstring& json,std::vector<unsigned char>& png,bool local);
    LRESULT ExchangeAgent(const COPYDATASTRUCT& data);
    void StartWriter(std::wstring task,UINT options=0);
    void WriterTick();
    void StopWriter(const std::wstring& reason);
    void UndoRun();
    LRESULT ReceiveAgent(const COPYDATASTRUCT* data);
    std::wstring PreviewAgent(const std::wstring& json,bool external);
    void AgentAction(int id);
    void ShortcutAction(int id);
    void EditorKey(UINT vk,UINT mods);

    // app_window.cpp
    bool ShouldRender(bool minimized) const;
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    Pt ScreenToWorld(float sx, float sy) const;
    void RequestRender();
    void ShowToast(const std::wstring& text);
    void RenderNow();

    // app_documents.cpp
    void UpdateTitle();
    void RestorePdfLink();
    bool RestoreAtStartup(const std::wstring& directory = GetExeDir());
    void SaveFailed();
    void MarkSaved();
    void CompleteSave(bool wait);
    void NotifyBackup();
    void RememberRecovery(const std::wstring& dest);
    bool ProtectRecovery();
    void BeginAutoSave();
    bool FlushDocument();
    void SwitchDocument(FileAction action);
    void SwitchToFile(FileAction action, std::wstring path);
    void ScheduleAutoSave();

    // app_classroom.cpp
    static LRESULT CALLBACK StudentProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp);
    void ToggleProject(bool visible=true);
    bool Thumbs(int start);
    void ClassMenu();
    void DoCommand(int id);
    void RefreshLesson();
    bool BarrelPressed(const POINTER_PEN_INFO& pen);
    void StartRadial(Pt p);
    void ClearSideGuard();
    void GuardSwipeEnd();
    bool InSwipeGuard(Pt p);
    bool GuardTipDown(Pt p);
    void CaptureQuestion(D2D1_RECT_F box);
    bool StartLesson(Pt p);
    bool MoveLesson(Pt p);
    bool EndLesson(bool cancelled);
    bool LessonKey(WPARAM key,bool ctrl,bool shift,bool repeat,bool alt=false);

    // app_edits.cpp
    bool Edit(std::vector<size_t> remove,std::vector<Stroke> add,std::vector<size_t> where={},
              std::optional<std::vector<PdfPageItem>> pages={},bool select=false);
    void LayoutChanged();
    void AddGroup(std::vector<Stroke> group,bool select=false);
    void AddLineGroup(Stroke a);
    void ChangeSelection(float factor,float angle,bool toggle=false);
    void Paste(bool imageOnly);
    void InsertPlot();
    bool InsertBoardImage(std::shared_ptr<const BoardImage> im);
    void SliceInk();
    std::wstring CheckEdit(const std::vector<size_t>&,const std::vector<Stroke>&);
    void SpaceAt(float y,float height,bool blank,bool publicOnly=false);

    // app_tools.cpp
    void SelectPreset(int idx);
    void SelectTool(ToolKind t);
    bool UseEraserWidth() const;
    void AdjustWidth(float delta);
    void ClearSelection();
    void UpdateSelectionBounds();
    void RecolorSelection(uint32_t newColor);
    void DeleteSelection();
    void Undo();
    void Redo();
    void ClearAllStrokes();
    void ShowFileMenu();
    void ExecuteHudButton(const HudButton& b);

    // app_pages.cpp
    void ZoomAt(float factor, float sx, float sy);
    void FitToContent();
    int CurrentPage() const;
    void AlignPage(size_t index);
    void JumpPdfPage(int delta);
    void CancelImport();
    bool HasPageEdits() const;
    void DoImportPdf(const std::wstring& path,bool automatic=false);
    void CompleteImport();

    // app_export.cpp
    void ExportPdf();
    void BeginBatch(const std::wstring& stem,float scale);
    void StopExports();
    void CompleteBatch();
    void DoExportPng(bool options = false);

    // app_input.cpp
    void ArmHoldTimer(float sx, float sy);
    void EraseAtWorld(float wx, float wy);
    void BeginInput(float sx, float sy, bool isPen, float pressure, bool forceErase, bool forcePan, double tsMs);
    void ContinueInput(float sx, float sy, float pressure, double tsMs, bool final = false);
    bool HasGesture() const;
    static bool PenIsEraser(const POINTER_PEN_INFO& pen);
    static float PenPressure(const POINTER_PEN_INFO& pen);
    static double PenTime(const POINTER_PEN_INFO& pen);
    void ProcessPenSample(const POINTER_PEN_INFO& pen, bool final);
    void ReverseEraseBatch();
    void FinishGesture(bool cancel = false, bool lifted = false);
    void EndInput();

    // app_messages.cpp
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    void OpenTutorial(bool firstRun=false);
    void TourAction(int action);
    bool TourMessage(UINT,WPARAM,LPARAM);
    Tutorial m_tour;
    ai::Panel m_ai;
    Lesson lesson;
    bool m_blockBarrel=false,m_penRadial=false,m_barrelHeld=false;
    HWND m_hwnd = nullptr;
    Renderer m_renderer;
    Document m_doc;
    std::future<PdfLoad> m_pdfTask;
    std::shared_ptr<std::mutex> m_publish=std::make_shared<std::mutex>();
    std::jthread m_pdfWriter;
    std::future<std::wstring> m_exportTask;
    std::shared_ptr<std::atomic_bool> m_exportStop;
    bool m_autoLink=false,m_confirmedPageReset=false;
    std::shared_ptr<std::atomic_bool> m_pdfStop;
    DocumentLock m_lock;
    std::future<bool> m_saveTask;
    uint64_t m_revision = 0, m_savedRevision = 0;
    double m_retryAt = 0;
    std::wstring m_autosavePath, m_protectedSource, m_recoveryCopy;
    bool m_choosingRecovery = false;

    ToolKind m_tool = ToolKind::Pen;
    int m_activePreset = 0, m_lastPen = 0;
    float m_presetWidths[4] = { kPresets[0].width, kPresets[1].width, kPresets[2].width, kPresets[3].width };
    float m_eraserWidth = 28.0f;
    Pt m_eraseFrom{};
    uint32_t m_currentColor = kPresets[0].argb;
    float m_currentWidth = kPresets[0].width;

    size_t m_alignedPage = SIZE_MAX;
    float m_alignedY = 0, m_alignedZoom = 0;
    bool m_focusMode = false;
    bool m_pressureEnabled = true;
    bool m_shapeHoldEnabled = true;
    bool m_spaceDown = false;
    bool m_needRender = true;

    UINT32 m_activePointerId = 0;
    UINT m_mouseButton = 0;
    std::vector<POINTER_PEN_INFO> m_penHistory;
    bool m_hudCaptured = false;
    int m_pressedBtn = -1, m_pressedParam=0;
    uint64_t m_pressedLayout=0;
    HudAction m_pressedAction=HudAction::None;
    bool m_rejected=false;
    std::optional<POINT> m_menuAnchor;
    bool m_isPanning = false;
    Pt m_panOrigin{};
    float m_panStartX = 0.0f, m_panStartY = 0.0f;

    bool m_hoverVisible = false, m_mouseTracked = false;
    float m_hoverX = 0.0f, m_hoverY = 0.0f;
    int m_hoveredBtn = -1;

    std::optional<StrokeInput> m_input;
    size_t m_sampleLimit = kMaxPoints;
    Pt m_holdAnchor{};

    bool m_isErasing = false;
    bool m_hoverEraser = false;
    UndoEntry m_eraseBatch;
    std::vector<unsigned char> m_eraseMask;

    bool m_lassoActive = false;
    std::vector<Pt> m_lassoPoly;
    std::unordered_set<size_t> m_selected;
    D2D1_RECT_F m_selectionBounds{};
    bool m_draggingSel = false;
    Pt m_dragStartWorld{};
    float m_dragDx = 0.0f, m_dragDy = 0.0f;

    std::wstring m_toastText;
    double m_toastUntilMs = 0.0;
};

} // namespace ink
