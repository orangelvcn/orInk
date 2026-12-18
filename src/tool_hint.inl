// The badge is a read-only part of the teacher HUD. Tool dispatch stays in the app.
ToolHint RenderState::CurrentHint() const {
    auto mode=lesson?lesson->mode:Mode::Write;
    int preset=std::clamp(activePreset,0,3);
    auto pen=kPresets[preset].label;
    using K=KeyMap;
    static const K defaults;
    auto key=[&](int id)->std::wstring_view{return (keys?*keys:defaults).Label(id);};
    ToolHint h{};h.actionKey=key(K::ExitSpecial);
    if(isPanning || (spaceHeld && !interacting)){
        if(spaceHeld)return {L"临时抓手",L"空格",{}, {},L"松开还原"};
        if(tool!=ToolKind::Hand || mode!=Mode::Write)return {L"临时抓手",L"中键",{}, {},L"松开还原"};
        return {L"抓手",key(K::PanTool),{},L"Esc",L"取消平移"};
    }
    if(invertedPen && !activeStroke && !(lesson && lesson->dragging))
        return interacting && isErasing && hoveredBtn<0
            ?ToolHint{L"倒置橡皮",{},{},L"Esc",L"取消本次"}
            :ToolHint{L"倒置橡皮",{},{},{},L"翻回笔尖"};
    switch(mode){
    case Mode::Laser:h={L"激光笔",key(K::Laser),{}};h.swatch=0xffff2848;break;
    case Mode::Cover:h={L"幕布",key(K::Mask),L"点按揭开"};break;
    case Mode::Spot:h={L"聚光灯",key(K::Spotlight),L"滚轮调大小"};break;
    case Mode::Cut:h={L"局部橡皮",key(K::ErasePart),{}};break;
    case Mode::Stamp:h={Lesson::templates[std::clamp(lesson->stamp,1,9)-1],key(K::StampBase+lesson->stamp),L"模板"};h.swatch=currentColor;break;
    case Mode::Gap:h={L"插空",key(K::Insert),L"向下拖动"};break;
    case Mode::Crop:h={L"图片裁剪",key(K::Crop),L"框选保留区域"};break;
    case Mode::Vertex:h={L"拖动顶点",key(K::Vertex),{}};break;
    case Mode::Line:h={lesson->dash?L"直线 · 虚线":L"直线",key(K::Straight),pen};h.swatch=currentColor;break;
    case Mode::Solve:
        if(lesson && lesson->pickingArea)return {lesson->pickingArea==1?L"① 框题目":L"② 框答区",{},lesson->pickingArea==1?L"下一步框答区":L"松笔开始",L"Esc",L"取消"};
        return {L"AI 框题",key(K::SolveQuestion),L"松笔发送",L"Esc",L"取消"};
    case Mode::Write:
        switch(tool){
        case ToolKind::Pen:{
            static constexpr LPCWSTR kinds[]={L"钢笔",L"圆珠笔",L"粉笔"};
            h={pen,key(K::BlackInk+preset),{},{},kinds[lesson?std::clamp(lesson->pen,0,2):0],currentColor};
            break;}
        case ToolKind::Highlighter:h={L"荧光笔",key(K::Marker),{},key(K::ExitSpecial),L"返回普通笔",currentColor};break;
        case ToolKind::Eraser:h={L"整笔橡皮",key(K::Rubber),{}};break;
        case ToolKind::Lasso:h={L"套索",key(K::LassoTool),{}};break;
        case ToolKind::Hand:h={L"抓手",key(K::PanTool),{}};break;
        }
        if(lesson && lesson->ruler && (tool==ToolKind::Pen || tool==ToolKind::Highlighter)){
            h.actionKey=key(K::Ruler);h.action=L"收起直尺";
        }
        break;
    }
    if(h.actionKey==L"B" && h.action==L"返回普通笔")h.actionKey=key(K::ExitSpecial);
    if(h.actionKey.empty() && (h.action==L"返回普通笔" || h.action==L"收起直尺")){
        h.actionKey=L"Esc";
        if(h.action!=L"收起直尺"){
            h.action=L"取消";
            if(mode==Mode::Write){h.actionKey=L"Ctrl+,";h.action=L"设置快捷键";}
        }
    }
    if(activeStroke || (lesson && lesson->dragging) || lassoPoly || draggingSelection || (isErasing && interacting && hoveredBtn<0)){
        h.actionKey=L"Esc";h.action=L"取消本次";
    }
    return h;
}

