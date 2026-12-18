#pragma once
#include "shortcuts.h"

namespace ink {
// Only explicit startup preferences are persisted. Unset fields follow normal startup.
struct PenDefaults {
    int color=-1,pen=-1,theme=-1,pressure=-1,hold=-1,guide=-1;
    float width[4]{};
    bool Valid() const {
        for(float w:width)if(w!=0 && !(w>=1 && w<=60))return false;
        return color>=-1 && color<4 && pen>=-1 && pen<3 && theme>=-1 && theme<3 &&
            pressure>=-1 && pressure<=1 && hold>=-1 && hold<=1 && guide>=-1 && guide<=1;
    }
    bool operator==(const PenDefaults&) const=default;
};
struct AgentView {
    uint64_t revision=0;
    float x=0,y=0,w=0,h=0,zoom=0;
    int theme=0,page=0;
    bool operator==(const AgentView&)const=default;
    D2D1_RECT_F Box()const{return {x,y,x+w,y+h};}
};
struct PlayState {
    std::vector<size_t> order;
    std::vector<unsigned char> hidden;
    size_t position=0;
    bool paused=false,ordered=false;
    std::vector<size_t> steps;
    double next=0;
    bool Active()const{return !order.empty();}
};
struct AgentPreview:Tutorial {
    bool external=false,write=false,privateInk=false;
    KeyMap keys;
    PenDefaults patch;
    std::shared_ptr<const BoardImage> card;
    enum {Reject=1,Apply};
    static constexpr ULONG_PTR tag=0x494e4b41;
};
struct AgentLayout {
    float x,y,w=684,h,scale;
    AgentLayout(float width,float height,float dpi,const AgentPreview& a){
        h=a.card->h*.5f+158;
        scale=std::min({dpi,width/(w+24),height/(h+24)});
        x=std::floor((width-w*scale)*.5f);y=std::floor((height-h*scale)*.5f);
    }
    D2D1_RECT_F Button(int id)const{
        float left=id==AgentPreview::Reject?440.f:540.f;
        return {left,h-58,left+(id==AgentPreview::Reject?88:122),h-19};
    }
    int Hit(float sx,float sy)const{
        for(auto id:{AgentPreview::Reject,AgentPreview::Apply}){
            auto r=Button(id);float u=(sx-x)/scale,v=(sy-y)/scale;
            if(u>=r.left && u<=r.right && v>=r.top && v<=r.bottom)return id;
        }
        return -1;
    }
};
}
