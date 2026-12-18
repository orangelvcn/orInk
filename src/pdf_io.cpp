#include "pdf_io.h"
#include "ink_engine.h"
#include <commdlg.h>
#include <shcore.h>
#pragma comment(lib, "shcore.lib")
#include <wincodec.h>
#include <windows.data.pdf.interop.h>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Data.Pdf.h>
#include <fstream>
#include <cmath>
#include <chrono>

namespace ink {

struct PdfSource {
    winrt::Windows::Data::Pdf::PdfDocument pdf{nullptr};
    BY_HANDLE_FILE_INFORMATION info{};
    bool identified=false;
};

namespace {
template<class Op>
auto AwaitPdf(const Op& op,const std::shared_ptr<std::atomic_bool>& stop) {
    if (!stop) return op.get();
    // The worker has its own MTA. Polling keeps even a stalled WinRT operation cancellable.
    while (op.Status()==winrt::Windows::Foundation::AsyncStatus::Started) {
        if (*stop) {
            op.Cancel();
            throw winrt::hresult_canceled();
        }
        Sleep(5);
    }
    return op.GetResults();
}
}

std::shared_ptr<void> PinPdfSource(const Document& doc) {
    if(!doc.pdfSource || !doc.pdfSource->identified) return {};
    HANDLE h=CreateFileW(NativePath(doc.pdfPath).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if(h==INVALID_HANDLE_VALUE)return {};
    std::shared_ptr<void> lease(h,[](void* p){CloseHandle(p);});
    BY_HANDLE_FILE_INFORMATION v{};auto& ref=doc.pdfSource->info;
    if(!GetFileInformationByHandle(h,&v) || v.dwVolumeSerialNumber!=ref.dwVolumeSerialNumber ||
       v.nFileIndexHigh!=ref.nFileIndexHigh || v.nFileIndexLow!=ref.nFileIndexLow ||
       v.nFileSizeHigh!=ref.nFileSizeHigh || v.nFileSizeLow!=ref.nFileSizeLow ||
       CompareFileTime(&v.ftLastWriteTime,&ref.ftLastWriteTime)!=0) return {};
    return lease;
}

PdfLoad ReadPdf(const std::wstring& path, const std::shared_ptr<std::atomic_bool>& stop) {
    PdfLoad result;
    try {
        if (stop && *stop) return {};
        auto source = std::make_shared<PdfSource>();
        HANDLE identity=CreateFileW(NativePath(path).c_str(),FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
        if(identity!=INVALID_HANDLE_VALUE){
            source->identified=GetFileInformationByHandle(identity,&source->info)!=FALSE;
            CloseHandle(identity);
        }
        if (path.size()>=MAX_PATH || path.starts_with(L"\\\\?\\")) {
            // Avoid a second path lookup by the PDF component, which can truncate long names.
            using winrt::Windows::Storage::Streams::IRandomAccessStream;
            IRandomAccessStream stream{nullptr};
            winrt::check_hresult(CreateRandomAccessStreamOnFile(NativePath(path).c_str(),
                static_cast<DWORD>(winrt::Windows::Storage::FileAccessMode::Read),
                winrt::guid_of<IRandomAccessStream>(),winrt::put_abi(stream)));
            if (stop && *stop) return {};
            source->pdf=AwaitPdf(winrt::Windows::Data::Pdf::PdfDocument::LoadFromStreamAsync(stream),stop);
        } else {
            auto file=AwaitPdf(winrt::Windows::Storage::StorageFile::GetFileFromPathAsync(path),stop);
            if (stop && *stop) return {};
            source->pdf=AwaitPdf(winrt::Windows::Data::Pdf::PdfDocument::LoadFromFileAsync(file),stop);
        }
        auto count = source->pdf.PageCount();
        if (!count) { result.error = L"PDF 无有效页面"; return result; }
        result.pages.reserve(count);
        result.widthsInPoints.reserve(count);
        float y = 40;
        for (UINT32 i=0; i<count; ++i) {
            if (stop && *stop) return {};
            auto page = source->pdf.GetPage(i);
            auto size = page.Size();
            page.Close();
            PdfPageItem item;
            item.x = -550;
            item.y = y;
            item.w = 1100;
            item.h = item.w * size.Height / std::max(size.Width,1.f);
            item.pageIndex = int(i);
            if (!std::isfinite(item.h) || item.h <= 0) { result.error = L"页面尺寸无效"; return result; }
            y += item.h + 44;
            result.widthsInPoints.push_back(size.Width*.75f);
            result.pages.push_back(std::move(item));
        }
        result.path = path;
        result.source = std::move(source);
    } catch (const winrt::hresult_error& e) {
        result.error = path.size()>=MAX_PATH && (e.code().value==HRESULT_FROM_WIN32(ERROR_FILENAME_EXCED_RANGE) ||
            e.code().value==HRESULT_FROM_WIN32(ERROR_BAD_PATHNAME))
            ? L"系统不支持此长度的 PDF 路径，请将 PDF 移到较短路径" : e.message().c_str();
    } catch (...) {
        result.error = L"无法读取 PDF";
    }
    return result;
}

namespace {
constexpr uint64_t kPageBudget = 96ull * 1024 * 1024;
uint64_t Bytes(D2D1_SIZE_U size) { return uint64_t(size.width)*size.height*4; }

D2D1_SIZE_U PageSize(const PdfPageItem& pg, float scale) {
    scale = std::min({scale, 3200/pg.w, 4500/pg.OriginalHeight()});
    return D2D1::SizeU(std::max(1u,UINT(std::round(pg.w*scale))),
                        std::max(1u,UINT(std::round(pg.OriginalHeight()*scale))));
}

bool Raster(Renderer& renderer, PdfSource& source, PdfPageItem& pg, D2D1_SIZE_U size) try {
    if (!renderer.DxgiDevice() || !renderer.D2DDevice() || renderer.DeviceLost()) return false;
    ComPtr<IPdfRendererNative> native;
    ComPtr<ID2D1DeviceContext> dc;
    if (FAILED(PdfCreateRenderer(renderer.DxgiDevice(), &native)) ||
        FAILED(renderer.D2DDevice()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&dc))) return false;
    auto page = source.pdf.GetPage(pg.pageIndex);
    auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    ComPtr<ID2D1Bitmap1> target;
    if (FAILED(dc->CreateBitmap(size,nullptr,0,&props,&target))) return false;
    dc->SetTarget(target.Get());
    dc->BeginDraw();
    dc->Clear(D2D1::ColorF(1,1,1,1));
    auto params = PdfRenderParams(D2D1::RectF(),size.width,size.height,D2D1::ColorF(1,1,1,1),TRUE);
    HRESULT hr = native->RenderPageToDeviceContext(winrt::get_unknown(page),dc.Get(),&params);
    HRESULT end = dc->EndDraw();
    dc->SetTarget(nullptr);
    page.Close();
    if (FAILED(hr) || FAILED(end)) return false;
#ifdef LESSON_TEST
    if(onPageRaster)onPageRaster(&source,size);
#endif
    pg.bitmap = std::move(target);
    return true;
} catch (...) { return false; }
}

bool ReadPagePixels(Renderer& r,PdfSource& source,const PdfPageItem& item,BoardImage& out) {
    auto page=item;
    auto size=PageSize(page,2.5f);
    if(!Raster(r,source,page,size))return false;
    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        page.bitmap->GetPixelFormat());
    ComPtr<ID2D1Bitmap1> cpu;
    if(FAILED(r.DC()->CreateBitmap(size,nullptr,0,&props,&cpu)) ||
       FAILED(cpu->CopyFromBitmap(nullptr,page.bitmap.Get(),nullptr)))return false;
    out.w=size.width;out.h=size.height;
    out.pixels.resize(size_t(out.w)*out.h*4);
    D2D1_MAPPED_RECT map{};
    if(FAILED(cpu->Map(D2D1_MAP_OPTIONS_READ,&map)))return false;
    for(UINT y=0;y<out.h;++y)
        memcpy(out.pixels.data()+size_t(y)*out.w*4,map.bits+size_t(y)*map.pitch,out.w*4);
    cpu->Unmap();
    return true;
}

void DrawPage(ID2D1DeviceContext2* dc,const PdfPageItem& pg) {
    if(!pg.bitmap || pg.pageIndex<0) return;
    auto sz=pg.bitmap->GetSize();
    float top=0,y=pg.y,original=pg.OriginalHeight();
    auto band=[&](float end) {
        if(end>top) dc->DrawBitmap(pg.bitmap.Get(),D2D1::RectF(pg.x,y,pg.x+pg.w,y+end-top),
            1.f,D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC,
            D2D1::RectF(0,sz.height*top/original,sz.width,sz.height*end/original));
        y+=end-top;top=end;
    };
    for(auto g:pg.gaps) { band(g.y); y+=g.height; }
    band(original);
}
bool MakeThumbnail(Renderer& r,Document& d,PdfPageItem& page) {
    return page.pageIndex<0 || (d.pdfSource && Raster(r,*d.pdfSource,page,PageSize(page,.18f)));
}
bool PdfLayoutMatches(const Document& doc, const PdfLoad& result) {
    if(doc.layout.empty())return true;
    size_t used=0;
    for(auto& item:doc.layout) if(item.pageIndex>=0) {
        if(used>=result.pages.size() || item.pageIndex!=int(used) ||
           std::abs(item.w-result.pages[used].w)>1.f ||
           std::abs(item.OriginalHeight()-result.pages[used].h)>1.f) return false;
        ++used;
    }
    return used==result.pages.size();
}
bool AttachPdf(Renderer& renderer, Document& doc, PdfLoad result, std::wstring& error, bool resetLayout) {
    if (!result.source || result.pages.empty()) {
        error = result.error.empty() ? L"未能打开 PDF" : result.error;
        return false;
    }
    auto& pg = result.pages.front();
    if (!Raster(renderer,*result.source,pg,PageSize(pg,1.8f))) {
        error = L"首页渲染失败，已保留原画布";
        return false;
    }
    if(!resetLayout && !doc.layout.empty() && (doc.pdfPages.empty() || result.path==doc.pdfPath)) {
        if(!PdfLayoutMatches(doc,result)){error=L"讲义与保存的布局不匹配";return false;}
        result.pages=doc.layout;
    } else doc.layout.clear();
    doc.pdfPath = std::move(result.path);
    doc.pdfSource = std::move(result.source);
    doc.pdfPages = std::move(result.pages);
    return true;
}

bool ImportPdfToDocument(Renderer& renderer, Document& doc, const std::wstring& path, std::wstring& error) {
    return AttachPdf(renderer, doc, ReadPdf(path), error);
}

bool LoadDocumentBinary(Renderer& renderer, Document& doc, const std::wstring& filePath) {
    if (!ReadDocumentBinary(doc, filePath)) return false;
    if (!doc.pdfPath.empty() && GetFileAttributesW(NativePath(doc.pdfPath).c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::wstring err;
        ImportPdfToDocument(renderer, doc, doc.pdfPath, err);
    }
    return true;
}

// Keep only the visible range and its immediate neighbours. At overview zoom
// choose smaller textures so the combined page pixels stay within budget.
bool PreparePdfPages(Renderer& renderer, Document& doc, bool prefetch, bool* pending) {
    if (pending) *pending=false;
    if (!doc.pdfSource || doc.pdfPages.empty()) return true;
    auto& pages = doc.pdfPages;
    float top = -doc.camY/doc.camZ, bottom = (renderer.Height()-doc.camY)/doc.camZ;
    size_t first=std::lower_bound(pages.begin(),pages.end(),top,
        [](const PdfPageItem& p,float y){return p.y+p.h<y;})-pages.begin();
    size_t last=std::upper_bound(pages.begin()+first,pages.end(),bottom,
        [](float y,const PdfPageItem& p){return y<p.y;})-pages.begin();
    size_t lo=first ? first-1 : 0, hi=std::min(last+1,pages.size());
    // Stable texture sizes during overview zoom. Use the same ladder for
    // the memory cap so crossing a budget boundary can reuse the next tier.
    float scale=1.8f;
    if(last-first>6){
        float target=std::max(.06f,doc.camZ*1.5f);
        while(scale*.75f>=target)scale*=.75f;
    }
    auto budget = [&] {
        uint64_t bytes = 0;
        for (size_t i=lo;i<hi;++i) bytes += Bytes(PageSize(pages[i],scale));
        return bytes;
    };
    while (budget()>kPageBudget && scale>.0001f) scale *= .75f;
    for (size_t i=0;i<pages.size();++i) {
        auto& pg = pages[i];
        if (!pg.bitmap) continue;
        auto size = PageSize(pg,scale);
        auto current = pg.bitmap->GetPixelSize();
        if (i<lo || i>=hi || current.width!=size.width || current.height!=size.height)
            pg.bitmap.Reset();
    }
    bool ok=true;
    // Limit work per frame, prioritizing the centre of the viewport. Previews
    // and read errors have independent scheduling (next frame vs. timed retry).
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(5);
    size_t start=prefetch?lo:first, end=prefetch?hi:last;
    size_t mid=start+(end-start)/2;
    unsigned rendered=0;
    for (size_t n=0;n<end-start;++n) {
        size_t i=n%2 ? mid-(n+1)/2 : mid+n/2;
        auto& pg=pages[i];
        if (pg.bitmap || pg.pageIndex<0) continue;
        if (pending && rendered && (rendered>=12 || std::chrono::steady_clock::now()>=deadline)) {
            *pending=true;
            break;
        }
        ++rendered;
        if (!Raster(renderer,*doc.pdfSource,pg,PageSize(pg,scale))) ok=false;
    }
    if (!ok && pending) *pending=false; // retry via the backoff timer, never a busy redraw loop
    return ok;
}

static bool EncodePng(Renderer& renderer, Document& doc, IStream* stream,
                      std::wstring& errMsg, PngOptions options) {
    if (!renderer.D2DDevice() || !renderer.DC() || renderer.DeviceLost()) {
        errMsg = L"图形设备正在恢复，请稍后再试";
        return false;
    }
    if (!options.transparent && !doc.pdfPath.empty() && doc.pdfPages.empty()) {
        errMsg = L"缺少 PDF 底图";
        return false;
    }
    D2D1_RECT_F bounds;
    float pad = 48;
    if(options.region){
        bounds=*options.region;pad=0;
    } else if (options.page >= 0) {
        if (size_t(options.page) >= doc.pdfPages.size()) return false;
        const auto& p = doc.pdfPages[options.page];
        bounds = D2D1::RectF(p.x,p.y,p.x+p.w,p.y+p.h);
        pad = 0;
    } else if (options.selection) {
        bounds = D2D1::RectF(1e30f,1e30f,-1e30f,-1e30f);
        for (auto idx : *options.selection) {
            if (idx >= doc.strokes.size() || doc.strokes[idx].teacher) return false;
            auto b = doc.strokes[idx].bounds;
            bounds.left = std::min(bounds.left,b.left); bounds.top = std::min(bounds.top,b.top);
            bounds.right = std::max(bounds.right,b.right); bounds.bottom = std::max(bounds.bottom,b.bottom);
        }
        if (options.selection->empty()) return false;
        pad = 8;
    } else if (!ComputeDocumentBounds(doc,bounds,false)) {
        bounds = D2D1::RectF(0,0,1600,1000);
    }
    float x0 = bounds.left-pad, y0 = bounds.top-pad;
    float bw = bounds.right-bounds.left+2*pad, bh = bounds.bottom-bounds.top+2*pad;
    float scale = options.region ? options.scale : std::clamp(options.scale, .5f, 4.f);
    scale = std::min(scale, 8192.0f / bw);
    scale = std::min(scale, 8192.0f / bh);
    scale = std::min(scale, std::sqrt(32000000.0f / (bw * bh)));

    UINT ew = std::max(1u, UINT(options.region ? std::floor(bw*scale) : std::round(bw * scale)));
    UINT eh = std::max(1u, UINT(options.region ? std::floor(bh*scale) : std::round(bh * scale)));

    ComPtr<IWICImagingFactory2> wicFactory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wicFactory)))) {
        errMsg = L"无法初始化 WIC 图像编码器";
        return false;
    }

    ComPtr<ID2D1DeviceContext> dcBase;
    ComPtr<ID2D1DeviceContext2> exportDc;
    if (FAILED(renderer.D2DDevice()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dcBase)) ||
        FAILED(dcBase.As(&exportDc))) {
        errMsg = L"无法创建导出渲染上下文";
        return false;
    }
    exportDc->SetDpi(96.0f, 96.0f);
    exportDc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f
    );
    ComPtr<ID2D1Bitmap1> outBmp;
    if (FAILED(exportDc->CreateBitmap(D2D1::SizeU(ew, eh), nullptr, 0, &bp, &outBmp))) {
        errMsg = L"导出画布尺寸过大";
        return false;
    }

    exportDc->SetTarget(outBmp.Get());
    exportDc->BeginDraw();
    // Fractional page edges must composite over known pixels, even on a reused GPU surface.
    exportDc->Clear(options.transparent ? D2D1::ColorF(0,0,0,0) : D2D1::ColorF(1,1,1,1));
    if(options.theme)exportDc->Clear(ArgbToD2D(options.theme==1?0xff103d36:0xff222631));
    exportDc->SetTransform(D2D1::Matrix3x2F::Translation(-x0, -y0) * D2D1::Matrix3x2F::Scale(scale, scale));
    if (!options.transparent && !options.white && !options.theme && options.page<0 && !renderer.DrawPaperBackground(exportDc.Get(), doc.paper, x0, y0, x0 + bw, y0 + bh, scale)) {
        exportDc->EndDraw();
        errMsg = L"导出背景渲染失败";
        return false;
    }

    size_t beginPage = options.page>=0 ? size_t(options.page) : 0;
    size_t endPage = options.page>=0 ? beginPage+1 : doc.pdfPages.size();
    for (size_t k=beginPage;!options.transparent && k<endPage;++k) {
        const auto& pg=doc.pdfPages[k];
        if (pg.x+pg.w<=x0 || pg.x>=x0+bw || pg.y+pg.h<=y0 || pg.y>=y0+bh) continue;
        if (options.page<0) {
            ComPtr<ID2D1SolidColorBrush> white;
            if(SUCCEEDED(exportDc->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White),&white)))
                exportDc->FillRectangle(D2D1::RectF(pg.x,pg.y,pg.x+pg.w,pg.y+pg.h),white.Get());
        }
        if(pg.pageIndex<0) continue;
        // Stream each required page at export resolution, independent of the viewport cache.
        auto page = pg;
        // Match the output pixels, independently of the interactive texture cap.
        // A small selection on a very tall sheet still needs a bounded source.
        float original=pg.OriginalHeight();
        float rasterScale=std::min({scale,8192.f/pg.w,8192.f/original,std::sqrt(32000000.f/(pg.w*original))});
        if(options.region)rasterScale=std::min({rasterScale,3200.f/pg.w,4500.f/original});
        auto size=D2D1::SizeU(std::max(1u,UINT(std::round(pg.w*rasterScale))),
                              std::max(1u,UINT(std::round(original*rasterScale))));
        if (!page.bitmap || page.bitmap->GetPixelSize().width!=size.width ||
            page.bitmap->GetPixelSize().height!=size.height) {
            if (!doc.pdfSource || !Raster(renderer,*doc.pdfSource,page,size)) {
                exportDc->EndDraw();
                errMsg = L"无法渲染第 " + std::to_wstring(pg.pageIndex+1) + L" 页";
                return false;
            }
        }
        if (options.page>=0 && pg.gaps.empty()) {
            D2D1_MATRIX_3X2_F camera;
            exportDc->GetTransform(&camera);
            exportDc->SetTransform(D2D1::Matrix3x2F::Identity());
            exportDc->DrawBitmap(page.bitmap.Get(), D2D1::RectF(0,0,float(ew),float(eh)),
                                 1.0f, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
            exportDc->SetTransform(camera);
        } else {
            DrawPage(exportDc.Get(),page);
        }
        if (page.bitmap.Get() != pg.bitmap.Get()) exportDc->Flush();
    }
    size_t n = options.pageStrokes ? options.pageStrokes->size() : doc.strokes.size();
    for (size_t k=0;k<n;++k) {
        size_t i = options.pageStrokes ? (*options.pageStrokes)[k] : k;
        if (options.selection && !options.selection->count(i)) continue;
        if (options.stop && *options.stop) { exportDc->EndDraw(); return false; }
        auto& s = doc.strokes[i];
        if(s.teacher) continue;
        if (s.bounds.right<x0 || s.bounds.left>x0+bw || s.bounds.bottom<y0 || s.bounds.top>y0+bh) continue;
        if (!renderer.DrawSingleStroke(exportDc.Get(),s,0,0,options.theme)) {
            exportDc->EndDraw();
            errMsg = L"导出笔迹渲染失败";
            return false;
        }
    }
    if(options.overlay)for(auto& stroke:*options.overlay){
        if(!renderer.DrawSingleStroke(exportDc.Get(),stroke,0,0,options.theme)){exportDc->EndDraw();return false;}
    }
    if(options.zones){
        // Clear every pixel outside both rectangles, including the gap between them.
        exportDc->SetTransform(D2D1::Matrix3x2F::Identity());
        exportDc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        std::array<float,6> xs{0,float(ew)},ys{0,float(eh)};
        D2D1_RECT_F keep[2]{};
        for(int i=0;i<2;++i){
            auto b=options.zones[i];auto& a=keep[i];
            a.left=xs[2+2*i]=std::ceil((b.left-x0)*scale);
            a.right=xs[3+2*i]=std::floor((b.right-x0)*scale);
            a.top=ys[2+2*i]=std::ceil((b.top-y0)*scale);
            a.bottom=ys[3+2*i]=std::floor((b.bottom-y0)*scale);
        }
        std::sort(xs.begin(),xs.end());std::sort(ys.begin(),ys.end());
        ComPtr<ID2D1SolidColorBrush> mask;
        if(FAILED(exportDc->CreateSolidColorBrush(D2D1::ColorF(1,1,1,1),&mask))){exportDc->EndDraw();return false;}
        for(int i=1;i<6;++i)for(int j=1;j<6;++j){
            D2D1_RECT_F b{xs[i-1],ys[j-1],xs[i],ys[j]};
            if(std::none_of(std::begin(keep),std::end(keep),[&](auto a){
                return b.left>=a.left && b.right<=a.right && b.top>=a.top && b.bottom<=a.bottom;
            }))exportDc->FillRectangle(b,mask.Get());
        }
    }
    if (FAILED(exportDc->EndDraw())) {
        errMsg = L"导出笔迹渲染失败";
        return false;
    }
    exportDc->SetTarget(nullptr);

    if (options.stop && *options.stop) return false;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IWICImageEncoder> imgEncoder;

    if (FAILED(wicFactory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&frame, nullptr)) ||
        FAILED(frame->Initialize(nullptr)) ||
        FAILED(wicFactory->CreateImageEncoder(renderer.D2DDevice(), &imgEncoder))) {
        errMsg = L"无法创建 PNG 写入流";
        return false;
    }

    WICImageParameters imgParams{};
    imgParams.PixelFormat = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
    imgParams.DpiX = 96.0f;
    imgParams.DpiY = 96.0f;
    imgParams.PixelWidth = ew;
    imgParams.PixelHeight = eh;

    if (FAILED(imgEncoder->WriteFrame(outBmp.Get(), frame.Get(), &imgParams)) ||
        FAILED(frame->Commit()) ||
        FAILED(encoder->Commit())) {
        errMsg = L"写入 PNG 文件失败";
        return false;
    }
    return true;
}

