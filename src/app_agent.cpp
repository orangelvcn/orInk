#include "ink_app.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>

namespace ink {
namespace agent {
using namespace winrt::Windows::Data::Json;
using Text=std::wstring;
void Allow(const JsonObject& o,std::initializer_list<std::wstring_view> allowed){
    for(auto field:o){
        Text name(field.Key());
        if(std::find(allowed.begin(),allowed.end(),name)==allowed.end())throw L"提议含不支持的设置或操作";
    }
}
UINT Key(Text name){
    if(name.empty())return 0;
    if(name.size()>40)throw L"快捷键格式错误";
    std::erase(name,L' ');
    for(auto& c:name)if(c>=L'a' && c<=L'z')c-=32;
    UINT mods=0;
    for(;;){
        if(name.starts_with(L"CTRL+")){mods|=KeyMap::ctrl;name.erase(0,5);}
        else if(name.starts_with(L"SHIFT+")){mods|=KeyMap::shift;name.erase(0,6);}
        else if(name.starts_with(L"ALT+")){mods|=KeyMap::alt;name.erase(0,4);}
        else break;
    }
    for(auto [alias,key]:std::initializer_list<std::pair<LPCWSTR,UINT>>{
        {L"PAGEUP",VK_PRIOR},{L"PAGEDOWN",VK_NEXT},{L"PGDOWN",VK_NEXT},{L"DELETE",VK_DELETE},
        {L"INSERT",VK_INSERT},{L"LEFT",VK_LEFT},{L"RIGHT",VK_RIGHT},{L"UP",VK_UP},{L"DOWN",VK_DOWN},
        {L"ARROWLEFT",VK_LEFT},{L"ARROWRIGHT",VK_RIGHT},{L"ARROWUP",VK_UP},{L"ARROWDOWN",VK_DOWN}})
        if(name==alias && KeyMap::Allowed(mods|key))return mods|key;
    for(UINT vk=1;vk<=255;++vk){
        auto label=KeyMap::Name(vk);
        if(!label.empty() && _wcsicmp(label.c_str(),name.c_str())==0 && KeyMap::Allowed(mods|vk))return mods|vk;
    }
    throw L"包含保留或不支持的键，请在快捷键页检查";
}
Text Width(float w){
    wchar_t buf[40]{};swprintf_s(buf,L"%.2f",double(w));
    Text s=buf;while(s.ends_with(L"0"))s.pop_back();if(s.ends_with(L"."))s.pop_back();
    return s+L" px";
}
PenDefaults Merge(PenDefaults base,const PenDefaults& p){
    if(p.color>=0)base.color=p.color;
    if(p.pen>=0)base.pen=p.pen;
    if(p.theme>=0)base.theme=p.theme;
    if(p.pressure>=0)base.pressure=p.pressure;
    if(p.hold>=0)base.hold=p.hold;
    if(p.guide>=0)base.guide=p.guide;
    for(int i=0;i<4;++i)if(p.width[i])base.width[i]=p.width[i];
    return base;
}
}

void InkApp::ApplyPenDefaults(const PenDefaults& p){
    for(int i=0;i<4;++i)if(p.width[i])m_presetWidths[i]=p.width[i];
    if(p.pen>=0)lesson.pen=p.pen;
    if(p.color>=0 || p.pen>=0){
        ClearSelection();
        SelectPreset(p.color>=0?p.color:m_lastPen);
    }
    m_currentWidth=m_presetWidths[m_activePreset];
    if(p.theme>=0){lesson.theme=p.theme;m_renderer.MarkDryDirty();}
    if(p.pressure>=0)m_pressureEnabled=p.pressure!=0;
    if(p.hold>=0)m_shapeHoldEnabled=p.hold!=0;
    if(p.guide>=0)lesson.guide=p.guide!=0;
}

std::wstring InkApp::PreviewAgent(const std::wstring& json,bool external){
    using namespace agent;
    if(HasGesture() || lesson.AwaitingLift() || lesson.mode==Mode::Solve || m_pdfTask.valid() ||
       m_editor.Visible() || m_tour.Visible() || m_proposal.Visible() || m_spaceDown || m_mouseButton || m_hudCaptured ||
       !IsWindowEnabled(m_hwnd) || IsIconic(m_hwnd) || GetCapture() || !m_renderer.Ready())
        return L"画板正忙，请结束操作后重试";
    GUITHREADINFO state{sizeof(state)};
    if(GetGUIThreadInfo(GetCurrentThreadId(),&state) && (state.flags&(GUI_INMENUMODE|GUI_INMOVESIZE)))
        return L"请先关闭菜单或结束拖动";
    if(json.empty() || json.size()>8192 || json.find(L'\0')!=Text::npos)return L"提议过长或为空";
    struct ResetFlag {bool& busy;bool saved;~ResetFlag(){busy=saved;}} reset{m_agentBusy,m_agentBusy};
    m_agentBusy=true;
    try{
        auto o=JsonObject::Parse(json);
        for(auto k:{L"title",L"pen",L"color",L"width",L"theme",L"pressure",L"shapeHold",L"guide",L"shortcuts"})
            if(o.HasKey(k) && o.GetNamedValue(k).ValueType()==JsonValueType::Null)o.Remove(k);
        AgentPreview a;a.external=external;a.privateInk=lesson.privateInk;
        Text title,body,action(o.GetNamedString(L"action"));
        if(action==L"write"){
            Allow(o,{L"action",L"title",L"text"});
            a.write=true;
            title=o.HasKey(L"title")?Text(o.GetNamedString(L"title")):L"课堂练习";
            body=Text(o.GetNamedString(L"text"));
            if(title.size()>48 || title.find_first_of(L"\r\n")!=Text::npos || body.size()>1200 ||
                title.find_first_not_of(L" \t　")==Text::npos || body.find_first_not_of(L" \t\r\n　")==Text::npos ||
                title.find(L'\0')!=Text::npos || body.find(L'\0')!=Text::npos)return L"请检查题卡内容，标题最多 48 字，正文最多 1200 字";
        }else if(action==L"configure"){
            Allow(o,{L"action",L"color",L"pen",L"theme",L"width",L"pressure",L"guide",L"shapeHold",L"shortcuts"});
            title=L"书写偏好与快捷键";
            auto& p=a.patch;a.keys=m_keys;
            auto add=[&](const Text& name,const Text& before,const Text& after){
                if(!body.empty())body+=L"\n";
                body+=name+L"　　"+before+L"   →   "+after;
            };
            auto pick=[&](LPCWSTR key,LPCWSTR label,const auto& names,int current,int& value){
                if(!o.HasKey(key))return;
                Text name(o.GetNamedString(key));
                for(int i=0;i<int(std::size(names));++i)if(names[i]==name)value=i;
                if(value<0)throw L"不支持的笔色、笔型或底色";
                add(label,names[current],name);
            };
            static constexpr LPCWSTR colors[]={L"黑笔",L"紫笔",L"红笔",L"荧光笔"};
            static constexpr LPCWSTR pens[]={L"钢笔",L"圆珠笔",L"粉笔"};
            static constexpr LPCWSTR themes[]={L"浅色纸张",L"墨绿黑板",L"深灰夜览"};
            pick(L"color",L"用笔",colors,m_activePreset,p.color);
            pick(L"pen",L"笔型",pens,lesson.pen,p.pen);
            if(p.pen>=0 && p.color<0){
                p.color=m_lastPen;
                if(p.color!=m_activePreset)add(L"用笔",colors[m_activePreset],colors[p.color]);
            }
            if(o.HasKey(L"width")){
                const int i=p.color>=0?p.color:p.pen>=0?m_lastPen:m_activePreset;
                auto w=o.GetNamedNumber(L"width");
                if(!(w>=1 && w<=60))return L"笔宽须在 1 到 60 之间";
                p.width[i]=float(std::round(w*100)/100);
                add(Text(colors[i])+L"宽度",Width(m_presetWidths[i]),Width(p.width[i]));
            }
            auto flag=[&](LPCWSTR key,LPCWSTR name,bool old,int& field){
                if(!o.HasKey(key))return;
                field=o.GetNamedBoolean(key);
                add(name,old?L"开":L"关",field?L"开":L"关");
            };
            flag(L"pressure",L"笔锋压感",m_pressureEnabled,p.pressure);
            flag(L"shapeHold",L"长按转图形",m_shapeHoldEnabled,p.hold);
            flag(L"guide",L"书写参考线",lesson.guide,p.guide);
            pick(L"theme",L"底色",themes,lesson.theme,p.theme);
            if(o.HasKey(L"shortcuts")){
                auto keys=o.GetNamedObject(L"shortcuts");
                int changes=0;
                for(auto entry:keys){
                    Text label(entry.Key());int index=-1;
                    for(int i=0;i<KeyMap::count;++i)if(label==KeyMap::entries[i].label)index=i;
                    if(index<0)return L"动作名称请与自定义快捷键页保持一致";
                    auto value=entry.Value();
                    if(value.ValueType()==JsonValueType::Null)continue;
                    if(value.ValueType()==JsonValueType::String){
                        Text key(value.GetString());
                        a.keys.slots[2*index]=Key(key);
                        if(key.empty())a.keys.slots[2*index+1]=0;
                    }
                    else{
                        auto slots=value.GetArray();
                        if(slots.Size()!=2)return L"请同时指定主键和备用键";
                        for(UINT i=0;i<2;++i)a.keys.slots[2*index+i]=Key(Text(slots.GetStringAt(i)));
                    }
                    if(a.keys.slots[2*index]==m_keys.slots[2*index] && a.keys.slots[2*index+1]==m_keys.slots[2*index+1])continue;
                    if(++changes>10)return L"请分批修改，每次最多十个动作";
                    a.keys.Refresh();
                    auto display=[&](const KeyMap& map){return map.labels[index].empty()?Text(L"未绑定"):map.labels[index];};
                    add(label,display(m_keys),display(a.keys));
                }
                if(!a.keys.Valid()){
                    for(int i=0;i<KeyMap::count*2;++i){
                        auto k=a.keys.slots[i];int other=a.keys.Owner(k);
                        if(other>=0 && i!=other)return KeyMap::Name(k)+L" 冲突，请检查「"+KeyMap::entries[other/2].label+L"」和「"+KeyMap::entries[i/2].label+L"」";
                    }
                    return L"快捷键不可用";
                }
            }
            if(body.empty())return L"没有可应用的设置";
        }else return L"仅支持写题和修改书写偏好";
        a.card=m_renderer.MakeCard(title,body,a.write);
        if(!a.card)return L"无法排版，请缩短内容或分次提交";
        a.page=0;a.focus=AgentPreview::Reject;
        a.restorePanel=m_ai.SetVisible(false);
        m_proposal=std::move(a);
        m_hoverVisible=m_hoverEraser=false;m_hoveredBtn=-1;
        RequestRender();
        return {};
    }catch(LPCWSTR why){return why;}
    catch(...){return L"提议格式有误，请检查字段与类型";}
}

LRESULT InkApp::ReceiveAgent(const COPYDATASTRUCT* data){
    if(!m_agentEnabled)return 0;
    if(!data || (data->dwData!=AgentPreview::tag && data->dwData!=AgentPreview::tag+1) || !data->cbData || data->cbData>131072 ||
       data->cbData%sizeof(wchar_t) || !data->lpData)return 2;
    if(m_agentBusy)return 2;
    if(data->dwData==AgentPreview::tag+1){try{return ExchangeAgent(*data);}catch(...){return 2;}}
    auto error=PreviewAgent(std::wstring(static_cast<const wchar_t*>(data->lpData),data->cbData/sizeof(wchar_t)),true);
    if(error.empty())return 1;
    if(!m_proposal.Visible() && !m_editor.Visible() && !m_tour.Visible())ShowToast(error);
    return 2;
}

void InkApp::AgentAction(int id){
    auto& a=m_proposal;
    if(!a.Visible() || (id!=AgentPreview::Reject && id!=AgentPreview::Apply))return;
    bool restore=a.restorePanel,applied=false;
    if(id==AgentPreview::Apply){
        if(a.write){
            if(a.privateInk==lesson.privateInk)applied=InsertBoardImage(a.card);
            if(applied)ShowToast(a.privateInk?L"题卡已插入私人层":L"题卡已插入公开层");
        }else{
            applied=SavePreferences(a.keys,agent::Merge(m_defaults,a.patch));
            if(applied){
                ApplyPenDefaults(a.patch);
                ShowToast(a.patch.theme>0 && !m_doc.pdfPath.empty()?L"已应用设置，PDF 保持原色":L"设置已应用并保存");
            }else ShowToast(L"无法保存偏好，未应用任何改动");
        }
    }
    a={};
    if(restore && !applied)m_ai.SetVisible(true);
    RequestRender();
}
} // namespace ink
