// The editor is a teacher-only overlay, using the same logical hit boxes as input.
void Renderer::DrawShortcuts(const ShortcutEditor& e){
    if(e.page<0 || e.page>=KeyMap::categories)return;
    using namespace ui;
    using E=ShortcutEditor;
    using L=ShortcutLayout;
    L layout(float(m_width),float(m_height),m_dpiScale);
    auto dc=m_dc.Get();
    auto brush=[&](uint32_t color,float a=1.f){m_brush->SetColor(ArgbToD2D(color,a));return m_brush.Get();};
    dc->FillRectangle({0,0,float(m_width),float(m_height)},brush(0xff211c38,.38f));
    dc->SetTransform(D2D1::Matrix3x2F(layout.scale,0,0,layout.scale,layout.x,layout.y));
    auto rect=[&](D2D1_RECT_F r,float radius,uint32_t color,float a=1.f){
        dc->FillRoundedRectangle(D2D1::RoundedRect(r,radius,radius),brush(color,a));
    };
    auto stroke=[&](D2D1_RECT_F r,float radius,uint32_t color,float weight=1.f){
        dc->DrawRoundedRectangle(D2D1::RoundedRect(r,radius,radius),brush(color),weight);
    };
    auto font=[&](float size,bool bold){
        ComPtr<IDWriteTextFormat> fmt;
        m_dwrite->CreateTextFormat(L"Microsoft YaHei UI",nullptr,bold?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,size,L"zh-CN",&fmt);
        if(fmt){
            fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
        return fmt;
    };
    auto title=font(22,true),body=font(14,false),strong=font(14,true),caption=font(12.5f,false);
    auto text=[&](std::wstring_view t,float x,float cy,float w,const auto& fmt,uint32_t color,bool center=false){
        if(!fmt || t.empty())return;
        fmt->SetTextAlignment(center?DWRITE_TEXT_ALIGNMENT_CENTER:DWRITE_TEXT_ALIGNMENT_LEADING);
        dc->DrawText(t.data(),UINT32(t.size()),fmt.Get(),{x,cy-16,x+w,cy+16},brush(color),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };
    for(int i=8;i>0;--i){float z=float(i);rect({-z,5-z,L::w+z,L::h+5+z},20,0xff32215c,.019f);}
    rect({0,0,L::w,L::h},20,white);
    rect({12,12,194,514},14,0xfff6f4fd);
    // Keyboard glyph.
    rect({26,29,66,69},12,deep);
    stroke({34,41,58,57},3,white,1.5f);
    for(int i=0;i<4;++i)for(int j=0;j<2;++j)
        rect({37+5.2f*i,44+4.f*j,39.6f+5.2f*i,46+4.f*j},.6f,white);
    rect({40,52,52,54},.9f,white);
    text(L"快捷键",77,48,106,title,ink);
    text(KeyMap::groups[e.page],219,35,265,title,ink);
    text(L"点选键位后按下新组合，也可以按数位板上已映射的按键。",220,65,556,caption,muted);
    for(int i=0;i<KeyMap::categories;++i){
        int id=E::TabStart+i;
        auto b=L::Rect(id,e.page);
        bool active=i==e.page;
        if(active || e.hover==id)rect(b,9,active?0xffe6dcff:soft);
        if(active)rect({b.left+1,b.top+8,b.left+4,b.bottom-8},2,deep);
        text(KeyMap::groups[i],b.left+16,b.top+18,124,active?strong:body,active?deep:ink);
        bool changed=false;
        for(int slot=2*KeyMap::First(i);slot<2*KeyMap::First(i+1);++slot)
            if(e.draft.slots[slot]!=KeyMap::Default(slot))changed=true;
        if(changed)rect({b.right-21,b.top+15,b.right-15,b.top+21},3,accent);
    }
    text(L"仅教师端可见",24,488,160,caption,muted,true);
    rect({214,83,772,113},7,0xfff7f6fb);
    text(L"操作",225,98,160,caption,muted);
    text(L"主快捷键",412,98,169,caption,muted,true);
    text(L"备用快捷键",594,98,169,caption,muted,true);
    for(int i=KeyMap::First(e.page);i<KeyMap::First(e.page+1);++i){
        for(int j=0;j<2;++j){
            int slot=i*2+j,id=E::CellStart+slot;
            auto b=L::Rect(id,e.page);
            bool active=e.recording==slot,hot=e.hover==id,focus=e.focus==slot;
            UINT code=e.draft.slots[slot];
            bool changed=code!=KeyMap::Default(slot);
            auto cy=b.top+15.5f;
            if(!j)text(KeyMap::entries[i].label,225,cy,184,body,ink);
            rect(b,8,active?deep:hot?soft:changed?hover:code?0xfff8f7fc:white);
            stroke(b,8,active?deep:hot||focus?accent:changed?0xffcdbaf7:line,focus?1.5f:1.f);
            std::wstring label=active?L"请按新键…":code?KeyMap::Name(code):L"＋";
            text(label,b.left,cy,169,label.size()>16?caption:strong,active?white:changed?deep:code?ink:0xff948aa9,true);
        }
    }
    auto button=[&](int id,LPCWSTR label,bool primary,bool enabled=true){
        auto b=L::Rect(id,e.page);
        bool hot=e.hover==id;
        rect(b,9,!enabled?hover:primary?(hot?bright:deep):hot?soft:white);
        if(!primary)stroke(b,9,line);
        text(label,b.left,(b.top+b.bottom)/2,b.right-b.left,primary?strong:body,
             !enabled?0xffaaa4bb:primary?white:ink,true);
    };
    bool busy=e.recording>=0 || e.confirmDefaults;
    if(busy){
        std::wstring info=L"按下组合键，或点「清除键位」解除绑定";
        if(e.confirmDefaults)info=L"恢复所有分类的默认键位？保存后生效。";
        else if(e.conflict>=0){
            info=KeyMap::Name(e.draft.slots[e.conflict])+L" 已用于「"+KeyMap::entries[e.conflict/2].label+L"」";
        }else if(!e.note.empty())info=e.note;
        text(info,218,490,342,caption,e.conflict>=0 || !e.note.empty()?danger:deep);
        if(e.confirmDefaults || e.conflict>=0)button(E::Swap,e.confirmDefaults?L"确认恢复":e.draft.slots[e.recording]?L"交换键位":L"移到这里",true);
        else button(E::Clear,L"清除键位",false);
        button(E::Abort,L"取消操作",false);
    }else text(e.note.empty()?L"Esc 取消    ·    空格临时平移    ·    Ctrl + 逗号 打开设置":e.note,222,490,548,caption,e.note.empty()?muted:danger);
    rect({20,517,780,518},0,line);
    button(E::Reset,L"恢复全部默认",false,!busy);
    button(E::Cancel,L"取消",false);
    button(E::Save,L"保存设置",true,!busy);
    button(E::Import,L"导入 JSON",false,!busy);
    button(E::Export,L"导出 JSON",false,!busy);
    text(L"Ctrl + Enter 保存",400,547,151,caption,muted);
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
}