bool CaptureQuestionPng(Renderer& renderer,Document& doc,D2D1_RECT_F box,
                        std::vector<unsigned char>& out,std::wstring& error,bool viewport,int theme,std::vector<Stroke>* overlay,const D2D1_RECT_F* zones) {
    out.clear();
    const float w=box.right-box.left,h=box.bottom-box.top;
    if(!(w>0 && h>0 && std::isfinite(w+h)))return false;
    std::vector<size_t> strokes;
    doc.Query(box,[&](size_t i,Stroke& s,bool,bool){if(!s.teacher)strokes.push_back(i);});
    int pages=0;
    for(auto& p:doc.pdfPages)
        if(p.pageIndex>=0 && p.x<box.right && p.x+p.w>box.left && p.y<box.bottom && p.y+p.h>box.top)++pages;
    if(pages>4){error=L"框选范围超过 4 页，请缩小到一道题";return false;}
    if(!viewport && !pages && strokes.empty()){error=L"框内没有公开笔迹或讲义";return false;}
    PngOptions o;o.white=!viewport;o.theme=theme;o.region=box;o.pageStrokes=&strokes;o.overlay=overlay;o.zones=zones;
    o.scale=std::min(2.f*doc.camZ,1920.f/std::max(w,h));
    if(std::min(w,h)*o.scale<12){error=L"选区过窄，请重新框选";return false;}
    ComPtr<IStream> stream;
    if(FAILED(CreateStreamOnHGlobal(nullptr,TRUE,&stream)) || !EncodePng(renderer,doc,stream.Get(),error,o))return false;
    STATSTG stat{};
    if(FAILED(stream->Stat(&stat,STATFLAG_NONAME)) || !stat.cbSize.QuadPart)return false;
    if(stat.cbSize.QuadPart>5*1024*1024){error=L"题图超过 5 MB，请缩小框选范围";return false;}
    out.resize(stat.cbSize.LowPart);ULONG read=0;
    return SUCCEEDED(stream->Seek({},STREAM_SEEK_SET,nullptr)) &&
        SUCCEEDED(stream->Read(out.data(),ULONG(out.size()),&read)) && read==out.size();
}

