#pragma once
#include "geometry.h"
#include <map>
#include <string_view>
#pragma comment(lib,"normaliz.lib")

namespace ink::answer {
// Thin an offscreen glyph to connected centerlines, then trace each edge once.
// Output uses ordinary pen samples, so PDF export and both erasers work unchanged.
struct Glyph {
    int advance=0;
    std::vector<std::vector<Pt>> paths;
};
class Writer {
    static constexpr int n=144,em=88,pad=20;
    HDC dc=CreateCompatibleDC(nullptr);
    HBITMAP bmp=nullptr;
    HFONT fonts[4]{};
    DWORD* pixels=nullptr;
    std::map<wchar_t,Glyph> cache;
    static constexpr int step[]={-n,1-n,1,n+1,n,n-1,-1,-n-1};
    // Only fold mathematical alphabets. Whole-string NFKC would turn ² into 2.
    std::wstring Clean(std::wstring_view input){
        if(cache.size()>1536)cache.clear();
        std::wstring text;
        for(size_t i=0;i<input.size();++i){
            wchar_t c=input[i];
            if(IS_HIGH_SURROGATE(c) && i+1<input.size() && IS_LOW_SURROGATE(input[i+1])){
                wchar_t buf[16]{};
                int count=NormalizeString(NormalizationKC,input.data()+i,2,buf,16);
                if(count==1)text+=buf[0];
                else if(c==0xd83c || c==0xd83d || c==0xd83e)text+=L'□';
                else throw L"请把缺字改成常用数学符号";
                ++i;continue;
            }
            if(c==0xfe0f || c==0x200b || c==0x200d || c==0xfeff)continue;
            if(c==L'\t'){text+=L"  ";continue;}
            if(c==0xa0 || c==0x202f || (c>=0x2000 && c<=0x200a))c=L' ';
            text+=c;
        }
        return text;
    }
    Glyph Trace(wchar_t c){
        Glyph g;
        if(!dc || !bmp || !pixels)throw L"无法创建手写字形";
        if(c==L' ' || c==L'　'){g.advance=c==L' '?36:88;return g;}
        bool found=false;
        for(int i=c<128?0:1;i<4;++i){
            if(!fonts[i])continue;
            SelectObject(dc,fonts[i]);
            WORD code=0;
            if(GetGlyphIndicesW(dc,&c,1,&code,GGI_MARK_NONEXISTING_GLYPHS)!=GDI_ERROR && code!=0xffff && code){
                found=true;break;
            }
        }
        if(!found)throw L"含本机不支持的字形，请改用常见数学符号";
        SIZE extent{};
        GetTextExtentPoint32W(dc,&c,1,&extent);
        g.advance=int(std::max(22L,extent.cx))+4;
        PatBlt(dc,0,0,n,n,BLACKNESS);
        SetTextColor(dc,RGB(255,255,255));SetBkMode(dc,TRANSPARENT);
        TextOutW(dc,pad,(n-extent.cy)/2,&c,1);GdiFlush();
        std::vector<BYTE> on(n*n),edges(n*n);
        std::vector<int> active,erase;
        for(int i=n+1;i<n*n-n-1;++i)if(i%n>0 && i%n<n-1 && (pixels[i]&255)>=98){
            on[i]=1;active.push_back(i);
        }
        if(active.empty())throw L"未能生成文字笔迹，请换用常见符号";
        for(bool changed=true;changed;){
            changed=false;
            for(int phase:{0,1}){
                erase.clear();
                for(int p:active)if(on[p]){
                    int degree=0,transitions=0;
                    for(int j=0;j<8;++j){
                        degree+=on[p+step[j]];
                        if(!on[p+step[j]] && on[p+step[(j+1)%8]])++transitions;
                    }
                    if(degree<2 || degree>6 || transitions!=1)continue;
                    bool u=on[p-n],r=on[p+1],d=on[p+n],l=on[p-1];
                    if(phase?(u&&l&&(d||r)):(r&&d&&(u||l)))continue;
                    erase.push_back(p);
                }
                for(int p:erase)on[p]=0;
                if(!erase.empty())changed=true;
            }
        }
        auto point=[](int p){return Pt{float(p%n-pad),float(p/n-n/2)};};
        for(int p:active)if(on[p]){
            for(int j=0;j<8;++j){
                if((j&1) && (on[p+step[j-1]] || on[p+step[(j+1)%8]]))continue;
                if(on[p+step[j]])edges[p]|=BYTE(1<<j);
            }
            if(!edges[p])g.paths.push_back({point(p)});
        }
        for(int pass=0;pass<2;++pass)for(int start:active){
            auto single=[](BYTE mask){return mask && !(mask&(mask-1));};
            if(!pass && !single(edges[start]))continue;
            while(edges[start]){
                int p=start,dir=0;std::vector<Pt> path{point(p)};
                do{
                    int j=0;
                    for(auto turn:{0,1,7,2,6,3,5,4}){
                        j=(dir+turn)%8;if(edges[p]&(1<<j))break;
                    }
                    edges[p]&=BYTE(~(1<<j));p+=step[j];dir=j;
                    edges[p]&=BYTE(~(1<<((j+4)%8)));
                    if(!edges[p] || Len(point(p)-path.back())>=3.0f)path.push_back(point(p));
                }while(edges[p]);
                if(path.size()>1)g.paths.push_back(std::move(path));
            }
        }
        return g;
    }
public:
    Writer(){
        if(!dc)return;
        BITMAPINFO bi{};auto& h=bi.bmiHeader;
        h.biSize=sizeof(h);h.biWidth=n;h.biHeight=-n;h.biPlanes=1;h.biBitCount=32;
        bmp=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,reinterpret_cast<void**>(&pixels),nullptr,0);
        if(bmp)SelectObject(dc,bmp);
        int i=0;
        for(auto family:{L"Segoe Print",L"KaiTi",L"Cambria Math",L"Microsoft YaHei UI"})
            fonts[i++]=CreateFontW(-em,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,family);
    }
    Writer(const Writer&)=delete;
    ~Writer(){if(dc)DeleteDC(dc);if(bmp)DeleteObject(bmp);for(auto f:fonts)if(f)DeleteObject(f);}
    // A small recursive layout for fractions, radicals and script pairs. No code execution.
    struct Run {
        float width=0,above=56,below=56;
        std::vector<std::vector<Pt>> paths;
        void Place(Run child,float dx,float dy,float k=1){
            above=std::max(above,child.above*k-dy);below=std::max(below,child.below*k+dy);
            width=std::max(width,dx+k*child.width);
            for(auto& path:child.paths){
                for(auto& p:path){p.x=dx+k*p.x;p.y=dy+k*p.y;}
                paths.push_back(std::move(path));
            }
        }
    };
    Run Formula(std::wstring_view text,size_t& at,unsigned depth){
        if(depth>6)throw L"公式嵌套过深";
        Run line;
        auto group=[&](){
            if(at>=text.size() || text[at++]!=L'{')throw L"公式参数需用花括号括起";
            auto sub=Formula(text,at,depth+1);
            if(sub.width<=0 || at>=text.size() || text[at++]!=L'}')throw L"请检查公式括号";
            return sub;
        };
        while(at<text.size() && text[at]!=L'}'){
            float x=line.width;
            if(text.substr(at).starts_with(L"\\frac")){
                at+=5;auto num=group();auto den=group();
                float w=std::max(num.width,den.width)*.85f+36;
                float ny=-14-num.below*.85f,dy=14+den.above*.85f;
                float nx=x+(w-num.width*.85f)/2,dx=x+(w-den.width*.85f)/2;
                line.Place(std::move(num),nx,ny,.85f);
                line.paths.push_back({{x+4,0},{x+w-4,0}});
                line.Place(std::move(den),dx,dy,.85f);line.width=x+w+8;
            }else if(text.substr(at).starts_with(L"\\sqrt")){
                at+=5;auto sub=group();
                float top=-sub.above-9,bot=sub.below-12;
                line.paths.push_back({{x,3},{x+15,-7},{x+29,bot},{x+51,top},{x+70+sub.width,top}});
                line.above=std::max(line.above,-top);
                line.Place(std::move(sub),x+64,0);line.width+=14;
            }else if(text[at]==L'^' || text[at]==L'_'){
                bool high=text[at++]==L'^';
                auto placeScript=[&](bool upper){
                    if(at>=text.size())throw L"上下标未写完";
                    Run sub;
                    if(text[at]==L'{')sub=group();
                    else{
                        if(text[at]==L'^' || text[at]==L'_' || text[at]==L'}' || text[at]==L' ')throw L"无效的上下标";
                        size_t start=0;sub=Formula(text.substr(at++,1),start,depth+1);
                    }
                    float shift=std::max(43.f,8.f+(upper?sub.below:sub.above)*.64f);
                    line.Place(std::move(sub),x,upper?-shift:shift,.64f);
                };
                placeScript(high);
                if(at<text.size() && text[at]==(high?L'_':L'^')){
                    ++at;placeScript(!high);
                }
            }else{
                wchar_t c=text[at++];
                if(c==L'\\' || c==L'{' || c<L' ')throw L"请用数学符号，公式支持分式、根号和上下标";
                auto it=cache.find(c);
                if(it==cache.end())it=cache.emplace(c,Trace(c)).first;
                auto& g=it->second;
                for(auto path:g.paths){
                    for(auto& p:path)p.x+=x;
                    line.paths.push_back(std::move(path));
                }
                line.width+=g.advance;
            }
        }
        return line;
    }
    void WriteFormula(const std::wstring& text,D2D1_RECT_F box,uint32_t color,std::vector<Stroke>& out){
        if(text.empty() || text.size()>300)throw L"请缩短公式";
        size_t at=0;
        auto clean=Clean(text);auto layout=Formula(clean,at,0);
        if(at!=clean.size() || layout.paths.empty())throw L"公式格式有误";
        float k=std::min((box.right-box.left)/(layout.width+48),(box.bottom-box.top)/(layout.above+layout.below+32));
        if(!(k*em>=5.f))throw L"公式区域过小";
        for(auto& path:layout.paths){
            if(out.size()>=12000)throw L"笔画太多，请分次写入";
            Stroke s;s.argb=color;s.baseWidth=4.7f*k;s.isSharpPoly=path.size()>1;
            for(auto p:path)s.samples.push_back({box.left+(24+p.x)*k,box.top+(layout.above+16+p.y)*k,s.baseWidth*.5f});
            s.UpdateBounds();out.push_back(std::move(s));
        }
    }
    void Write(std::wstring text,D2D1_RECT_F box,uint32_t color,std::vector<Stroke>& out){
        text=Clean(text);std::erase(text,L'\r');
        if(text.empty() || text.size()>600 || text.find_first_not_of(L" \n　")==text.npos)
            throw L"请缩短答案或删除空白答题项";
        struct Letter {Glyph* g;float x,y;};
        std::vector<Letter> letters;
        float x=0,y=0,maxWidth=0;
        for(auto c:text){
            if(c==L'\n'){x=0;y+=134;continue;}
            auto it=cache.find(c);
            if(it==cache.end())it=cache.emplace(c,Trace(c)).first;
            letters.push_back({&it->second,x,y});
            x+=it->second.advance;maxWidth=std::max(maxWidth,x);
        }
        float w=box.right-box.left,h=box.bottom-box.top;
        float k=std::min(w/(maxWidth+48),h/(y+144));
        if(text.size()<=5)k=std::min(k,72.f/em);
        if(!(k*em>=5.f))throw L"答题区域过小，请增大区域或分行";
        float ox=box.left+22*k,oy=box.top+72*k;
        if(y==0 && text.size()<=5){ox=box.left+(w-maxWidth*k)*.5f;oy=box.top+h*.5f;}
        for(auto letter:letters)for(auto& path:letter.g->paths){
            if(out.size()>=12000)throw L"笔画太多，请分题写入";
            Stroke stroke;stroke.isSharpPoly=path.size()>1;stroke.argb=color;stroke.baseWidth=5.1f*k;
            for(auto p:path)stroke.samples.push_back({ox+k*(letter.x+p.x),oy+k*(letter.y+p.y),stroke.baseWidth*.5f});
            stroke.UpdateBounds();out.push_back(std::move(stroke));
        }
    }
};
}
