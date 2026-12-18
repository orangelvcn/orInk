// Render only the public drawing surface and public overlays into a separate swap chain.
void Renderer::ResetStudentDevice() {
    m_studentTarget.Reset();m_studentSwap.Reset();m_publicFrame.Reset();m_publicDirty=true;
}
void Renderer::Disconnect() {ResetStudentDevice();m_frozenFrame={};}

// Keep one CPU copy only while frozen, so a device reset cannot reveal the teacher view.
void Renderer::CacheFrozenFrame() {
    if(!m_publicFrame || !m_frozenFrame.pixels.empty())return;
    auto size=m_publicFrame->GetPixelSize();
    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                                       m_publicFrame->GetPixelFormat());
    ComPtr<ID2D1Bitmap1> cpu;
    if(FAILED(m_dc->CreateBitmap(size,nullptr,0,&props,&cpu)) ||
       FAILED(cpu->CopyFromBitmap(nullptr,m_publicFrame.Get(),nullptr)))return;
    BoardImage im{size.width,size.height,{}};
    try {im.pixels.resize(4ull*im.w*im.h);} catch(...) {return;}
    D2D1_MAPPED_RECT map{};
    if(FAILED(cpu->Map(D2D1_MAP_OPTIONS_READ,&map)))return;
    for(UINT y=0;y<im.h;++y)memcpy(im.pixels.data()+4ull*y*im.w,map.bits+size_t(y)*map.pitch,4*im.w);
    cpu->Unmap();m_frozenFrame=std::move(im);
}
void Renderer::PresentLesson(Document& doc,const RenderState& st) {
    auto& l=*st.lesson;
    if(!IsWindow(l.student))return;
    // Compare only what DrawLesson exposes to students. Keep the final clean
    // frame after a transient (laser, live pen, preview) finishes or is cancelled.
    bool dynamic=(!l.privateInk && (st.activeStroke || l.preview)) ||
                 (l.dragging && l.mode==Mode::Cover) || !l.beams.empty();
    bool spot=l.mode==Mode::Spot,laser=st.Cursor()==Nib::Laser;
    std::array<float,10> overlay={
        l.ruler?l.axis.x:0,l.ruler?l.axis.y:0,l.ruler?l.angle:0,float(l.ruler),
        spot?l.cursor.x:0,spot?l.cursor.y:0,spot?l.spotRadius:0,
        laser?st.hoverX:-1,laser?st.hoverY:-1,
        l.endTime && l.clockPublic?float(std::max(0.,std::ceil((l.endTime-l.now)/1000.))):-1
    };
    if(l.frozen) {
        m_publicDirty=true;
        CacheFrozenFrame();
        if(!l.repaintStudent && m_studentTarget)return;
    } else {
        m_frozenFrame={};
        if(!dynamic && !m_publicDirty && !l.repaintStudent && m_studentTarget && m_publicFrame &&
           overlay==m_publicOverlay && std::equal(l.covers.begin(),l.covers.end(),
              m_publicCovers.begin(),m_publicCovers.end(),[](auto a,auto b){
                  return a.left==b.left && a.right==b.right && a.top==b.top && a.bottom==b.bottom;
              }))return;
    }
    if(IsIconic(l.student)) return;
    RECT rc{};GetClientRect(l.student,&rc);
    UINT w=rc.right,h=rc.bottom;
    if(!w || !h) return;
    if(!m_studentSwap) {
        ComPtr<IDXGIAdapter> adapter;ComPtr<IDXGIFactory2> factory;
        if(FAILED(m_dxgiDevice->GetAdapter(&adapter)) || FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) return;
        DXGI_SWAP_CHAIN_DESC1 s{};
        s.Width=w;s.Height=h;s.Format=DXGI_FORMAT_B8G8R8A8_UNORM;s.SampleDesc.Count=1;
        s.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;s.BufferCount=2;
        s.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;s.Scaling=DXGI_SCALING_STRETCH;
        if(FAILED(factory->CreateSwapChainForHwnd(m_d3dDevice.Get(),l.student,&s,nullptr,nullptr,&m_studentSwap))) return;
        factory->MakeWindowAssociation(l.student,DXGI_MWA_NO_ALT_ENTER);
    }
    if(m_studentTarget) {
        auto old=m_studentTarget->GetPixelSize();
        if(old.width!=w || old.height!=h) {
            m_studentTarget.Reset();
            if(FAILED(m_studentSwap->ResizeBuffers(2,w,h,DXGI_FORMAT_UNKNOWN,0))) {ResetStudentDevice();return;}
        }
    }
    if(!m_studentTarget) {
        ComPtr<IDXGISurface> surface;
        auto p=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE));
        if(FAILED(m_studentSwap->GetBuffer(0,IID_PPV_ARGS(&surface))) ||
           FAILED(m_dc->CreateBitmapFromDxgiSurface(surface.Get(),&p,&m_studentTarget))) return;
    }
    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
    if(!l.frozen) {
        if(m_publicFrame && (m_publicFrame->GetPixelSize().width!=m_width ||
                             m_publicFrame->GetPixelSize().height!=m_height))m_publicFrame.Reset();
        if(!m_publicFrame && FAILED(m_dc->CreateBitmap({m_width,m_height},nullptr,0,&props,&m_publicFrame)))return;
        m_dc->SetTarget(m_publicFrame.Get());m_dc->BeginDraw();
        m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
        m_dc->Clear(D2D1::ColorF(.075f,.09f,.12f));
        m_dc->DrawBitmap(m_dryBitmap.Get());
        if(st.activeStroke && !l.privateInk) {
            m_dc->SetTransform(D2D1::Matrix3x2F(doc.camZ,0,0,doc.camZ,doc.camX,doc.camY));
            DrawSingleStroke(m_dc.Get(),*st.activeStroke);
            m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
        }
        DrawLesson(doc,st,false);
        auto draw=m_dc->EndDraw();m_dc->SetTarget(nullptr);
        if(FAILED(draw)){m_publicFrame.Reset();return;}
    } else if(!m_publicFrame && !m_frozenFrame.pixels.empty()) {
        auto& im=m_frozenFrame;
        m_dc->CreateBitmap({im.w,im.h},im.pixels.data(),4*im.w,&props,&m_publicFrame);
    }
    m_dc->SetTarget(m_studentTarget.Get());m_dc->BeginDraw();
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->Clear(D2D1::ColorF(.075f,.09f,.12f));
    if(m_publicFrame) {
        auto sz=m_publicFrame->GetSize();
        float k=std::min(w/sz.width,h/sz.height);
        float dx=(w-k*sz.width)/2,dy=(h-k*sz.height)/2;
        m_dc->DrawBitmap(m_publicFrame.Get(),D2D1::RectF(dx,dy,w-dx,h-dy));
    }
    HRESULT hr=m_dc->EndDraw();m_dc->SetTarget(nullptr);
