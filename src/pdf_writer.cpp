#include "pdf_writer.h"
#include <charconv>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string_view>
#include <wincodec.h>
#include <winrt/base.h>
#include <wrl/implements.h>

namespace ink {
namespace {
using std::string;
using std::to_string;
void Check(bool ok) { if(!ok)throw std::runtime_error("PDF output failed"); }
void CheckStop(const std::atomic_bool& stop) { if(stop)throw winrt::hresult_canceled(); }

// PDF numbers may not use a decimal comma or exponent notation.
string Num(double v) {
    char buf[64];
    auto [p,ec]=std::to_chars(buf,buf+sizeof(buf),v,std::chars_format::fixed,9);
    Check(ec==std::errc{} && std::isfinite(v));
    while(p>buf && p[-1]=='0')--p;
    if(p>buf && p[-1]=='.')--p;
    return string(buf,p);
}
string XY(double x,double y){return Num(x)+" "+Num(y)+" ";}
string Pair(Pt p){return XY(p.x,p.y);}
string Ref(size_t id){return to_string(id)+" 0 R ";}

// Direct2D supplies the actual nib outline, including round caps, joins and
// changing radius along Catmull-Rom segments. Never throw across COM callbacks.
class InkPath final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, ID2D1SimplifiedGeometrySink> {
    HRESULT result=S_OK;
    D2D1_FILL_MODE fill=D2D1_FILL_MODE_ALTERNATE;
    string path;
public:
    void STDMETHODCALLTYPE SetFillMode(D2D1_FILL_MODE m) override {fill=m;}
    void STDMETHODCALLTYPE SetSegmentFlags(D2D1_PATH_SEGMENT) override {}
    void STDMETHODCALLTYPE BeginFigure(D2D1_POINT_2F p,D2D1_FIGURE_BEGIN) override {
        try {path+=XY(p.x,p.y)+"m\n";}catch(...){result=E_OUTOFMEMORY;}
    }
    void STDMETHODCALLTYPE AddLines(const D2D1_POINT_2F* pts,UINT n) override {
        try {for(UINT i=0;i<n;++i)path+=XY(pts[i].x,pts[i].y)+"l\n";}
        catch(...){result=E_OUTOFMEMORY;}
    }
    void STDMETHODCALLTYPE AddBeziers(const D2D1_BEZIER_SEGMENT* segments,UINT n) override {
        try {
            for(UINT i=0;i<n;++i){
                auto [a,b,c]=segments[i];
                path+=XY(a.x,a.y)+XY(b.x,b.y)+XY(c.x,c.y)+"c\n";
            }
        }catch(...){result=E_OUTOFMEMORY;}
    }
    void STDMETHODCALLTYPE EndFigure(D2D1_FIGURE_END) override {
        try {path+="h\n";}catch(...){result=E_OUTOFMEMORY;}
    }
    HRESULT STDMETHODCALLTYPE Close() override {return result;}
    string Finish(){
        winrt::check_hresult(Close());Check(!path.empty());
        path+=fill==D2D1_FILL_MODE_ALTERNATE?"f*\n":"f\n";
        return std::move(path);
    }
};

// WIC provides the PNG predictor and zlib stream used by PDF FlateDecode.
// Emit straight RGB and an independent gray soft mask from premultiplied BGRA.
string CompressedPlane(IWICImagingFactory* wic,const BoardImage& im,bool mask,const std::atomic_bool& stop) {
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    winrt::check_hresult(CreateStreamOnHGlobal(nullptr,TRUE,&stream));
    winrt::check_hresult(wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,&enc));
    winrt::check_hresult(enc->Initialize(stream.Get(),WICBitmapEncoderNoCache));
    winrt::check_hresult(enc->CreateNewFrame(&frame,nullptr));
    winrt::check_hresult(frame->Initialize(nullptr));
    winrt::check_hresult(frame->SetSize(im.w,im.h));
    auto wanted=mask?GUID_WICPixelFormat8bppGray:GUID_WICPixelFormat24bppBGR;
    auto fmt=wanted;
    winrt::check_hresult(frame->SetPixelFormat(&fmt));Check(fmt==wanted);
    UINT stride=im.w*(mask?1:3);
    std::vector<BYTE> row(stride);
    for(UINT y=0;y<im.h;++y) {
        CheckStop(stop);
        auto p=im.pixels.data()+size_t(y)*im.w*4;
        for(UINT x=0;x<im.w;++x,p+=4) {
            int a=p[3];
            if(mask)row[x]=p[3];
            else for(int j=0;j<3;++j)
                row[3*x+j]=BYTE(a?std::min(255,(p[j]*255+a/2)/a):0);
        }
        winrt::check_hresult(frame->WritePixels(1,stride,stride,row.data()));
    }
    winrt::check_hresult(frame->Commit());winrt::check_hresult(enc->Commit());
    winrt::check_hresult(stream->Seek({},STREAM_SEEK_SET,nullptr));
    auto read=[&](void* dst,ULONG n){
        ULONG got=0;
        winrt::check_hresult(stream->Read(dst,n,&got));Check(got==n);
    };
    BYTE header[8];read(header,8);
    string data;
    for(;;) {
        read(header,8);
        ULONG n=0;for(int i=0;i<4;++i)n=(n<<8)+header[i];
        if(!memcmp(header+4,"IEND",4))break;
        if(!memcmp(header+4,"IDAT",4)) {
            auto old=data.size();data.resize(old+n);read(data.data()+old,n);
        } else winrt::check_hresult(stream->Seek(LARGE_INTEGER{n},STREAM_SEEK_CUR,nullptr));
        BYTE crc[4];read(crc,4);
    }
    Check(!data.empty());return data;
}

// Objects 1 and 2 are the catalog and page tree. Pages and their image streams
// are written incrementally, so a 400-page fallback never holds 400 bitmaps.
class PdfFile {
    std::ofstream file;
    std::vector<std::streamoff> offsets{0,0,0};
    std::vector<size_t> pages;
    ComPtr<IWICImagingFactory> wic;
    size_t Begin(size_t id=0) {
        if(!id){id=offsets.size();offsets.push_back(0);}
        offsets[id]=file.tellp();
        file<<id<<" 0 obj\n";return id;
    }
    size_t Stream(const string& attributes,const string& data) {
        auto id=Begin();
        file<<"<< "<<attributes<<" /Length "<<data.size()<<" >>\nstream\n";
        file.write(data.data(),data.size());file<<"\nendstream\nendobj\n";
        return id;
    }
public:
    explicit PdfFile(const std::wstring& name) {
        file.exceptions(std::ios::badbit|std::ios::failbit);
        file.open(name,std::ios::binary);file<<"%PDF-1.7\n%\xD0\xD1\xD2\xD3\n";
        winrt::check_hresult(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic)));
    }
    size_t Image(const BoardImage& im,const std::atomic_bool& stop) {
        Check(im.w && im.h && im.pixels.size()==4ull*im.w*im.h);
        bool alpha=false;
        for(size_t i=3;i<im.pixels.size();i+=4)if(im.pixels[i]!=255){alpha=true;break;}
        string meta="/Type /XObject /Subtype /Image /Width "+to_string(im.w)+" /Height "+to_string(im.h)+
            " /BitsPerComponent 8 /Filter /FlateDecode /DecodeParms << /Predictor 15 /Columns "+to_string(im.w);
        string mask;
        if(alpha){
            auto m=Stream(meta+" /Colors 1 >> /ColorSpace /DeviceGray",CompressedPlane(wic.Get(),im,true,stop));
            mask=" /SMask "+Ref(m);
        }
        return Stream(meta+" /Colors 3 >> /ColorSpace /DeviceRGB"+mask,CompressedPlane(wic.Get(),im,false,stop));
    }
    void Page(double width,double height,const string& commands,const string& resources) {
        auto content=Stream("",commands);
        pages.push_back(Begin());
        file<<"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 "<<XY(width,height)<<"] /Contents "
            <<Ref(content)<<"/Resources << "<<resources<<" >> >>\nendobj\n";
    }
    void Finish() {
        Begin(1);file<<"<< /Type /Catalog /Pages 2 0 R >>\nendobj\n";
        Begin(2);file<<"<< /Type /Pages /Count "<<pages.size()<<" /Kids [";
        for(auto id:pages)file<<Ref(id);
        file<<"] >>\nendobj\n";
        auto xref=file.tellp();
        file<<"xref\n0 "<<offsets.size()<<"\n0000000000 65535 f \n";
        for(size_t i=1;i<offsets.size();++i) {
            Check(offsets[i]>0 && offsets[i]<10000000000LL);
            auto pos=to_string(offsets[i]);
            file<<string(10-pos.size(),'0')<<pos<<" 00000 n \n";
        }
        file<<"trailer\n<< /Size "<<offsets.size()<<" /Root 1 0 R >>\nstartxref\n"<<xref<<"\n%%EOF\n";
        file.close();
    }
};