bool ExportDocumentToPng(Renderer& renderer, Document& doc, const std::wstring& path,
                         std::wstring& error, PngOptions options) {
    if (options.stop && *options.stop) return false;
    // No scratch file exists while rendering or encoding. On shutdown we only
    // have to drain a write that has already entered the publication section.
    ComPtr<IStream> stream;
    if(FAILED(CreateStreamOnHGlobal(nullptr,TRUE,&stream)) ||
       !EncodePng(renderer,doc,stream.Get(),error,options)) return false;
    STATSTG stat{};
    HGLOBAL buffer=nullptr;
    if(FAILED(stream->Stat(&stat,STATFLAG_NONAME)) || stat.cbSize.HighPart || !stat.cbSize.LowPart ||
       FAILED(GetHGlobalFromStream(stream.Get(),&buffer)))return false;
    auto temp = TemporaryFileName(path);
    auto target=NativePath(path);
    std::unique_lock<std::mutex> lock;
    if(options.publish)lock=std::unique_lock(*options.publish);
    if(options.stop && *options.stop)return false;
    auto handle=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(handle==INVALID_HANDLE_VALUE){error=L"无法创建临时 PNG";return false;}
    struct Cleanup {
        const std::wstring& name;
        bool committed=false;
        ~Cleanup(){if(!committed)DeleteFileW(name.c_str());}
    } cleanup{temp};
    DWORD written=0;
    auto data=GlobalLock(buffer);
    bool ok=data && WriteFile(handle,data,stat.cbSize.LowPart,&written,nullptr) && written==stat.cbSize.LowPart;
    if(data)GlobalUnlock(buffer);
    CloseHandle(handle);
    if(!ok){error=L"写入 PNG 文件失败";return false;}
#ifdef LESSON_TEST
    if(onPngStaged)onPngStaged(temp);
#endif
    if (!(options.stop && *options.stop)) {
        DWORD flags = MOVEFILE_WRITE_THROUGH | (options.exclusive ? 0 : MOVEFILE_REPLACE_EXISTING);
        if (MoveFileExW(temp.c_str(),target.c_str(),flags)) {cleanup.committed=true;return true;}
        if (options.exclusive && (GetLastError()==ERROR_ALREADY_EXISTS || GetLastError()==ERROR_FILE_EXISTS))
            error = L"同名文件已存在，未覆盖";
        else error = L"无法替换目标文件";
    }
    return false;
}

