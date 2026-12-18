#pragma once
#include "pdf_io.h"
#include "scratch.h"
#include <fstream>
#include <bit>
#include <wincodec.h>
#include <commdlg.h>

namespace ink {
inline UINT NativeClip(){return RegisterClipboardFormatW(L"InkStudio.SelectedInk.2");}
inline UINT PngClip(){return RegisterClipboardFormatW(L"PNG");}
struct ClipScope {
    bool opened;
#ifdef NO_SYSTEM_CLIPBOARD
    explicit ClipScope(HWND):opened(false){} // Empty clipboard fixture for unbound-chord tests.
#else
    explicit ClipScope(HWND h):opened(OpenClipboard(h)!=FALSE){}
#endif
    ~ClipScope(){if(opened) CloseClipboard();}
};
inline bool Publish(UINT type,const std::string& data) {
    if(!type || data.empty()) return false;
    HGLOBAL h=GlobalAlloc(GMEM_MOVEABLE,data.size());
    if(!h) return false;
    if(auto p=GlobalLock(h)){
        memcpy(p,data.data(),data.size());GlobalUnlock(h);
        if(SetClipboardData(type,h)) return true;
    }
    GlobalFree(h);return false;
}
inline std::string Fetch(UINT type) {
    HGLOBAL h=GetClipboardData(type); if(!h) return {};
    size_t n=GlobalSize(h);if(!n || n>300ull*1024*1024) return {};
    struct Unlock {HGLOBAL h;~Unlock(){GlobalUnlock(h);}};
    auto* p=static_cast<const char*>(GlobalLock(h));if(!p)return {};
    Unlock guard{h};return std::string(p,n);
}
inline std::shared_ptr<BoardImage> DecodePng(std::string& bytes) {
    ComPtr<IWICImagingFactory> f;
    ComPtr<IWICStream> stream; ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;ComPtr<IWICFormatConverter> converter;
    auto im=std::make_shared<BoardImage>();
    if(bytes.empty() || FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&f))) ||
        FAILED(f->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(bytes.data()),DWORD(bytes.size()))) ||
        FAILED(f->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnDemand,&decoder)) ||
        FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&im->w,&im->h)) ||
        im->w>8192 || im->h>8192 || !im->w || !im->h || 4ull*im->w*im->h>kImageBudget ||
        FAILED(f->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom))) return {};
    im->pixels.resize(4*im->w*im->h);
    if(FAILED(converter->CopyPixels(nullptr,im->w*4,UINT(im->pixels.size()),im->pixels.data())))return {};
    return im;
}
inline std::string Dib(const BoardImage& im,bool alpha) {
    BITMAPV5HEADER h{};
    h.bV5Size=alpha?sizeof(h):sizeof(BITMAPINFOHEADER);h.bV5Width=im.w;h.bV5Height=-LONG(im.h);
    h.bV5Planes=1;h.bV5BitCount=32;h.bV5SizeImage=UINT(im.pixels.size());
    h.bV5Compression=alpha?BI_BITFIELDS:BI_RGB;
    h.bV5RedMask=0xff0000;h.bV5GreenMask=0xff00;h.bV5BlueMask=0xff;h.bV5AlphaMask=0xff000000;h.bV5CSType=LCS_sRGB;
    std::string bytes(reinterpret_cast<char*>(&h),h.bV5Size);
    bytes.append(reinterpret_cast<const char*>(im.pixels.data()),im.pixels.size());
    // DIBV5 uses straight alpha. Legacy DIB is composited on white.
    for(size_t i=h.bV5Size;i+3<bytes.size();i+=4) {
        auto* p=reinterpret_cast<BYTE*>(&bytes[i]);
        int a=p[3];
        for(int j=0;j<3;++j) {
            int value=alpha ? (a ? (255*p[j]+a/2)/a : 0) : p[j]+255-a;
            p[j]=BYTE(std::min(255,value));
        }
        if(!alpha)p[3]=255;
    }
    return bytes;
}
inline std::shared_ptr<BoardImage> DecodeDib(const std::string& bytes) {
    BITMAPINFOHEADER h{};
    if(bytes.size()<sizeof(h)) return {};
    memcpy(&h,bytes.data(),sizeof(h));
    if(h.biSize<sizeof(h) || h.biWidth<=0 || !h.biHeight || h.biHeight < -8192 || h.biHeight>8192 || h.biWidth>8192 ||
        (h.biBitCount!=24 && h.biBitCount!=32) || (h.biCompression!=BI_RGB && h.biCompression!=BI_BITFIELDS)) return {};
    if(h.biPlanes!=1 || h.biSize>bytes.size())return {};
    size_t offset=h.biSize+4ull*h.biClrUsed;
    struct Channel {
        DWORD mask{},maximum{};
        int shift{};
        BYTE Decode(DWORD pixel) const {
            if(!mask)return 255;
            return BYTE((((pixel&mask)>>shift)*255ull+maximum/2)/maximum);
        }
    } channels[4]{};
    if(h.biCompression==BI_BITFIELDS) {
        if(h.biBitCount!=32 || (h.biSize!=40 && h.biSize<52))return {};
        if(h.biSize==40)offset+=12;
        if(offset>bytes.size())return {};
        DWORD masks[4]{},used=0;
        memcpy(masks,bytes.data()+40,h.biSize>=56?16:12);
        for(int i=0;i<4;++i) {
            DWORD mask=masks[i];
            if(!mask && i==3)break; // XRGB has no alpha, even if its high byte is zero.
            if(!mask || (mask&used))return {};
            int shift=std::countr_zero(mask);
            DWORD maximum=mask>>shift;
            if(maximum&(maximum+1))return {};
            channels[i==3?3:2-i]={mask,maximum,shift};
            used|=mask;
        }
    }
    auto im=std::make_shared<BoardImage>();
    im->w=h.biWidth;im->h=std::abs(h.biHeight);
    size_t stride=(im->w*h.biBitCount+31)/32*4;
    if(offset+stride*im->h>bytes.size() || 4ull*im->w*im->h>kImageBudget) return {};
    im->pixels.resize(im->w*im->h*4);
    for(UINT y=0;y<im->h;++y) {
        auto* row=bytes.data()+offset+(h.biHeight>0?im->h-y-1:y)*stride;
        for(UINT x=0;x<im->w;++x) {
            auto* p=&im->pixels[4*(y*im->w+x)];
            if(h.biCompression==BI_RGB) {
                memcpy(p,row+x*(h.biBitCount/8),3);
                p[3]=255;
            } else {
                DWORD pixel;
                memcpy(&pixel,row+x*4,4);
                p[3]=channels[3].Decode(pixel);
                for(int j=0;j<3;++j)
                    p[j]=BYTE((int(channels[j].Decode(pixel))*p[3]+127)/255);
            }
        }
    }
    return im;
}
inline bool ReadClip(HWND h,Document& out,bool imageOnly) try {
    ClipScope clip(h); if(!clip.opened)return false;
    if(!imageOnly && IsClipboardFormatAvailable(NativeClip())) {
        auto data=Fetch(NativeClip()); uint64_t n=0;
        if(data.size()>=8) memcpy(&n,data.data(),8);
        if(n && n<=data.size()-8 && ReadSnapshot(out,{data.substr(8,n),{}}) && !out.strokes.empty()) return true;
    }
    auto png=Fetch(PngClip());
    auto im=DecodePng(png);
    if(!im) im=DecodeDib(Fetch(CF_DIBV5));
    if(!im) im=DecodeDib(Fetch(CF_DIB));
    if(!im) return false;
    Stroke a;a.image=im;a.isSharpPoly=true;
    float w=float(im->w),hgt=float(im->h);
    a.samples={{0,0,1},{w,0,1},{w,hgt,1},{0,hgt,1}};a.UpdateBounds();
    out.strokes.push_back(std::move(a));return true;
} catch(...) {return false;}
inline bool CopyInk(HWND h,Renderer& r,Document& d,const std::unordered_set<size_t>& selected,bool transparent) try {
    if(selected.empty())return false;
    Document part;
    for(size_t i=0;i<d.strokes.size();++i)if(selected.contains(i)){
        if(d.strokes[i].teacher)return false;
        part.strokes.push_back(d.strokes[i]);
    }
    auto data=CaptureDocument(part); if(data.empty())return false;
    uint64_t n=data.size();data.insert(0,reinterpret_cast<const char*>(&n),sizeof(n));
    Scratch tmp;
    if(tmp.name.empty())return false;
    std::wstring err;PngOptions opt;opt.selection=&selected;opt.white=true;opt.transparent=transparent;opt.exclusive=true;
    if(!ExportDocumentToPng(r,d,tmp.name,err,opt))return false;
    std::ifstream file(tmp.name,std::ios::binary);
    std::string png(std::istreambuf_iterator<char>(file),{});
    auto im=DecodePng(png);if(!im)return false;
    auto white=Dib(*im,false),rgba=Dib(*im,true);
    ClipScope clip(h); if(!clip.opened || !EmptyClipboard())return false;
    bool ok=Publish(PngClip(),png);
    ok=Publish(CF_DIBV5,rgba) || ok;ok=Publish(CF_DIB,white) || ok;
    return Publish(NativeClip(),data) && ok;
} catch(...) {return false;}
} // namespace ink