class PagePaint {
    Renderer& renderer;
    PdfFile& file;
    const std::atomic_bool& stop;
    std::map<float,string> states;
    string images;
    string Alpha(float opacity) {
        auto [it,added]=states.try_emplace(opacity);
        if(added)it->second="/GS"+to_string(states.size());
        return it->second+" gs\n";
    }
    void Circle(Pt p,float r) {
        float b=r*.55228475f;
        auto xy=[&](float x,float y){return XY(p.x+x,p.y+y);};
        content+=xy(r,0)+"m "+xy(r,b)+xy(b,r)+xy(0,r)+"c "+xy(-b,r)+xy(-r,b)+xy(-r,0)+"c "+
                 xy(-r,-b)+xy(-b,-r)+xy(0,-r)+"c "+xy(b,-r)+xy(r,-b)+xy(r,0)+"c h\n";
    }
    string AddImage(const BoardImage& im) {
        auto id=file.Image(im,stop);
        string key="/Img"+to_string(id);
        images+=key+" "+Ref(id);return key+" Do\n";
    }
public:
    string content;
    PagePaint(Renderer& r,PdfFile& pdf,const std::atomic_bool& token):renderer(r),file(pdf),stop(token){}
    string Resources() const {
        string s="/XObject << "+images+">> /ExtGState << ";
        for(auto& [v,key]:states)s+=key+" << /ca "+Num(v)+" /CA "+Num(v)+" >> ";
        return s+">>";
    }
    void Background(PdfSource& source,const PdfPageItem& page) {
        BoardImage im;
        Check(ReadPagePixels(renderer,source,page,im));
        string image=AddImage(im);
        double h=page.OriginalHeight(),top=0,offset=0;
        auto band=[&](double end,double gap) {
            if(end>top) {
                content+="q "+XY(0,top+offset)+XY(page.w,end-top)+"re W n "+
                    XY(page.w,0)+XY(0,-h)+XY(0,h+offset)+"cm "+image+"Q\n";
            }
            top=end;offset+=gap;
        };
        for(auto g:page.gaps)band(g.y,g.height);
        band(h,0);
    }
    void Draw(Stroke& a) {
        CheckStop(stop);
        auto& pts=a.samples;
        Check(!pts.empty());
        if(a.image) {
            Check(pts.size()==4);
            auto p=Pos(pts[0]),q=Pos(pts[1]),b=Pos(pts[3]);
            content+="q "+Pair(q-p)+Pair(p-b)+Pair(b)+"cm "+AddImage(*a.image)+"Q\n";
            return;
        }
        auto c=ArgbToD2D(a.argb);
        string rgb=XY(c.r,c.g)+Num(c.b);
        content+="q "+Alpha(a.opacity)+rgb+" rg "+rgb+" RG\n";
        if(pts.size()==1) {
            Circle(Pos(pts[0]),std::max(.35f,pts[0].r));content+="f\n";
        } else if(a.dashed || a.isSharpPoly || (pts.size()==2 && pts[0].r==pts[1].r && pts[0].r>=.35f)) {
            double w=a.dashed || a.isSharpPoly?a.baseWidth:2*pts[0].r;
            if(a.dashed)content+="["+XY(6*w,4*w)+"] 0 d ";
            content+=Num(w)+" w 1 J 1 j "+Pair(Pos(pts[0]))+"m\n";
            for(size_t i=1;i<pts.size();++i)content+=Pair(Pos(pts[i]))+"l\n";
            content+="S\n";
        } else {
            BuildStrokeGpu(renderer.D2DFactory(),renderer.DC(),a);
            Check(a.d2dInk!=nullptr);
            auto sink=Microsoft::WRL::Make<InkPath>();Check(sink!=nullptr);
            auto hr=a.d2dInk->StreamAsGeometry(renderer.RoundInkStyle(),nullptr,.06f,sink.Get());
            a.InvalidateGpu();winrt::check_hresult(hr);
            content+=sink->Finish();
        }
        if(a.chalk) {
            content+=Alpha(a.opacity*.46f);
            ForEachChalkGrain(a,[&](Pt p,float r){CheckStop(stop);Circle(p,r);});
            content+="f\n";
        }
        content+="Q\n";
    }
};
} // namespace