std::wstring OpenPdfDialog(HWND owner) {
    wchar_t buf[32768] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"PDF 讲义 (*.pdf)\0*.pdf\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = ARRAYSIZE(buf);
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) return buf;
    return L"";
}

// Look up existing numbered output files in one directory scan, rather than
// querying each page over a potentially remote filesystem on the UI thread.
size_t BatchConflict(const std::wstring& path,size_t pages) {
    if(!pages || path.size()<4 || _wcsicmp(path.c_str()+path.size()-4,L".png"))return 0;
    auto prefix=path.substr(0,path.size()-4)+L"-";
    auto leaf=prefix.substr(prefix.find_last_of(L"\\/")+1);
    WIN32_FIND_DATAW found{};
    auto handle=FindFirstFileW(NativePath(prefix+L"*.png").c_str(),&found);
    if(handle==INVALID_HANDLE_VALUE)return 0;
    size_t conflict=0;
    do {
        if(_wcsnicmp(found.cFileName,leaf.c_str(),leaf.size()))continue;
        auto digits=found.cFileName+leaf.size();
        if(*digits<L'1' || *digits>L'9')continue;
        wchar_t* end=nullptr;
        auto n=wcstoull(digits,&end,10);
        if(n<=pages && !_wcsicmp(end,L".png")){conflict=size_t(n);break;}
    } while(FindNextFileW(handle,&found));
    FindClose(handle);
    return conflict;
}

std::wstring SavePngDialog(HWND owner,size_t batchPages) {
    bool batch=batchPages!=0;
    wchar_t buf[32768] = L"InkStudio-板书.png";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"PNG 图片 (*.png)\0*.png\0";
    ofn.lpstrDefExt = L"png";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = ARRAYSIZE(buf);
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | (batch?0:OFN_OVERWRITEPROMPT);
    if(batch)ofn.lpstrTitle=L"选择批量导出前缀（将生成 文件名-1.png、文件名-2.png 等）";
    while(GetSaveFileNameW(&ofn)) {
        size_t conflict=BatchConflict(buf,batchPages);
        if(!conflict)return buf;
        auto message=L"第 "+std::to_wstring(conflict)+L" 页的 PNG 已存在。请更换文件名前缀。";
        if(MessageBoxW(owner,message.c_str(),L"批量导出",MB_RETRYCANCEL|MB_ICONWARNING)!=IDRETRY)break;
    }
    return L"";
}

} // namespace ink
