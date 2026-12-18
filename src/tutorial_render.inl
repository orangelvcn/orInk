// Drawn after the teacher's HUD. No document pixels participate in the tutorial art.
void Renderer::DrawTutorial(const Tutorial& t,const KeyMap* keys) {
    if(!t.Visible()||!m_dwrite)return;
    using namespace ui;
    auto dc=m_dc.Get();
    TutorialLayout layout(float(m_width),float(m_height),m_dpiScale);
    auto color=[&](uint32_t c,float alpha=1.f){
        m_brush->SetColor(ArgbToD2D(c,alpha));return m_brush.Get();
    };
    dc->FillRectangle({0,0,float(m_width),float(m_height)},color(0xff201934,.44f));
    float k=layout.scale,w=layout.width,h=layout.height,x=layout.body;
    dc->SetTransform(D2D1::Matrix3x2F(k,0,0,k,layout.x,layout.y));
    auto box=[&](D2D1_RECT_F r,float radius,uint32_t fill,float alpha=1.f){
        dc->FillRoundedRectangle(D2D1::RoundedRect(r,radius,radius),color(fill,alpha));
    };
    auto border=[&](D2D1_RECT_F r,float radius,uint32_t c,float weight=1.f){
        dc->DrawRoundedRectangle(D2D1::RoundedRect(r,radius,radius),color(c),weight);
    };
    auto stroke=[&](float x1,float y1,float x2,float y2,float weight,uint32_t c,float alpha=1.f){
        dc->DrawLine({x1,y1},{x2,y2},color(c,alpha),weight,m_sharpStrokeStyle.Get());
    };
    auto dot=[&](float a,float b,float radius,uint32_t c){
        dc->FillEllipse(D2D1::Ellipse({a,b},radius,radius),color(c));
    };
    auto font=[&](float size,bool bold=false,LPCWSTR family=L"Microsoft YaHei UI"){
        ComPtr<IDWriteTextFormat> fmt;
        m_dwrite->CreateTextFormat(family,nullptr,bold?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,size,L"zh-CN",&fmt);
        if(fmt){
            fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
        return fmt;
    };
    auto title=font(25,true),regular=font(14),strong=font(15,true),caption=font(13),brand=font(18,true,L"Segoe UI");
    auto text=[&](const std::wstring& value,float a,float b,float width,const auto& fmt,uint32_t c,bool center=false){
        if(!fmt)return;
        fmt->SetTextAlignment(center?DWRITE_TEXT_ALIGNMENT_CENTER:DWRITE_TEXT_ALIGNMENT_LEADING);
        dc->DrawText(value.c_str(),UINT32(value.size()),fmt.Get(),{a,b-19,a+width,b+19},color(c),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };
    for(int i=10;i>0;--i){
        float j=float(i);
        box({-j,5-j,w+j,h+5+j},20+j,0xff231641,.017f);
    }
    box({0,0,w,h},20,white);
    struct Tip {LPCWSTR key,heading,body;};
    struct Page {LPCWSTR name,title;Tip tips[3];};
    static constexpr Page pages[]={
        {L"自由书写",L"从第一笔开始",{
            {L"1 – 4",L"直接落笔",L"数字键换色，按 E 擦整笔，按 B 回笔。"},
            {L"笔侧键",L"按住快划，松开执行",L"左撤销，右重做，上回笔，下橡皮。"},
            {L"空格",L"移动画布",L"按住空格拖动，Ctrl 加滚轮缩放。"}}},
        {L"讲义与编辑",L"把题目放上画布",{
            {L"Ctrl+O",L"导入 PDF 讲义",L"按 F6 看缩略图，Page Up / Down 翻页。"},
            {L"Ctrl+V",L"粘贴截图",L"从剪贴板贴入题目，按 S 套索选中后拖动。"},
            {L"Ctrl+Z",L"撤销上一步",L"板书会自动保存。用「文件」另存或导出。"}}},
        {L"直播教学",L"只分享学生画面",{
            {L"F8",L"打开学生窗口",L"在会议中只共享这个窗口，避免暴露桌面。"},
            {L"F9",L"冻结学生画面",L"备课或翻页预览时暂停同步，再按一次恢复。"},
            {L"F10",L"切换私人层",L"私人笔迹仅老师可见，仍会保存在板书里。"}}},
        {L"AI 解题",L"框住题目，查看解析",{
            {L"Ctrl+Q",L"连接模型",L"在面板配置接口，框题请避开个人信息。"},
            {L"Q / F7",L"框选并发送",L"侧键划向「框题」，松笔发送公开内容。"},
            {L"画图",L"把函数画出来",L"输入绘图要求，核对示意图后插入当前层。"}}}
    };
    auto& page=pages[t.page];
    static const KeyMap defaults;
    const bool custom=keys && keys->slots!=defaults.slots;
    if(layout.illustrated){
        constexpr uint32_t lavender=0xffcbb8ff,amber=0xffffce7e,light=0xfff6f2ff;
        box({12,12,298,h-12},14,navy);
        for(float i=43;i<290;i+=22)for(float j=92;j<365;j+=22)dot(i,j,.95f,0xff574d80);
        // InkStudio nib and wordmark.
        box({36,37,68,69},9,lavender);
        stroke(45,60,57,46,4,navy);stroke(50,60,60,60,2.1f,navy);
        text(L"InkStudio",79,52,180,brand,white);
        auto math=font(28,false,L"Cambria Math");
        auto curve=[&](float a,float b,float size,uint32_t c){
            for(int i=0;i<88;++i){
                float u=i/88.f,v=(i+1)/88.f;
                stroke(a+u*size,b-u*u*size,a+v*size,b-v*v*size,2.8f,c);
            }
        };
        if(t.page==0){
            text(L"y = x²",52,142,145,math,light);
            stroke(63,306,247,306,1.4f,light,.6f);
            stroke(87,327,87,189,1.4f,light,.6f);
            curve(87,306,133,lavender);
            dot(183,237,5,amber);
            stroke(57,170,137,165,3,amber);
            stroke(145,262,208,199,12,light);
            stroke(148,265,211,202,4,lavender);
            stroke(145,262,136,271,6,amber);
            stroke(196,209,204,217,3,deep);
        }else if(t.page==1){
            box({80,109,240,319},10,0xff8572bf);
            box({66,125,226,335},10,white);
            box({86,147,128,154},3,accent);
            for(int i=0;i<3;i++)box({86,174+14.f*i,206-16.f*i,178+14.f*i},2,line);
            stroke(91,288,146,224,2.6f,deep);stroke(146,224,193,288,2.6f,deep);stroke(91,288,193,288,2.6f,deep);
            stroke(146,225,146,288,1.6f,accent);
            stroke(92,311,196,308,6,amber);
            dot(146,224,4,accent);
        }else if(t.page==2){
            border({51,133,244,266},10,lavender,3);
            stroke(147,266,147,292,4,lavender);stroke(112,292,182,292,4,lavender);
            text(L"a² + b² = c²",55,194,186,math,light,true);
            stroke(91,225,199,221,3,amber);
            box({163,234,261,318},10,white);
            box({172,243,252,292},5,deep);
            stroke(188,269,204,279,3,lavender);stroke(204,279,235,256,3,lavender);
            dot(211,305,3,accent);
        }else{
            for(float i=0;i<112;i++){
                float u=i/112.f;
                stroke(98+i,275-i,98+i,275-i*u,1.5f,lavender,.62f);
            }
            curve(98,275,112,lavender);stroke(98,275,210,163,2.8f,amber);
            dot(98,275,4,light);dot(210,163,4,light);
            for(float a:{63.f,245.f})for(float b:{128.f,310.f}){
                stroke(a,b,a+(a<100?24:-24),b,3,light);stroke(a,b,a,b+(b<200?24:-24),3,light);
            }
        }
        text(custom?L"文件菜单可重看教程":L"按 F1 随时重看教程",37,397,245,caption,lavender);
    }
    const float head=layout.illustrated?43.f:33.f;
    text(L"使用教程   /   "+std::wstring(page.name),x,head,245,strong,deep);
    text(page.title,x,head+58,w-x-20,title,ink);
    float row=layout.illustrated?164.f:138.f;
    using K=KeyMap;
    constexpr int ids[][3]={{0,0,0},{K::ImportBook,K::PasteAny,K::BackStep},{K::Project,K::Freeze,K::Private},{K::ShowAi,K::SolveQuestion,0}};
    int tip=0;
    for(auto& info:page.tips){
        int id=ids[t.page][tip];
        std::wstring label=info.key,body=info.body;
        if(custom){
            if(id){
                label=keys->Label(id);
                if(label.size()>7)label=label.substr(0,label.find(L" / "));
                if(label.empty() || label.size()>7)label=L"菜单";
            }
            if(t.page==0 && !tip){label=L"工具栏";body=L"点选笔色、橡皮或普通笔后，在画布落笔。";}
            if(t.page==1 && !tip)body=L"用缩略图浏览讲义，点按页面跳转。";
            if(t.page==1 && tip==1)body=L"从剪贴板贴入题目，套索选中后拖动。";
        }
        ++tip;
        box({x,row-10,x+62,row+22},8,soft);
        text(label,x,row+6,62,label.size()>5?caption:strong,deep,true);
        text(info.heading,x+78,row,285,strong,ink);
        text(body,x+78,row+24,w-x-90,caption,muted);
        row+=layout.illustrated?70:62;
    }
    stroke(x,h-86,w-26,h-86,1,line);
    text(std::to_wstring(t.page+1)+L" / 4",x,h-45,48,caption,muted);
    for(int i=0;i<4;++i){
        float a=x+46+i*16.f;
        box({a,h-47,a+11,h-43},2,i<=t.page?accent:line);
    }
    auto button=[&](int id,D2D1_RECT_F r,LPCWSTR label){
        const bool hot=t.hover==id,held=hot&&t.down==id;
        if(!id)box(r,10,held?ui::pressed:hot?bright:accent);
        else if(hot)box(r,9,held?soft:ui::hover);
        if(t.focus==id)border({r.left-3,r.top-3,r.right+3,r.bottom+3},12,accent,1.5f);
        text(label,r.left,(r.top+r.bottom)/2,r.right-r.left,id==0?strong:regular,id?muted:white,true);
    };
    button(2,layout.skip,t.page==3?L"关闭":L"跳过教程");
    if(t.page)button(1,layout.back,L"上一步");
    button(0,layout.next,t.page==3?L"开始书写":L"下一步  →");
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
}
