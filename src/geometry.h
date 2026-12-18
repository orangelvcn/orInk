#pragma once
#include "ink_engine.h"
#include "storage.h"

namespace ink {
inline constexpr float rad=3.14159265359f/180;
inline Pt operator+(Pt a,Pt b){return {a.x+b.x,a.y+b.y};}
inline Pt operator-(Pt a,Pt b){return {a.x-b.x,a.y-b.y};}
inline Pt operator*(Pt a,float k){return {a.x*k,a.y*k};}
inline Pt Pos(InkSample a){return {a.x,a.y};}
inline float Dot(Pt a,Pt b){return a.x*b.x+a.y*b.y;}
inline float Len(Pt a){return std::hypot(a.x,a.y);}
inline Pt Normal(Pt a){return {-a.y,a.x};}
inline Pt Axis(float angle){return {std::cos(angle*rad),std::sin(angle*rad)};}
inline Pt Center(D2D1_RECT_F r){return {(r.left+r.right)/2,(r.top+r.bottom)/2};}
inline D2D1_RECT_F Box(Pt a,Pt b){return {std::min(a.x,b.x),std::min(a.y,b.y),std::max(a.x,b.x),std::max(a.y,b.y)};}
inline bool Contains(D2D1_RECT_F r,Pt p){return p.x>=r.left && p.x<=r.right && p.y>=r.top && p.y<=r.bottom;}
// Match the deterministic grain on screen, in PNG files and on PDF pages.
template<class Visit> void ForEachChalkGrain(const Stroke& s,Visit emit) {
    if(s.samples.empty())return;
    unsigned seed=77;
    auto prev=Pos(s.samples.front());
    float distance=0;
    for(auto p:s.samples) {
        auto v=Pos(p)-prev;
        float length=Len(v);
        int n=(s.isSharpPoly || s.dashed)?int(std::clamp(length/std::max(.01f,s.baseWidth*.55f),1.f,2048.f)):1;
        for(int i=1;i<=n;++i) {
            float t=float(i)/n;
            if(s.dashed && std::fmod(distance+length*t,10*s.baseWidth)>6*s.baseWidth)continue;
            seed=1664525*seed+1013904223;
            float dx=(int(seed%257)-128)*.009f*p.r,dy=(int((seed>>9)%257)-128)*.009f*p.r;
            emit(prev+v*t+Pt{dx,dy},p.r*.34f);
        }
        prev=Pos(p);distance+=length;
    }
}
inline bool Transform(Stroke& s,Pt origin,Pt dest,float k,float angle) {
    Pt u=Axis(angle);
    for(auto& q:s.samples) {
        Pt v=(Pos(q)-origin)*k;
        auto p=dest+u*v.x+Normal(u)*v.y;
        q={p.x,p.y,s.image?q.r:q.r*k};
        if(!(std::abs(p.x)<=1e9f && std::abs(p.y)<=1e9f && q.r>0 && q.r<=10000)) return false;
    }
    if(!s.image)s.baseWidth*=k;
    s.InvalidateGpu(); s.UpdateBounds();
    return s.baseWidth>0 && s.baseWidth<=10000;
}
inline Stroke Line(Pt a,Pt b,float width,uint32_t color,bool dash=false) {
    Stroke s;
    s.argb=color; s.baseWidth=width; s.isSharpPoly=true; s.dashed=dash;
    s.samples={{a.x,a.y,width/2},{b.x,b.y,width/2}}; s.UpdateBounds();
    return s;
}
inline void Arrow(std::vector<Stroke>& v,Pt a,Pt b,float w,uint32_t c) {
    Pt d=b-a;
    if(Len(d)<.01f) return;
    d=d*(std::min(Len(d)*.34f,5*w)/Len(d));
    auto wing=Line(b-d+Normal(d)*.48f,b,w,c);
    auto p=b-d-Normal(d)*.48f;
    wing.samples.push_back({p.x,p.y,w/2});
    wing.UpdateBounds(); v.push_back(std::move(wing));
}
inline std::vector<Stroke> Stamp(int id,Pt o,float z,uint32_t c) {
    std::vector<Stroke> v;
    auto pt=[&](float x,float y){return o+Pt{x,y}*(1/z);};
    auto line=[&](float x,float y,float u,float b,bool dash=false) {
        v.push_back(Line(pt(x,y),pt(u,b),2/z,c,dash));
    };
    auto arc=[&](float y,float rx,float ry,int start,int end,bool dash=false) {
        Stroke s; s.baseWidth=2/z; s.argb=c; s.isSharpPoly=true; s.dashed=dash;
        for(int i=start;i<=end;i+=5) {
            Pt u=Axis(float(i)),p=pt(rx*u.x,y+ry*u.y);
            s.samples.push_back({p.x,p.y,1/z});
        }
        s.UpdateBounds();v.push_back(std::move(s));
    };
    switch(id) {
    case 1:case 2:case 3:
        line(-152,0,152,0); Arrow(v,pt(-152,0),pt(152,0),2/z,c);
        for(int i=-5;i<=5;++i) line(i*25.f,0,i*25.f,-6);
        if(id!=2) {
            line(0,124,0,-124);Arrow(v,pt(0,124),pt(0,-124),2/z,c);
            for(int i=-4;i<=4;i++) if(i) line(0,i*25.f,6,i*25.f);
        }
        if(id==3)arc(0,100,100,0,360);
        break;
    case 4:
        for(float a:{-90.f,30.f}) {
            line(a,-25,a,95);line(a,-25,a+60,-85);line(a,95,a+60,35,a<0);
            line(a+60,-85,a+60,35,a<0);
        }
        line(-90,95,30,95);line(-90,-25,30,-25);line(-30,-85,90,-85);line(-30,35,90,35,true);
        break;
    case 5:
        line(-110,65,40,95);line(40,95,110,18);line(110,18,-110,65,true);
        line(-10,-105,-110,65);line(-10,-105,40,95);line(-10,-105,110,18);break;
    case 6:
        arc(-80,82,28,0,360);arc(80,82,28,0,180);arc(80,82,28,180,360,true);
        line(-82,-80,-82,80);line(82,-80,82,80);break;
    case 7:
        for(float t:{-90.f,0.f,90.f}) {line(t,-90,t,90,t==0);line(-90,t,90,t,t==0);}break;
    case 8:for(int i=0;i<4;i++)line(-180,i*36.f-54,180,i*36.f-54);break;
    case 9:line(0,-26,26,-26);line(26,-26,26,0);break;
    }
    return v;
}
inline void SwapEdit(Document& doc,UndoEntry& e) {
    UndoEntry removed;
    removed.indices=std::move(e.removeOnSwap);
    RemoveIndexedStrokes(doc.strokes,removed);
    RestoreIndexedStrokes(doc.strokes,e);
    e.removeOnSwap=std::move(e.indices);
    e.indices=std::move(removed.indices);
    e.savedStrokes=std::move(removed.savedStrokes);
    if(e.swapPages) {
        doc.pdfPages.swap(e.pages); doc.layout.swap(e.layout);
        for(auto& pg:e.pages) pg.bitmap.Reset();
    }
    doc.index.Invalidate();
}
inline bool CropImage(Stroke& s,D2D1_RECT_F r) {
    if(!s.image || s.samples.size()!=4) return false;
    auto& src=*s.image;
    Pt o=Pos(s.samples[0]),u=Pos(s.samples[1])-o,v=Pos(s.samples[3])-o;
    if(Len(u)<.001f || Len(v)<.001f) return false;
    float x=1,y=1,b=0,d=0;
    for(Pt p:{Pt{r.left,r.top},Pt{r.left,r.bottom},Pt{r.right,r.bottom},Pt{r.right,r.top}}) {
        float i=Dot(p-o,u)/Dot(u,u),j=Dot(p-o,v)/Dot(v,v);
        x=std::min(x,i);b=std::max(b,i);y=std::min(y,j);d=std::max(d,j);
    }
    auto px=[](float f,UINT n){return UINT(std::round(std::clamp(f,0.f,1.f)*n));};
    UINT l=px(x,src.w),t=px(y,src.h),h=px(d,src.h),w=px(b,src.w);
    if(w<=l || h<=t) return false;
    auto im=std::make_shared<BoardImage>();
    im->w=w-l;im->h=h-t;
    im->pixels.resize(im->w*im->h*4);
    for(UINT i=0;i<im->h;++i)
        memcpy(im->pixels.data()+4*im->w*i,src.pixels.data()+4*((t+i)*src.w+l),4*im->w);
    s.samples.clear();
    for(Pt f:{Pt{float(l),float(t)},Pt{float(w),float(t)},Pt{float(w),float(h)},Pt{float(l),float(h)}}) {
        auto p=o+u*(f.x/src.w)+v*(f.y/src.h); s.samples.push_back({p.x,p.y,1});
    }
    s.image=im;s.InvalidateGpu();s.UpdateBounds();return true;
}
} // namespace ink