void Renderer::DrawToolHint(const RenderState& state,bool dark) {
    m_hintRect={};
    if(!m_fontUi || !m_fontSmall || state.tutorial || (state.lesson && (state.lesson->radial || state.lesson->AwaitingLift())))return;
    auto hint=state.CurrentHint();
    using Text=std::wstring_view;
    auto width=[](Text str){
        float w=0;
        for(wchar_t c:str)w+=c==L' '?4.f:c<128?9.f:13.5f;
        return w;
    };
    auto cap=[&](Text key){return key.empty()?0.f:std::max(22.f,width(key)+11)+6;};
    const float s=m_dpiScale,margin=14*s,barH=34*s;
    float x=margin,y=state.focusMode?12*s:ToolbarBottom()+10*s;
    auto panel=state.lesson?ThumbnailPanel(*state.lesson):std::nullopt;
    if(panel && !state.focusMode)x=panel->right+10*s;
    float end=state.focusMode && m_topBarRect.right>0?m_topBarRect.left-10*s:m_width-margin;
    if(state.focusMode && end-x<208*s){
        y=ToolbarBottom()+10*s;end=m_width-margin;
        if(panel)x=panel->right+10*s;
    }
    if(y+barH>m_height || end<=x)return;
    float limit=(end-x)/s;
    auto span=[&]{
        return 24+(hint.swatch?17.f:0.f)+width(hint.name)+cap(hint.key)
            +(hint.detail.empty()?0:9+width(hint.detail))+22+cap(hint.actionKey)+width(hint.action);
    };
    // Keep the exit instruction when space is tight.
    if(span()>limit)hint.detail={};
    if(span()>limit)hint.swatch=0;
    if(span()>limit && hint.action==L"返回普通笔")hint.action=L"回笔";
    if(span()>limit)hint.key=hint.key.substr(0,hint.key.find(L" / "));
    if(span()>limit)hint.actionKey=hint.actionKey.substr(0,hint.actionKey.find(L" / "));
    if(span()>limit)hint.key={};
    if(span()>limit && !hint.actionKey.empty())hint.action={};
    if(span()>limit || hint.name.empty())return;
    m_hintRect={x,y,x+std::ceil(span()*s),y+barH};
    // Write through the hint without reserving any canvas area or changing hit tests.
    if(state.hoverVisible && NearHint(state.hoverX,state.hoverY))return;
    auto brush=[&](uint32_t c,float a=1.f){m_brush->SetColor(ArgbToD2D(c,a));return m_brush.Get();};
    auto box=D2D1::RoundedRect(m_hintRect,11*s,11*s);
    auto shadow=box;shadow.rect.top+=2*s;shadow.rect.bottom+=2*s;
    m_dc->FillRoundedRectangle(shadow,brush(0xff3d2e73,.08f));
    m_dc->FillRoundedRectangle(box,brush(dark?0xff29263b:ui::white,.97f));
    m_dc->DrawRoundedRectangle(box,brush(dark?0xff665986:0xffdcd2f5),s);
    const float cy=y+barH*.5f;
    const auto fg=dark?0xfff5f1ff:ui::ink,sub=dark?0xffd1c9ed:ui::muted;
    x+=12*s;
    auto text=[&](Text t,float w,uint32_t c,IDWriteTextFormat* font){
        m_dc->DrawText(t.data(),UINT32(t.size()),font,{x,y,x+w*s,y+barH},brush(c),D2D1_DRAW_TEXT_OPTIONS_CLIP);
        x+=w*s;
    };
    auto key=[&](Text k){
        if(k.empty())return;
        float w=cap(k)-6;
        auto rr=D2D1::RoundedRect({x,cy-10*s,x+w*s,cy+10*s},5*s,5*s);
        m_dc->FillRoundedRectangle(rr,brush(dark?0xff493a73:ui::soft));
        text(k,w,dark?0xffede6ff:ui::deep,m_fontSmall.Get());
    };
    if(hint.swatch){
        auto dot=D2D1::Ellipse({x+5*s,cy},5*s,5*s);
        m_dc->FillEllipse(dot,brush(BoardColor(hint.swatch,dark?m_theme:0)));
        m_dc->DrawEllipse(dot,brush(ui::ink,.16f),s);
        x+=17*s;
    }
    text(hint.name,width(hint.name),fg,m_fontUi.Get());
    if(!hint.key.empty()){x+=6*s;key(hint.key);}
    if(!hint.detail.empty()){x+=9*s;text(hint.detail,width(hint.detail),sub,m_fontSmall.Get());}
    x+=11*s;
    m_dc->DrawLine({x,cy-7*s},{x,cy+7*s},brush(dark?0xff60567d:ui::line),s);
    x+=11*s;
    if(!hint.actionKey.empty()){key(hint.actionKey);x+=6*s;}
    if(!hint.action.empty())text(hint.action,width(hint.action),fg,m_fontUi.Get());
}
