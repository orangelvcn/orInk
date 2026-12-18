#pragma once
#include "geometry.h"
namespace ink {
enum class Mode { Write, Laser, Cover, Spot, Cut, Stamp, Gap, Crop, Vertex, Line, Solve };
struct Beam { std::vector<Pt> points; double ended=0; };
struct Lesson {
    Mode mode=Mode::Write;
    int pickingArea=0;
    D2D1_RECT_F questionArea{};
    std::vector<Beam> beams;
    std::vector<D2D1_RECT_F> covers;
    std::vector<PdfPageItem> thumbs;
    int thumbStart=-1,thumbPick=-1;
    bool repaintStudent=true;
    bool frozen=false,privateInk=false,guide=false,ruler=false,clockPublic=true,radial=false;
    bool dragging=false,guideSnap=false,moveRuler=false;
    int theme=0,pen=0,arrows=0,stamp=1,sector=-1;
    bool dash=false;
    float angle=0,angleRaw=0,spotRadius=140;
    Pt axis{},down{},last{},cursor{},hub{},guideStart{},rulerStart{};
    HWND student=nullptr;
    double endTime=0,now=0;
    std::wstring label;
    std::vector<Pt> sweep;
    std::optional<Stroke> preview;
    size_t edit=SIZE_MAX,vertex=0;
    bool showPrivate=true,hoverBarrel=false;
    bool CoverTap(float zoom,float dpi) const {return Len(last-down)*zoom<=10*dpi;}
    bool CoverDrag(float zoom,float dpi) const {
        return !CoverTap(zoom,dpi) && std::min(std::abs(last.x-down.x),std::abs(last.y-down.y))*zoom>3*dpi;
    }
    void Tick(double time) {
        now=time;
        std::erase_if(beams,[&](const Beam& b){return b.ended && time-b.ended>=1800;});
    }
    void Turn(float change) {
        angleRaw=std::remainder(angleRaw+change,360.f);angle=angleRaw;
        for(int n:{0,30,45,60,90,120,135,150,180})
            if(std::abs(std::abs(angleRaw)-n)<4) angle=std::copysign(float(n),angleRaw);
    }
    Pt Project(Pt p) const {auto u=Axis(angle);return axis+u*Dot(p-axis,u);}
    bool Near(Pt p,float dpi) const {
        return ruler && Len(p-Project(p))<=14*dpi && std::abs(Dot(p-axis,Axis(angle)))<235*dpi;
    }
    static constexpr LPCWSTR templates[]={L"直角坐标系",L"数轴",L"单位圆",L"正方体",L"三棱锥",L"圆柱",L"田字格",L"四线三格",L"直角标记"};
    // Logical button centers are the single source for drawing and picking.
    struct WheelItem {Pt center;LPCWSTR label;};
    static constexpr WheelItem wheel[]={
        {{0,-105},L"黑笔"},{{96,-50},L"红笔"},{{105,0},L"荧光"},{{74,74},L"激光"},
        {{0,105},L"套索"},{{-74,74},L"橡皮"},{{-105,0},L"撤销"},{{-96,-50},L"紫笔"},
        {{-53,-100},L"框题"},{{53,-100},L"回笔"}
    };
    enum class SideMode { Pending, Swipe, Menu };
    enum class Swipe { None, Left, Right, Up, Down };
    static constexpr UINT holdMs=280;
    SideMode sideMode=SideMode::Pending;
    Swipe swipe=Swipe::None;
    float wheelScale=1;
    double menuAt=0;
    // A barrel release can precede tip-up. Track the physical contact separately
    // from command dispatch, including drivers that map the barrel to right-click.
    struct SideGuard {
        UINT32 pen=0;
        bool mouse=false;
        double until=0;
        bool Contact() const {return pen || mouse;}
        bool Active() const {return Contact() || until>0;}
    } guard;
    bool AwaitingLift() const {return !radial && guard.Active();}
    static float SwipeScale(float w,float h,float dpi){return std::min({dpi,w/292.f,h/180.f});}
    D2D1_RECT_F SwipeArea(float w,float h,float dpi) const {
        const float s=SwipeScale(w,h,dpi);
        const float bw=std::min(w-12*s,std::max(264*s,std::abs(down.x-cursor.x)+88*s));
        const float bh=std::min(h-12*s,std::max(150*s,std::abs(down.y-cursor.y)+124*s));
        const float x=std::clamp((down.x+cursor.x-bw)/2,6*s,std::max(6*s,w-bw-6*s));
        const float y=std::clamp((down.y+cursor.y-bh)/2-22*s,6*s,std::max(6*s,h-bh-6*s));
        return {x,y,x+bw,y+bh};
    }

    static Pt WheelPosition(int i){return wheel[i].center;}
    static Pt WheelDirection(int i){
        auto p=WheelPosition(i);return p*(1.f/Len(p));
    }
    void SidePoint(Pt p,float dpi,double time) {
        cursor=p;
        Pt v=p-down;
        if(sideMode==SideMode::Pending){
            if(time>=menuAt)sideMode=SideMode::Menu;
            else if(Len(v)>=14*dpi)sideMode=SideMode::Swipe;
            else return;
        }
        if(sideMode==SideMode::Menu){
            // An edge shift can put a cell right under the resting nib.
            if(Len(v)<14*dpi){sector=-1;return;}
            WheelPoint(p,wheelScale);
            return;
        }
        // A diagonal or a short stroke is not a command. Returning to the origin cancels.
        swipe=Swipe::None;
        float x=std::abs(v.x),y=std::abs(v.y);
        if(std::max(x,y)<35*dpi)return;
        if(x>1.35f*y)swipe=v.x<0?Swipe::Left:Swipe::Right;
        if(y>1.35f*x)swipe=v.y<0?Swipe::Up:Swipe::Down;
    }
    void WheelPoint(Pt p,float dpi) {
        auto v=p-hub;
        sector=-1;
        if(Len(v)<25*dpi)return;
        auto dir=v*(1/Len(v));
        float best=0;
        for(int i=0;i<int(std::size(wheel));++i){
            Pt delta=v-WheelPosition(i)*dpi;
            if(std::max(std::abs(delta.x),std::abs(delta.y))<=23*dpi){sector=i;return;}
            float score=Dot(dir,WheelDirection(i));
            // Keep the original diagonal shortcuts at the two near-ties.
            if(score>best+.003f){best=score;sector=i;}
        }
    }
    void ResetTransient() {
        // The tip belongs to the input device, even if a PDF finishes loading mid-lift.
        covers.clear();beams.clear();thumbs.clear();thumbPick=thumbStart=-1;
        privateInk=false;preview.reset();sweep.clear();mode=Mode::Write;
        dragging=guideSnap=moveRuler=radial=hoverBarrel=false;showPrivate=true;
        if(student) frozen=true;
    }
};
inline uint32_t BoardColor(uint32_t c,int theme) {
    if(!theme) return c;
    if(c==kPresets[0].argb || c==0xff000000) return 0xfff1f7ed;
    if(c==0xff224da8)return 0xff91b9ff;
    if(c==kPresets[1].argb) return 0xffc0aeff;
    if(c==kPresets[2].argb) return 0xffff9183;
    return c;
}
inline bool IsDark(int theme,const Document& d){return theme && d.pdfPath.empty();}
} // namespace ink