#ifdef LESSON_TEST
    auto hook=l.frozen?onFrozenFrame:onPublicFrame;
    if(SUCCEEDED(hr) && hook)hook(*this);
#endif
    if(FAILED(hr) || FAILED(m_studentSwap->Present(0,0)))ResetStudentDevice();
    else {
        l.repaintStudent=false;
        if(!l.frozen){
            m_publicDirty=dynamic;
            m_publicOverlay=overlay;
            m_publicCovers=l.covers;
        }
    }
}

void Renderer::DrawLesson(Document& d,const RenderState& st,bool teacher) {
    auto& l=*st.lesson;
    auto dc=m_dc.Get();auto b=m_brush.Get();
    float s=m_dpiScale,W=float(m_width),H=float(m_height);
    D2D1_MATRIX_3X2_F base; dc->GetTransform(&base);
    auto cam=D2D1::Matrix3x2F(d.camZ,0,0,d.camZ,d.camX,d.camY)*base;
    auto ink=[&](uint32_t c,float a=1){b->SetColor(ArgbToD2D(c,a));return b;};
    auto point=[](Pt p){return D2D1::Point2F(p.x,p.y);};
    auto line=[&](Pt p,Pt q,float w,uint32_t c,float a=1) {dc->DrawLine(point(p),point(q),ink(c,a),w);};
    auto text=[&](const std::wstring& value,Pt p,float w,uint32_t c) {
        if(m_fontUi) dc->DrawText(value.c_str(),UINT32(value.size()),m_fontUi.Get(),
            D2D1::RectF(p.x-w/2,p.y-14*s,p.x+w/2,p.y+14*s),ink(c),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };
    auto chip=[&](float x,float y,float w,const std::wstring& t,uint32_t c) {
        dc->FillRoundedRectangle(D2D1::RoundedRect({x,y,x+w,y+30*s},15*s,15*s),ink(c,.96f));
        text(t,{x+w/2,y+15*s},w-8*s,0xffffffff);
    };
    dc->SetTransform(cam);
    auto cover=[&](D2D1_RECT_F r) {
        dc->FillRectangle(r,ink(0xff34344e,teacher?.74f:1));
        dc->DrawRectangle(r,ink(0xff9791ee),1.5f*s/d.camZ);
    };
    for(auto r:l.covers) cover(r);
    if(l.dragging && l.mode==Mode::Cover && l.CoverDrag(d.camZ,s)) cover(Box(l.down,l.last));
    if(l.preview && (teacher || !l.privateInk)) DrawSingleStroke(dc,*l.preview);
    if(teacher && l.pickingArea==2){
        dc->FillRectangle(l.questionArea,ink(ui::accent,.08f));
        dc->DrawRectangle(l.questionArea,ink(ui::deep),1.5f*s/d.camZ,m_dashStrokeStyle.Get());
    }
    if(teacher && l.dragging && l.mode==Mode::Solve){
        auto rect=Box(l.down,l.last);
        dc->FillRectangle(rect,ink(0xff7d57de,.10f));
        dc->DrawRectangle(rect,ink(0xffffffff),4*s/d.camZ);
        dc->DrawRectangle(rect,ink(0xff623abe),2*s/d.camZ);
    }
    if(teacher && l.dragging && l.mode==Mode::Crop)
        dc->DrawRectangle(Box(l.down,l.last),ink(0xff6b45cc),2*s/d.camZ,m_dashStrokeStyle.Get());
    if(teacher && l.mode==Mode::Vertex) {
        d.Query({-d.camX/d.camZ,-d.camY/d.camZ,(W-d.camX)/d.camZ,(H-d.camY)/d.camZ},
            [&](size_t,Stroke& a,bool,bool){
                if(!a.image && a.teacher==l.privateInk && a.isSharpPoly)
                    for(auto p:a.samples)dc->FillEllipse(D2D1::Ellipse({p.x,p.y},4*s/d.camZ,4*s/d.camZ),ink(ui::accent));
            });
    }
    if(teacher && l.dragging && l.mode==Mode::Cut) {
        for(size_t i=1;i<l.sweep.size();++i)
            line(l.sweep[i-1],l.sweep[i],st.eraserWidth*s/d.camZ,0xffec6074,.42f);
    }
    if(teacher && l.dragging && l.mode==Mode::Gap) {
        float h=std::max(1.f,l.last.y-l.down.y);
        dc->FillRectangle({-d.camX/d.camZ,l.down.y,(W-d.camX)/d.camZ,l.down.y+h},ink(0xff8563dc,.24f));
    }
    dc->SetTransform(base);
    if(l.mode==Mode::Spot) {
        // Fill an even-odd path with a circular opening.
        ComPtr<ID2D1PathGeometry> g;ComPtr<ID2D1GeometrySink> sink;
        if(SUCCEEDED(m_d2dFactory->CreatePathGeometry(&g)) && SUCCEEDED(g->Open(&sink))) {
            sink->BeginFigure({0,0},D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine({W,0});sink->AddLine({W,H});sink->AddLine({0,H});sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            for(int i=0;i<120;++i) {
                auto p=point(l.cursor+Axis(i*3.f)*(l.spotRadius*s));
                if(!i) sink->BeginFigure(p,D2D1_FIGURE_BEGIN_FILLED);else sink->AddLine(p);
            }
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);sink->Close();
            dc->FillGeometry(g.Get(),ink(0xff0c1022,.75f));
        }
    }
    if(l.ruler) {
        auto u=Axis(l.angle),v=Normal(u);
        auto pos=[&](float x,float y){return l.axis+u*(s*x)+v*(s*y);};
        line(pos(-235,19),pos(235,19),38*s,0xffd9d1fa,.74f);
        line(pos(-235,0),pos(235,0),1.5f*s,0xff59459e);
        for(int i=-45;i<=45;++i)line(pos(i*5.f,0),pos(i*5.f,i%10==0?14.f:i%5==0?10.f:5.f),s,0xff59459e);
        for(int i=0;i<=180;++i) {
            auto x=Axis(l.angle-i);
            line(l.axis+x*((i%10?91:82)*s),l.axis+x*(96*s),s,0xff6a52be,.83f);
            if(i%30==0)text(std::to_wstring(i),l.axis+x*(112*s),42*s,0xff6a52be);
        }
        auto p=pos(0,25);chip(p.x-35*s,p.y-15*s,70*s,std::to_wstring(int(l.angle))+L"°",0xff6645b8);
    }
    if(teacher && l.guide && st.activeStroke) {
        float y=l.guideStart.y;
        line({0,y},{W,y},s,ui::accent,.4f);
    }
    for(auto& beam:l.beams) {
        float alpha=beam.ended?float(std::clamp((1800-(l.now-beam.ended))/600.,0.,1.)):1;
        auto px=[&](Pt q){return q*d.camZ+Pt{d.camX,d.camY};};
        for(int pass=0;pass<2;++pass) {
            auto w=(pass?4:10)*s;
            for(size_t i=0;i<beam.points.size();++i) {
                auto p=px(beam.points[i]);float a=alpha*(pass?1.f:.19f);
                if(i) line(px(beam.points[i-1]),p,w,0xffff2747,a);
                dc->FillEllipse(D2D1::Ellipse(point(p),w/2,w/2),ink(0xffff2747,a));
            }
        }
    }
    if(l.endTime && (teacher || l.clockPublic)) {
        int left=int(std::max(0.,std::ceil((l.endTime-l.now)/1000.)));
        wchar_t t[24];swprintf_s(t,L"%02d:%02d",left/60,left%60);
        chip(W-108*s,H-106*s,90*s,t,left<=30?0xffb33146:0xff213446);
    }
    if(!teacher) {
        if(st.Cursor()==Nib::Laser)
            dc->FillEllipse(D2D1::Ellipse({st.hoverX,st.hoverY},4*s,4*s),ink(0xffff2848));
        return;
    }
    if(!l.label.empty()){
        const float available=m_zoomBarRect.right>0?m_zoomBarRect.left-24*s:W-28*s;
        bool above=available<(float(l.label.size())*14+32)*s;
        chip(14*s,H-(above?96:54)*s,std::min(W-28*s,(float(l.label.size())*14+32)*s),l.label,l.frozen?ui::danger:ui::navy);
    }
    if(auto panel=ThumbnailPanel(l)) {
        float y=panel->top;
        dc->FillRoundedRectangle(D2D1::RoundedRect(*panel,12*s,12*s),ink(ui::navy,.96f));
        for(auto& pg:l.thumbs) {
            if(y+154*s>H-64*s)break;
            float k=std::min(144*s/pg.w,120*s/pg.h);
            dc->SetTransform(D2D1::Matrix3x2F(k,0,0,k,90*s-(pg.x+pg.w/2)*k,y+6*s-pg.y*k)*base);
            dc->FillRectangle({pg.x,pg.y,pg.x+pg.w,pg.y+pg.h},ink(0xffffffff));DrawPage(dc,pg);
            dc->SetTransform(base);text(std::to_wstring(l.thumbStart+int(&pg-l.thumbs.data())+1),{90*s,y+139*s},120*s,0xffffffff);
            y+=154*s;
        }
    }

}
