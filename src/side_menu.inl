// Teacher-only overlay, in logical pixels. The wheel uses the same angles as WheelPoint.
void Renderer::DrawSideMenu(const Lesson& l){
    using Phase=Lesson::SideMode;
    if(!m_fontUi || !m_fontSmall || !m_fontToast)return;
    constexpr uint32_t light=0xfff9f6ff,dim=0xff63528c,deep=0xff392565;
    const float s=m_dpiScale;
    auto dc=m_dc.Get();
    auto ink=[&](uint32_t c,float a=1.f){m_brush->SetColor(ArgbToD2D(c,a));return m_brush.Get();};
    auto box=[&](float x,float y,float w,float h,float r,uint32_t c,float a=1.f){
        auto b=D2D1::RoundedRect({x-w/2,y-h/2,x+w/2,y+h/2},r,r);
        dc->FillRoundedRectangle(b,ink(c,a));return b;
    };
    auto panel=[&](float w,float h,float r,bool dashed=false){
        for(int i=4;i>0;--i)box(0,3,w+4*i,h+4*i,r+2*i,0xff462598,.019f);
        auto b=box(0,0,w,h,r,0xfff0eaff,.83f);
        if(dashed)dc->DrawRoundedRectangle(b,ink(0xff9876df,.85f),1.2f,m_dashStrokeStyle.Get());
        else dc->DrawRoundedRectangle(b,ink(0xffb9a3eb,.82f),1.2f);
    };
    auto text=[&](LPCWSTR t,float x,float y,float w,IDWriteTextFormat* font,uint32_t c){
        dc->DrawText(t,UINT32(wcslen(t)),font,{x-w/2,y-12*s,x+w/2,y+12*s},ink(c),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };
    auto line=[&](Pt a,Pt b,float size,uint32_t c){
        dc->DrawLine({a.x,a.y},{b.x,b.y},ink(c),size,m_sharpStrokeStyle.Get());
    };
    auto dot=[&](Pt a,float r,uint32_t c){dc->FillEllipse(D2D1::Ellipse({a.x,a.y},r,r),ink(c));};
    auto circle=[&](Pt a,float r,float w,uint32_t c){
        dc->DrawEllipse(D2D1::Ellipse({a.x,a.y},r,r),ink(c),w);
    };
    auto setView=[&](Pt origin,float scale){
        dc->SetTransform(D2D1::Matrix3x2F(scale,0,0,scale,origin.x,origin.y));
    };
    if(l.sideMode!=Phase::Menu || l.AwaitingLift()){
        static constexpr LPCWSTR labels[]={L"松开取消",L"撤销",L"重做",L"普通笔",L"整笔橡皮"};
        static constexpr Pt directions[]={{0,0},{-1,0},{1,0},{0,-1},{0,1}};
        const bool ended=l.AwaitingLift(),pending=l.sideMode==Phase::Pending;
        const int id=int(l.swipe);
        const float k=l.SwipeScale(float(m_width),float(m_height),s);
        const auto rect=l.SwipeArea(float(m_width),float(m_height),s);
        const Pt center={(rect.left+rect.right)/2,(rect.top+rect.bottom)/2};
        setView(center,k);
        panel((rect.right-rect.left)/k,(rect.bottom-rect.top)/k,21,true);
        // Put the header below the stroke near the top edge. Keep both ends
        // inside the panel even when a captured pointer leaves the window.
        const bool flip=std::min(l.down.y,l.cursor.y)<rect.top+80*k &&
                        rect.bottom-std::max(l.down.y,l.cursor.y)>70*k;
        Pt header={center.x,flip?rect.bottom-33*k:rect.top+33*k};
        auto inside=[&](Pt p){
            return Pt{std::clamp(p.x,rect.left+20*k,rect.right-20*k),
                      std::clamp(p.y,rect.top+(flip?20:64)*k,rect.bottom-(flip?64:20)*k)};
        };
        Pt a=inside(l.down),b=inside(l.cursor);
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
        const uint32_t color=ended?0xff9379c2:ui::accent;
        line(a,b,6*k,light);line(a,b,2.6f*k,color);
        dot(a,5*k,light);circle(a,4.5f*k,2*k,color);
        dot(b,6*k,color);circle(b,6*k,1.6f*k,light);
        setView(header,k);
        box(-93,0,32,32,10,ui::deep);
        Pt c={-93,0};
        if(ended || pending){
            if(ended){
                // Raised nib above a baseline.
                line(c+Pt{-7,8},c+Pt{7,8},1.7f,light);
                line(c+Pt{0,3},c+Pt{0,-9},2.1f,light);
                line(c+Pt{-5,-4},c+Pt{0,-9},2.1f,light);
                line(c+Pt{5,-4},c+Pt{0,-9},2.1f,light);
            }else for(int i=1;i<=4;++i)dot(c+directions[i]*6,2,light);
        }else if(id){
            Pt u=directions[id],n={-u.y,u.x},end=c+u*8;
            line(c-u*8,end,2.4f,light);
            line(end,end-u*6+n*6,2.4f,light);line(end,end-u*6-n*6,2.4f,light);
        }else{
            line(c+Pt{-5,-5},c+Pt{5,5},2.3f,light);line(c+Pt{-5,5},c+Pt{5,-5},2.3f,light);
        }
        auto title=ended?(l.guard.Contact()?L"请抬笔":L"手势结束"):pending?L"手势区":labels[id];
        auto tip=ended?(l.guard.Contact()?L"已暂停书写和擦除":L"已保护手势区"):
                 pending?L"快划操作 · 长按菜单":id?L"松开执行 · 回划取消":L"沿上下左右划动";
        setView(header,k/s);
        text(title,-37*s,0,76*s,m_fontToast.Get(),deep);
        text(tip,59*s,0,120*s,m_fontSmall.Get(),dim);
    }else{
        const float k=l.wheelScale;
        setView(l.hub,k);
        panel(286,280,30);
        circle({},65,1,0xffc4afea);
        if(l.sector>=0){
            auto u=Lesson::WheelDirection(l.sector);
            line(u*59,u*72,3,ui::accent);dot(u*65,4,ui::deep);
        }
        for(int i=0;i<int(std::size(l.wheel));++i){
            auto p=Lesson::WheelPosition(i);
            Pt center=l.hub+p*k;
            setView(center,k);
            const bool active=i==l.sector;
            uint32_t c=active?light:deep;
            box(0,0,46,46,12,active?ui::deep:ui::white,active?1.f:.62f);
            if(i==0 || i==1 || i==2 || i==7){
                uint32_t color=kPresets[i==0?0:i==1?2:i==2?3:1].argb;
                dot({0,-9},7,color);circle({0,-9},7,1.3f,active?light:0xffd3c6ec);
            }else if(i==3){
                dot({0,-9},3.5f,0xffff697e);
                for(int n=0;n<8;++n){auto v=Axis(n*45.f);line(Pt{0,-9}+v*6,Pt{0,-9}+v*8,1.4f,c);}
            }else if(i==4){
                dc->DrawEllipse(D2D1::Ellipse({0,-10},8,5),ink(c),1.7f);
                dot({-4,-6},2.2f,c);line({-4,-6},{-4,-2},1.6f,c);line({-4,-2},{2,-1},1.6f,c);
            }else if(i==5){
                line({-7,-8},{1,-16},1.8f,c);line({1,-16},{7,-10},1.8f,c);
                line({7,-10},{-1,-2},1.8f,c);line({-1,-2},{-7,-8},1.8f,c);
                line({-4,-11},{2,-5},1.8f,c);line({-1,-2},{8,-2},1.8f,c);
            }else if(i==6){
                line({-7,-12},{6,-12},1.9f,c);line({-7,-12},{-3,-16},1.9f,c);
                line({-7,-12},{-3,-8},1.9f,c);line({6,-12},{6,-4},1.9f,c);line({6,-4},{0,-4},1.9f,c);
            }else if(i==8){
                for(float x:{-1.f,1.f})for(float y:{-1.f,1.f}){
                    Pt corner{x*8,y*7-9};
                    line(corner,corner-Pt{x*4,0},1.8f,c);line(corner,corner-Pt{0,y*4},1.8f,c);
                }
                dot({0,-9},2.6f,c);
            }else{
                line({-7,-3},{4,-15},3.3f,c);line({-2,-3},{8,-3},1.7f,c);
            }
            setView(center,k/s);
            text(l.wheel[i].label,0,10*s,44*s,m_fontUi.Get(),c);
        }
        setView(l.hub,k/s);
        text(l.sector<0?L"选择工具":l.wheel[l.sector].label,0,-11*s,104*s,m_fontToast.Get(),deep);
        text(l.sector<0?L"松开取消":L"松开确认",0,12*s,104*s,m_fontSmall.Get(),dim);
    }
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
}
