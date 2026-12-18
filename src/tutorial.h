#pragma once
#include "ink_types.h"
#include <algorithm>

namespace ink {
namespace ui {
constexpr uint32_t ink=0xff3d3854,muted=0xff69627f,line=0xffe3def2,
    accent=0xff7d57de,deep=0xff6b45cc,soft=0xffede6ff,hover=0xfff2f0fc,
    bright=0xff8a61eb,pressed=0xff5938b8,outline=0xff8c63e6,
    navy=0xff39325f,danger=0xffb73545,white=0xffffffff;
}

// Geometry is in logical pixels. The same transform is used for drawing and hit testing.
struct TutorialLayout {
    float scale,x,y,width,height,body;
    bool illustrated;
    D2D1_RECT_F next,back,skip;
    TutorialLayout(float w,float h,float dpi){
        illustrated=w>=700*dpi && h>=425*dpi;
        width=illustrated?740.f:418.f;
        height=illustrated?448.f:408.f;
        body=illustrated?332.f:24.f;
        scale=std::min({dpi,w/(width+24),h/(height+24)});
        x=std::floor((w-width*scale)*.5f);y=std::floor((h-height*scale)*.5f);
        next={width-144,height-66,width-26,height-24};
        back={width-238,height-66,width-154,height-24};
        float header=illustrated?43.f:33.f;
        skip={width-110,header-18,width-20,header+18};
    }
    int Hit(float px,float py,int page) const {
        float u=(px-x)/scale,v=(py-y)/scale;
        auto in=[&](D2D1_RECT_F b){return u>=b.left && u<=b.right && v>=b.top && v<=b.bottom;};
        if(in(next))return 0;
        if(in(back)&&page>0)return 1;
        return in(skip)?2:-1;
    }
};
struct Tutorial {
    int page=-1,hover=-1,down=-1,focus=-1;
    UINT32 pointer=0;
    bool mouse=false,restorePanel=false,pendingToast=false;
    bool Visible()const{return page>=0;}
    bool Captured()const{return mouse||pointer;}
    void Release(){pointer=0;mouse=false;hover=down=-1;}
};
}
