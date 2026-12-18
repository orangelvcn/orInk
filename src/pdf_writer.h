#pragma once
#include "pdf_io.h"

namespace ink {

// Owned by one worker. Only published strokes, immutable pixels and page layout
// cross threads. The worker reopens the source with its own MTA and D2D device.
struct PdfJob {
    std::wstring path;
    std::shared_ptr<void> lease;
    std::vector<PdfPageItem> pages;
    std::vector<Stroke> strokes;
    explicit PdfJob(const Document& doc);
    std::wstring Run(const std::wstring& dest,const std::shared_ptr<std::atomic_bool>& stop);
};

#ifdef LESSON_TEST
inline void (*onPdfStart)(HANDLE,const std::wstring&,const std::wstring&,const std::wstring&)=nullptr;
inline void (*onNativePage)(size_t)=nullptr;
#endif

// The native writer produces the complete ink layer. With a layout stream,
// leave the source below it transparent for insertion of the original PDF.
void WriteVectorPages(PdfJob&,PdfLoad&,const std::wstring& name,
                      const std::wstring& layout,const std::atomic_bool& stop);
} // namespace ink
