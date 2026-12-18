#pragma once
#include "ink_types.h"
#include "renderer.h"
#include "storage.h"
#include <string>
#include <atomic>
#include <mutex>

namespace ink {

#ifdef LESSON_TEST
inline void (*onPageRaster)(const PdfSource*,D2D1_SIZE_U)=nullptr;
inline void (*onPngStaged)(const std::wstring&)=nullptr;
#endif
struct PdfLoad {
    std::wstring path, error;
    std::shared_ptr<PdfSource> source;
    std::vector<PdfPageItem> pages;
    std::vector<float> widthsInPoints;
};

PdfLoad ReadPdf(const std::wstring& path, const std::shared_ptr<std::atomic_bool>& stop = {});
// Rasterize one unmodified source page for offline PDF export.
bool ReadPagePixels(Renderer&,PdfSource&,const PdfPageItem&,BoardImage&);
void DrawPage(ID2D1DeviceContext2* dc,const PdfPageItem& page);
bool MakeThumbnail(Renderer& r,Document& d,PdfPageItem& page);
// Hold a read-only handle for the lifetime of the vector export.
std::shared_ptr<void> PinPdfSource(const Document& doc);
bool PdfLayoutMatches(const Document& doc, const PdfLoad& result);
bool AttachPdf(Renderer& renderer, Document& doc, PdfLoad result, std::wstring& error, bool resetLayout=false);
bool PreparePdfPages(Renderer& renderer, Document& doc, bool prefetch = false, bool* pending = nullptr);
// Synchronous helper for tools. The interactive window loads PDF links in the background.
bool LoadDocumentBinary(Renderer& renderer, Document& doc, const std::wstring& filePath);
bool ImportPdfToDocument(Renderer& renderer, Document& doc, const std::wstring& pdfPath, std::wstring& errMsg);

// Export full document bounds (paper + PDF pages + strokes) to a crisp PNG file via WIC
struct PngOptions {
    float scale = 2;
    int page = -1;
    const std::unordered_set<size_t>* selection = nullptr;
    bool exclusive = false;
    const std::vector<size_t>* pageStrokes = nullptr;
    const std::atomic_bool* stop = nullptr;
    bool transparent=false, white=false;
    int theme=0;
    std::mutex* publish=nullptr; // Only held while writing/renaming a batch file.
    std::optional<D2D1_RECT_F> region;
    std::vector<Stroke>* overlay=nullptr;
    const D2D1_RECT_F* zones=nullptr;
};
bool CaptureQuestionPng(Renderer&,Document&,D2D1_RECT_F,std::vector<unsigned char>&,std::wstring&,bool viewport=false,int theme=0,std::vector<Stroke>* overlay=nullptr,const D2D1_RECT_F* zones=nullptr);
bool ExportDocumentToPng(Renderer& renderer, Document& doc, const std::wstring& pngPath, std::wstring& errMsg,
                         PngOptions options = {});

// Standard Win32 Open/Save dialogs
std::wstring OpenPdfDialog(HWND owner);
size_t BatchConflict(const std::wstring& path,size_t pages);
std::wstring SavePngDialog(HWND owner,size_t batchPages=0);

} // namespace ink
