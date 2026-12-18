#pragma once
#include "tutorial.h"
#include <array>
#include <string_view>

namespace ink {
namespace agent { UINT Key(std::wstring name); }
struct Commands {
    // Persisted command IDs. Add new commands at the end of a range.
    enum Command {
        Teach=100, Project, Freeze, Private, Laser, Mask, Reveal, Spotlight, Guide, Ruler, Straight, Dashes,
        Vertex, ErasePart, Crop, Insert, Blank, Thumbnails, PdfOut, ToggleTime, FinishTime, Pen, Ball, Chalk,
        Light, Green, Night, Normal, Single, Double, Smaller, Larger, Left, Right, Duplicate,
        CopyNormal, CopyAlpha, PasteAny, PastePicture, ExitSpecial, Remove, HideNotes, SolveQuestion, ShowAi, AiSettings,
        BlackInk=150, PurpleInk, RedInk, Marker, Rubber, LassoTool, PanTool, Thin, Thick, BackStep, ForwardStep,
        FocusView, FitView, PrevSheet, NextSheet, NewBoard, OpenBoard, SaveBoard, RecoverBoard, ImportBook,
        QuickPng, OptionsPng, HelpTour, Pressure, ShapeHold, PaperStyle, FilePopup, LastBoard, StampBase=200, Minutes=300, ReplayAgent=401, ReplayView=402
    };
};
struct KeyMap:Commands {
    static constexpr UINT ctrl=256,shift=512,alt=1024,cs=ctrl|shift,settings=ctrl|VK_OEM_COMMA;
    static constexpr LPCWSTR groups[]={L"常用工具",L"笔型与纸张",L"课堂与投屏",L"几何作图",L"选区与编辑",
        L"剪贴板与回放",L"画布与翻页",L"文件与导出",L"学科模板"};
    struct Entry {int group,id;LPCWSTR label;UINT primary=0,secondary=0;};
    static constexpr Entry entries[]={
        {0,ExitSpecial,L"返回普通笔",'B'},{0,Rubber,L"整笔橡皮",'E'},{0,ErasePart,L"局部橡皮",'X'},
        {0,BlackInk,L"黑笔",'1'},{0,PurpleInk,L"紫笔",'2'},{0,RedInk,L"红笔",'3'},{0,Marker,L"荧光笔",'4','H'},
        {0,Thin,L"减小笔宽",VK_OEM_4},{0,Thick,L"增大笔宽",VK_OEM_6},
        {1,Pen,L"钢笔"},{1,Ball,L"圆珠笔"},{1,Chalk,L"粉笔"},{1,Pressure,L"笔锋压感"},{1,Guide,L"书写参考线"},
        {1,PaperStyle,L"切换纸张"},{1,Light,L"浅色纸张"},{1,Green,L"墨绿黑板"},{1,Night,L"深灰夜览"},
        {2,SolveQuestion,L"AI 框选解题",'Q',VK_F7},{2,ShowAi,L"解题助手",ctrl|'Q'},{2,Project,L"学生窗口",VK_F8},
        {2,Freeze,L"冻结或同步",VK_F9},{2,Private,L"切换私人层",VK_F10},{2,HideNotes,L"显示私人笔迹"},
        {2,Laser,L"激光笔",'L'},{2,Mask,L"幕布",'M'},{2,Spotlight,L"聚光灯",'G'},
        {3,Straight,L"直线工具",'J'},{3,Dashes,L"切换虚线",'D'},{3,Ruler,L"直尺与量角器",'R'},
        {3,Vertex,L"拖动顶点",'U'},{3,ShapeHold,L"长按转图形"},{3,Normal,L"无箭头直线"},
        {3,Single,L"单向箭头"},{3,Double,L"双向箭头"},{3,Reveal,L"揭开全部幕布"},
        {4,BackStep,L"撤销",ctrl|'Z'},{4,ForwardStep,L"重做",ctrl|'Y',cs|'Z'},{4,LassoTool,L"套索",'S'},
        {4,Remove,L"删除选区",VK_DELETE,VK_BACK},{4,Smaller,L"缩小选区",ctrl|VK_OEM_MINUS},
        {4,Larger,L"放大选区",ctrl|VK_OEM_PLUS},{4,Left,L"逆时针旋转",ctrl|VK_LEFT},
        {4,Right,L"顺时针旋转",ctrl|VK_RIGHT},{4,Crop,L"裁剪图片"},
        {5,CopyNormal,L"复制含底图",ctrl|'C'},{5,CopyAlpha,L"复制透明笔迹",cs|'C'},
        {5,PasteAny,L"粘贴",ctrl|'V'},{5,PastePicture,L"只粘贴图片",cs|'V'},{5,Duplicate,L"原生复制一份",ctrl|'D'},
        {5,Insert,L"向下拉开空白",'I'},{5,Blank,L"插入空白页"},
        {5,ReplayAgent,L"回放最近 AI 书写",VK_F11},{5,ReplayView,L"回放选区或画面",shift|VK_F11},
        {6,PanTool,L"抓手",'V'},{6,FitView,L"适应窗口",ctrl|'0'},{6,FocusView,L"专注模式",'F'},
        {6,PrevSheet,L"上一页",VK_PRIOR},{6,NextSheet,L"下一页",VK_NEXT},{6,Thumbnails,L"缩略图",VK_F6},
        {6,Teach,L"教学菜单",'T'},{6,FilePopup,L"文件菜单"},{6,HelpTour,L"使用教程",VK_F1},
        {7,NewBoard,L"新建板书",ctrl|'N'},{7,OpenBoard,L"打开板书",cs|'O'},{7,SaveBoard,L"板书另存为",cs|'S'},
        {7,RecoverBoard,L"恢复之前的备份",cs|'R'},{7,LastBoard,L"恢复最近保存"},{7,ImportBook,L"导入 PDF",ctrl|'O'},
        {7,QuickPng,L"快速导出 PNG",ctrl|'S'},{7,OptionsPng,L"导出 PNG 选项",ctrl|'P'},{7,PdfOut,L"导出批注 PDF",cs|'P'},
        {8,201,L"直角坐标系"},{8,202,L"数轴"},{8,203,L"单位圆"},{8,204,L"正方体"},{8,205,L"三棱锥"},
        {8,206,L"圆柱"},{8,207,L"田字格"},{8,208,L"四线三格"},{8,209,L"直角标记"}
    };
    static constexpr int count=int(std::size(entries)),categories=int(std::size(groups));
    std::array<UINT,count*2> slots{};
    std::array<std::wstring,count> labels{};
    KeyMap(){Reset();}
    static int Index(int id){
        for(int i=0;i<count;++i)if(entries[i].id==id)return i;
        return -1;
    }
    static int First(int page){
        for(int i=0;i<count;++i)if(entries[i].group==page)return i;
        return count;
    }
    static bool PanelAction(int id){
        return id==Project || id==Freeze || id==Private || id==ReplayAgent || id==ReplayView || id==ShowAi;
    }
    static UINT Modifiers(){
        auto down=[](int k){return (GetKeyState(k)&0x8000)!=0;};
        return (down(VK_CONTROL)?ctrl:0)|(down(VK_SHIFT)?shift:0)|(down(VK_MENU)?alt:0)|
               ((down(VK_LWIN)||down(VK_RWIN))?2048u:0u);
    }
    static UINT EventMods(UINT msg,LPARAM lp){
        return Modifiers()|((msg==WM_SYSKEYDOWN && (lp&(1<<29)))?alt:0u);
    }
    static std::wstring Name(UINT key){
        if(!key)return {};
        std::wstring t;
        if(key&ctrl)t+=L"Ctrl+";
        if(key&alt)t+=L"Alt+";
        if(key&shift)t+=L"Shift+";
        UINT v=key&255;
        if((v>='A' && v<='Z') || (v>='0' && v<='9'))return t+wchar_t(v);
        if(v>=VK_F1 && v<=VK_F24)return t+L"F"+std::to_wstring(v-VK_F1+1);
        if(v>=VK_NUMPAD0 && v<=VK_NUMPAD9)return t+L"Num"+std::to_wstring(v-VK_NUMPAD0);
        static constexpr struct {UINT v;LPCWSTR text;} names[]={
            {VK_PRIOR,L"PgUp"},{VK_NEXT,L"PgDn"},{VK_HOME,L"Home"},{VK_END,L"End"},{VK_INSERT,L"Ins"},
            {VK_BACK,L"Backspace"},{VK_DELETE,L"Del"},{VK_LEFT,L"←"},{VK_RIGHT,L"→"},{VK_UP,L"↑"},{VK_DOWN,L"↓"},
            {VK_OEM_MINUS,L"-"},{VK_OEM_PLUS,L"="},{VK_OEM_1,L";"},{VK_OEM_2,L"/"},{VK_OEM_3,L"~"},
            {VK_OEM_4,L"["},{VK_OEM_5,L"\\"},{VK_OEM_6,L"]"},{VK_OEM_7,L"'"},{VK_OEM_COMMA,L","},{VK_OEM_PERIOD,L"."},
            {VK_MULTIPLY,L"Num*"},{VK_ADD,L"Num+"},{VK_SUBTRACT,L"Num-"},{VK_DECIMAL,L"Num."},{VK_DIVIDE,L"Num/"}
        };
        for(auto n:names)if(v==n.v)return t+n.text;
        return {};
    }
    static bool Allowed(UINT key){
        auto vk=key&255;
        if(key>=2048 || key==settings || Name(key).empty())return false;
        if((key&alt) && (vk==VK_F4 || vk==VK_ESCAPE || vk==VK_TAB ||
           (vk>=VK_NUMPAD0 && vk<=VK_NUMPAD9) || ((key&ctrl) && vk==VK_DELETE)))return false;
        return true;
    }
    static UINT Default(int slot){return slot%2?entries[slot/2].secondary:entries[slot/2].primary;}
    void Reset(){for(int i=0;i<2*count;++i)slots[i]=Default(i);Refresh();}
    void Refresh(){
        for(int i=0;i<count;++i){
            labels[i]=Name(slots[2*i]);
            if(slots[2*i+1]){
                if(!labels[i].empty())labels[i]+=L" / ";
                labels[i]+=Name(slots[2*i+1]);
            }
        }
    }
    int Owner(UINT key)const{
        if(key)for(int i=0;i<2*count;++i)if(slots[i]==key)return i;
        return -1;
    }
    int Lookup(UINT key)const{
        auto slot=Owner(key);return slot>=0?entries[slot/2].id:0;
    }
    const std::wstring& Label(int id)const{
        static const std::wstring empty;
        auto i=Index(id);return i<0?empty:labels[i];
    }
    std::wstring Menu(int id,LPCWSTR title)const{
        auto& key=Label(id);return key.empty()?std::wstring(title):std::wstring(title)+L"\t"+key;
    }
    bool Valid()const{
        for(int i=0;i<count*2;++i)if(slots[i] && (!Allowed(slots[i]) || Owner(slots[i])!=i))return false;
        return true;
    }
};

struct ShortcutEditor:Tutorial {
    KeyMap draft;
    int recording=-1,conflict=-1;
    bool confirmDefaults=false;
    std::wstring note;
    enum {Save=1,Cancel,Reset,Clear,Swap,Abort,Import,Export,TabStart=10,CellStart=30};
    void Stop(){recording=conflict=-1;confirmDefaults=false;note.clear();}
    bool InPage(int slot)const{
        return page>=0 && page<KeyMap::categories && slot>=2*KeyMap::First(page) && slot<2*KeyMap::First(page+1);
    }
    void Switch(int group){
        if(group<0 || group>=KeyMap::categories)return;
        Stop();page=group;focus=2*KeyMap::First(page);hover=down=-1;
    }
    void Assign(UINT code){
        if(!InPage(recording))return;
        if(code && !KeyMap::Allowed(code)){note=L"此键保留或不支持，请换一个组合";conflict=-1;return;}
        int other=draft.Owner(code);
        if(other>=0 && other!=recording){conflict=other;note.clear();return;}
        draft.slots[recording]=code;Stop();
    }
};
struct ShortcutLayout {
    float scale,x,y;
    static constexpr float w=800,h=584;
    ShortcutLayout(float width,float height,float dpi){
        scale=std::min({dpi,width/(w+24),height/(h+24)});
        x=std::floor((width-w*scale)/2);y=std::floor((height-h*scale)/2);
    }
    using E=ShortcutEditor;
    static D2D1_RECT_F Rect(int id,int page){
        if(id>=E::CellStart){
            int slot=id-E::CellStart;
            float left=412+182.f*(slot%2),top=119+39.f*(slot/2-KeyMap::First(page));
            return {left,top,left+169,top+31};
        }
        if(id>=E::TabStart){
            float top=93+41.f*(id-E::TabStart);
            return {19,top,186,top+36};
        }
        switch(id){
        case E::Save:return {660,527,772,566};
        case E::Cancel:return {559,527,646,566};
        case E::Import:return {176,527,272,566};
        case E::Export:return {282,527,378,566};
        case E::Reset:return {22,527,166,566};
        case E::Clear:case E::Swap:return {566,473,668,508};
        default:return {676,473,772,508};
        }
    }
    int Hit(float sx,float sy,const E& e)const{
        auto inside=[&](int id){
            auto b=Rect(id,e.page);float u=(sx-x)/scale,v=(sy-y)/scale;
            return u>=b.left && u<=b.right && v>=b.top && v<=b.bottom;
        };
        if(e.recording>=0 || e.confirmDefaults){
            int action=e.conflict>=0 || e.confirmDefaults?E::Swap:E::Clear;
            if(inside(action))return action;
            if(inside(E::Abort))return E::Abort;
        }
        if(inside(E::Cancel))return E::Cancel;
        if(e.confirmDefaults || e.conflict>=0)return -1;
        if(e.recording<0){
            if(inside(E::Import))return E::Import;
            if(inside(E::Export))return E::Export;
            if(inside(E::Save))return E::Save;
            if(inside(E::Reset))return E::Reset;
        }
        for(int i=0;i<KeyMap::categories;++i)if(inside(E::TabStart+i))return E::TabStart+i;
        for(int i=KeyMap::First(e.page)*2;i<KeyMap::First(e.page+1)*2;++i)
            if(inside(E::CellStart+i))return E::CellStart+i;
        return -1;
    }
};
}