void WriteVectorPages(PdfJob& job,PdfLoad& source,const std::wstring& name,
                      const std::wstring& layout,const std::atomic_bool& stop) {
    CheckStop(stop);
    Renderer renderer;Check(renderer.Init(nullptr,1,1,1));
    PdfFile file(name);
    std::ofstream plan;
    auto write=[&](auto value){plan.write(reinterpret_cast<const char*>(&value),sizeof(value));};
    if(!layout.empty()) {
        plan.exceptions(std::ios::badbit|std::ios::failbit);
        plan.open(layout,std::ios::binary);
        write(uint32_t(job.path.size()));
        plan.write(reinterpret_cast<const char*>(job.path.data()),job.path.size()*sizeof(wchar_t));
        write(uint32_t(job.pages.size()));
    }
    StrokeIndex blocks;blocks.Sync(job.strokes);
    double paper=595;
    for(size_t i=0;i<job.pages.size();++i) {
        CheckStop(stop);
#ifdef LESSON_TEST
        if(onNativePage)onNativePage(i);
#endif
        const auto& p=job.pages[i];
        if(p.pageIndex>=0) {
            auto idx=size_t(p.pageIndex);
            Check(idx<source.widthsInPoints.size() && std::abs(source.pages[idx].h-p.OriginalHeight())<1.01f);
            paper=source.widthsInPoints[idx];
        }
        double k=std::min({paper/p.w,14000./p.h,14000./p.w});
        double width=std::max(3.,p.w*k),height=std::max(3.,p.h*k);
        PagePaint page(renderer,file,stop);
        auto& s=page.content;
        s="q "+XY(k,0)+XY(0,-k)+XY(0,height)+"cm\n";
        if(!layout.empty()){
            write(p.pageIndex);write(p.w);write(p.OriginalHeight());write(k);write(uint32_t(p.gaps.size()));
            for(auto g:p.gaps)write(g);
        } else if(p.pageIndex>=0)page.Background(*source.source,p);
        s+="1 0 0 1 "+XY(-p.x,-p.y)+"cm\n";
        auto hit=[&](D2D1_RECT_F b) {
            return b.right>=p.x && b.left<=p.x+p.w && b.bottom>=p.y && b.top<=p.y+p.h;
        };
        for(size_t n=0;n<blocks.blocks.size();++n) {
            if(!hit(blocks.blocks[n].box))continue;
            const auto end=std::min(job.strokes.size(),(n+1)*StrokeIndex::stride);
            for(size_t j=n*StrokeIndex::stride;j<end;++j){
                auto& a=job.strokes[j];
                if(!a.teacher && hit(a.bounds))page.Draw(a);
            }
        }
        s+="Q\n";
        file.Page(width,height,s,page.Resources());
    }
    if(plan.is_open())plan.close();
    file.Finish();
}
} // namespace ink
