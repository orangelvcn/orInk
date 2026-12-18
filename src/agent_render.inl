// The teacher approves the same pixels that will be inserted into the document.
std::shared_ptr<BoardImage> Renderer::MakeCard(const std::wstring& title,const std::wstring& body,bool writing){
    if(!Ready() || !m_dwrite)return {};
    ComPtr<ID2D1DeviceContext2> dc;
    if(FAILED(m_d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&dc)))return {};
    auto layout=[&](const std::wstring& s,float size,bool bold,float& height){
        ComPtr<IDWriteTextFormat> fmt;
        ComPtr<IDWriteTextLayout> result;
        DWRITE_TEXT_METRICS tm{};
        if(FAILED(m_dwrite->CreateTextFormat(L"Microsoft YaHei UI",nullptr,
            bold?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,size,L"zh-CN",&fmt)) ||
           FAILED(fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_CHARACTER)) ||
           FAILED(m_dwrite->CreateTextLayout(s.data(),UINT32(s.size()),fmt.Get(),1168,1024,&result)) ||
           FAILED(result->GetMetrics(&tm)) || tm.width>1170)return ComPtr<IDWriteTextLayout>{};
        height=std::ceil(tm.height);
        return result;
    };
    float top=0,h=0;
    auto head=layout(title,36,true,top);
    auto text=layout(body,writing?37.f:30.f,false,h);
    if(!head || !text || top+h>850)return {};
    auto im=std::make_shared<BoardImage>();im->w=1280;im->h=UINT(top+h)+106;
    const auto size=D2D1::SizeU(im->w,im->h);
    const auto pf=D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED);
    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,pf);
    ComPtr<ID2D1Bitmap1> target,cpu;
    ComPtr<ID2D1SolidColorBrush> brush;
    if(FAILED(dc->CreateBitmap(size,nullptr,0,&props,&target)) ||
       FAILED(dc->CreateSolidColorBrush(ArgbToD2D(ui::deep),&brush)))return {};
    dc->SetTarget(target.Get());dc->BeginDraw();dc->Clear(ArgbToD2D(ui::white));
    dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    dc->FillRoundedRectangle(D2D1::RoundedRect({31,37,39,top+23},4,4),brush.Get());
    dc->DrawTextLayout({56,30},head.Get(),brush.Get());
    brush->SetColor(ArgbToD2D(ui::line));
    dc->FillRectangle({54,top+46,1226,top+48},brush.Get());
    brush->SetColor(ArgbToD2D(0xff28243c));dc->DrawTextLayout({56,top+68},text.Get(),brush.Get());
    auto hr=dc->EndDraw();dc->SetTarget(nullptr);
    props.bitmapOptions=D2D1_BITMAP_OPTIONS_CPU_READ|D2D1_BITMAP_OPTIONS_CANNOT_DRAW;
    if(FAILED(hr) || FAILED(dc->CreateBitmap(size,nullptr,0,&props,&cpu)) ||
       FAILED(cpu->CopyFromBitmap(nullptr,target.Get(),nullptr)))return {};
    im->pixels.resize(4ull*im->w*im->h);
    D2D1_MAPPED_RECT map{};
    if(FAILED(cpu->Map(D2D1_MAP_OPTIONS_READ,&map)))return {};
    for(UINT y=0;y<im->h;++y)memcpy(im->pixels.data()+4ull*y*im->w,map.bits+size_t(y)*map.pitch,4*im->w);
    cpu->Unmap();return im;
}

void Renderer::DrawProposal(const AgentPreview& a){
    using namespace ui;
    AgentLayout l(float(m_width),float(m_height),m_dpiScale,a);
    auto& im=*a.card;
    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
    ComPtr<ID2D1Bitmap1> bitmap;
    auto dc=m_dc.Get();
    auto brush=[&](uint32_t c,float alpha=1.f){m_brush->SetColor(ArgbToD2D(c,alpha));return m_brush.Get();};
    auto round=[&](D2D1_RECT_F r,float radius,uint32_t c){
        dc->FillRoundedRectangle(D2D1::RoundedRect(r,radius,radius),brush(c));
    };
    auto label=[&](std::wstring_view t,D2D1_RECT_F box,float size,uint32_t c,bool center=false){
        ComPtr<IDWriteTextFormat> fmt;
        if(FAILED(m_dwrite->CreateTextFormat(L"Microsoft YaHei UI",nullptr,
            size>13?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,size,L"zh-CN",&fmt)))return;
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if(center)fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        dc->DrawText(t.data(),UINT(t.size()),fmt.Get(),box,brush(c),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };
    dc->FillRectangle({0,0,float(m_width),float(m_height)},brush(0xff211c38,.4f));
    dc->SetTransform(D2D1::Matrix3x2F(l.scale,0,0,l.scale,l.x,l.y));
    round({0,0,l.w,l.h},20,0xfff8f6ff);
    label(a.write?L"写入画板":L"检查设置",{23,13,300,49},21,ink);
    round({526,19,662,48},12,soft);
    label(a.external?L"本机 Agent 提议":L"AI 助手提议",{526,19,662,48},13,deep,true);
    label(a.write?(a.privateInk?L"目标为私人层，仅教师可见":L"目标为公开层，学生同步后可见"):
        L"确认后立即应用并保存为当前 Windows 用户的偏好",{24,47,657,71},13,muted);
    bool ok=SUCCEEDED(dc->CreateBitmap({im.w,im.h},im.pixels.data(),im.w*4,&props,&bitmap));
    if(ok){
        dc->DrawBitmap(bitmap.Get(),{22,80,662,l.h-78},1,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        dc->DrawRectangle({22,80,662,l.h-78},brush(line));
    }else label(L"无法显示预览，请取消并重试",{22,80,662,l.h-78},16,danger,true);
    label(a.write?L"插入后可拖动、缩放和撤销    ·    Esc 取消":L"请核对改动    ·    Esc 取消",
          {24,l.h-58,435,l.h-19},13,muted);
    for(auto id:{AgentPreview::Reject,AgentPreview::Apply}){
        if(id==AgentPreview::Apply && !ok)continue;
        auto box=l.Button(id);bool primary=id==AgentPreview::Apply,hot=a.hover==id;
        round(box,10,primary?(hot?bright:deep):hot?soft:white);
        if(!primary || a.focus==id)dc->DrawRoundedRectangle(D2D1::RoundedRect(box,10,10),brush(a.focus==id?accent:line),2);
        label(!primary?L"取消":a.write?L"插入题卡":L"应用设置",box,14,primary?white:ink,true);
    }
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
}
