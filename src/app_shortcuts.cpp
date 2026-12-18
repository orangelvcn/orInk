#include "ink_app.h"
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <commdlg.h>
#include <fstream>
namespace ink {
namespace {
#ifdef INK_TEST_APP
const std::wstring shortcutPath=L"Software\\InkStudioKeyTest-"+std::to_wstring(GetCurrentProcessId());
#else
const std::wstring shortcutPath=L"Software\\InkStudio";
#endif
// A single registry write commits all changes. Use stable IDs rather than display order.
struct SavedKeys {
    DWORD version=1;
    PenDefaults defaults;
    struct Pair {UINT id,first,second;};
    Pair entries[KeyMap::count]{};
};
using KeyJson=winrt::Windows::Data::Json::JsonObject;
using KeyValue=winrt::Windows::Data::Json::JsonValue;
using KeyArray=winrt::Windows::Data::Json::JsonArray;

std::wstring KeyDocument(const KeyMap& map,const PenDefaults* prefs=nullptr){
    KeyJson doc,bindings;
    doc.SetNamedValue(L"version",KeyValue::CreateNumberValue(2));
    for(int i=0;i<KeyMap::count;++i){
        auto& e=KeyMap::entries[i];KeyArray pair;
        for(int j=0;j<2;++j)pair.Append(KeyValue::CreateStringValue(KeyMap::Name(map.slots[i*2+j])));
        bindings.SetNamedValue(prefs?std::to_wstring(e.id):std::wstring(e.label),pair);
    }
    doc.SetNamedValue(L"keys",bindings);
    if(prefs){
        const auto& p=*prefs;KeyArray pen;
        for(auto n:{p.color,p.pen,p.theme,p.pressure,p.hold,p.guide})pen.Append(KeyValue::CreateNumberValue(n));
        for(auto n:p.width)pen.Append(KeyValue::CreateNumberValue(n));
        doc.SetNamedValue(L"pen",pen);
    }
    return std::wstring(doc.Stringify());
}
bool ReadKeyDocument(const std::wstring& text,KeyMap& next,PenDefaults* prefs=nullptr)try{
    auto doc=KeyJson::Parse(text);
    if(doc.GetNamedNumber(L"version")!=2)return false;
    auto bindings=doc.GetNamedObject(L"keys");
    if(!bindings.Size())return false;
    if(prefs){
        auto pen=doc.GetNamedArray(L"pen");
        if(pen.Size()!=10)return false;
        UINT n=0;
        for(int* out:{&prefs->color,&prefs->pen,&prefs->theme,&prefs->pressure,&prefs->hold,&prefs->guide}){
            auto x=pen.GetNumberAt(n++);if(!(x>=-1 && x<=3 && x==std::floor(x)))return false;*out=int(x);
        }
        for(auto& w:prefs->width)w=float(pen.GetNumberAt(n++));
        if(!prefs->Valid())return false;
    }
    std::array<bool,KeyMap::count> seen{};
    next.slots.fill(0);
    for(auto binding:bindings){
        auto name=std::wstring(binding.Key());int index=-1;
        for(int i=0;i<KeyMap::count;++i){
            auto& e=KeyMap::entries[i];
            if(name==(prefs?std::to_wstring(e.id):std::wstring(e.label)))index=i;
        }
        if(index<0){if(!prefs)return false;continue;}
        auto pair=binding.Value().GetArray();if(pair.Size()!=2)return false;
        for(int j=0;j<2;++j)next.slots[2*index+j]=agent::Key(std::wstring(pair.GetStringAt(j)));
        seen[index]=true;
    }
    // Preserve saved bindings before assigning unclaimed defaults to newer commands.
    for(int i=0;i<KeyMap::count;++i)if(!seen[i])for(int j=2*i;j<2*i+2;++j)
        if(next.Owner(KeyMap::Default(j))<0)next.slots[j]=KeyMap::Default(j);
    if(!next.Valid())return false;
    next.Refresh();return true;
}catch(...){return false;}

bool ExportKeys(const std::wstring& path,const KeyMap& map){
    if(path.size()<6 || _wcsicmp(path.c_str()+path.size()-5,L".json") || !map.Valid())return false;
    auto data=winrt::to_string(KeyDocument(map));
    auto temp=TemporaryFileName(path),target=NativePath(path);
    auto h=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    DWORD bytes=0;
    bool ok=WriteFile(h,data.data(),DWORD(data.size()),&bytes,nullptr) && bytes==data.size() && FlushFileBuffers(h);
    if(!CloseHandle(h))ok=false;
    if(ok && MoveFileExW(temp.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH|MOVEFILE_REPLACE_EXISTING))return true;
    DeleteFileW(temp.c_str());return false;
}
bool TransferKeys(HWND owner,KeyMap& map,bool importing,std::wstring& note)try{
    wchar_t path[32768]{};OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner=owner;dialog.lpstrFile=path;dialog.nMaxFile=ARRAYSIZE(path);
    dialog.lpstrFilter=L"InkStudio 快捷键 (*.json)\0*.json\0\0";dialog.lpstrDefExt=L"json";
    dialog.Flags=OFN_NOCHANGEDIR|OFN_EXPLORER|OFN_PATHMUSTEXIST|(importing?OFN_FILEMUSTEXIST:OFN_OVERWRITEPROMPT);
    if(importing){
        if(!GetOpenFileNameW(&dialog))return true;
        std::ifstream file(NativePath(path),std::ios::binary|std::ios::ate);
        auto bytes=file.tellg();if(bytes<=0 || bytes>65536)return false;
        std::string data(size_t(bytes),0);file.seekg(0);if(!file.read(data.data(),bytes))return false;
        if(data.starts_with("\xef\xbb\xbf"))data.erase(0,3);
        KeyMap draft;
        if(!ReadKeyDocument(std::wstring(winrt::to_hstring(data)),draft))return false;
        map=std::move(draft);note=L"已导入草稿，保存后生效";
    }else{
        if(!GetSaveFileNameW(&dialog))return true;
        if(!ExportKeys(path,map))return false;
        note=L"已导出当前键位";
    }
    return true;
}catch(...){return false;}
}
void InkApp::LoadShortcuts(){
    std::wstring text(32768,0);DWORD bytes=DWORD(text.size()*sizeof(wchar_t));
    KeyMap next;PenDefaults prefs;bool loaded=false;
    if(RegGetValueW(HKEY_CURRENT_USER,shortcutPath.c_str(),L"Shortcuts",RRF_RT_REG_SZ,nullptr,text.data(),&bytes)==ERROR_SUCCESS && bytes>=2){
        text.resize(bytes/2-1);loaded=ReadKeyDocument(text,next,&prefs);
    }else{
        SavedKeys saved{};bytes=sizeof(saved);
        if(RegGetValueW(HKEY_CURRENT_USER,shortcutPath.c_str(),L"Shortcuts",RRF_RT_REG_BINARY,nullptr,&saved,&bytes)==ERROR_SUCCESS &&
           saved.version==1 && saved.defaults.Valid() && bytes>=offsetof(SavedKeys,entries) &&
           (bytes - offsetof(SavedKeys,entries))%sizeof(SavedKeys::Pair)==0){
            prefs=saved.defaults;std::array<bool,KeyMap::count> seen{};next.slots.fill(0);
            for(auto& row:saved.entries){
                int i=KeyMap::Index(row.id);if(i<0 || seen[i])continue;
                seen[i]=true;next.slots[i*2]=row.first;next.slots[i*2+1]=row.second;
            }
            for(int j=0;j<KeyMap::count*2;++j)if(!seen[j/2] && next.Owner(KeyMap::Default(j))<0)next.slots[j]=KeyMap::Default(j);
            loaded=next.Valid();
        }
    }
    if(loaded){next.Refresh();m_keys=std::move(next);m_defaults=prefs;ApplyPenDefaults(m_defaults);}
    SyncShortcuts();
}
bool InkApp::SavePreferences(KeyMap keys,PenDefaults defaults)try{
    if(!keys.Valid() || !defaults.Valid())return false;
    keys.Refresh();auto text=KeyDocument(keys,&defaults);
    if(RegSetKeyValueW(HKEY_CURRENT_USER,shortcutPath.c_str(),L"Shortcuts",REG_SZ,text.c_str(),DWORD((text.size()+1)*2))!=ERROR_SUCCESS)return false;
    m_defaults=defaults;m_keys=std::move(keys);SyncShortcuts();UpdateTitle();
    return true;
}catch(...){return false;}
void InkApp::SyncShortcuts(){
    auto i=KeyMap::Index(SolveQuestion)*2;
    std::vector<UINT> classroom;
    for(int n=0;n<KeyMap::count;++n)if(KeyMap::PanelAction(KeyMap::entries[n].id))
        for(int j=n*2;j<n*2+2;++j)if(m_keys.slots[j])classroom.push_back(m_keys.slots[j]);
    m_ai.SetPanelKeys(m_keys.slots[i],m_keys.slots[i+1],m_keys.Label(SolveQuestion),classroom);
}
void InkApp::OpenShortcuts(){
    if(m_proposal.Visible() || HasGesture() || lesson.guard.Contact() || m_tour.Visible() || m_editor.Visible())return;
    ClearSideGuard();
    if(lesson.mode==Mode::Solve){lesson.mode=Mode::Write;m_toastUntilMs=0;}
    auto& e=m_editor;e={};e.draft=m_keys;e.Switch(0);e.restorePanel=m_ai.SetVisible(false);
    m_spaceDown=m_hoverVisible=m_hoverEraser=false;m_hoveredBtn=-1;
    RequestRender();
}
void InkApp::ShortcutAction(int id){
    using E=ShortcutEditor;
    auto& e=m_editor;
    if(id<0 || !e.Visible())return;
    if(id==E::Import || id==E::Export){
        e.Stop();e.focus=KeyMap::First(e.page)*2;
        if(!TransferKeys(m_hwnd,e.draft,id==E::Import,e.note))e.note=L"无法读写，请检查文件和键位冲突";
    }else if(id==E::Cancel || id==E::Save){
        if(id==E::Save){
            if(e.recording>=0 || e.confirmDefaults || !e.draft.Valid())return;
            if(!SavePreferences(e.draft,m_defaults)){
                e.note=L"保存失败，请检查当前用户的设置权限";RequestRender();return;
            }
        }
        if(e.restorePanel)m_ai.SetVisible(true);
        e.page=-1;
        if(id==E::Save)ShowToast(L"快捷键已保存");
    }else if(id>=E::CellStart){
        if(!e.InPage(id-E::CellStart))return;
        e.Stop();e.recording=e.focus=id-E::CellStart;
    }else if(id>=E::TabStart)e.Switch(id-E::TabStart);
    else if(id==E::Clear)e.Assign(0);
    else if(id==E::Reset){e.Stop();e.confirmDefaults=true;}
    else if(id==E::Abort)e.Stop();
    else if(id==E::Swap){
        if(e.confirmDefaults)e.draft.Reset();
        else if(e.conflict>=0 && e.conflict<KeyMap::count*2 && e.InPage(e.recording))std::swap(e.draft.slots[e.recording],e.draft.slots[e.conflict]);
        e.Stop();
    }
    RequestRender();
}
void InkApp::EditorKey(UINT vk,UINT mods){
    using E=ShortcutEditor;
    auto& e=m_editor;
    if(e.Captured())return;
    if(vk==VK_ESCAPE){ShortcutAction(e.recording>=0 || e.confirmDefaults?E::Abort:E::Cancel);return;}
    if(e.conflict>=0 || e.confirmDefaults){
        if(vk==VK_RETURN && !mods){ShortcutAction(E::Swap);return;}
        if(e.confirmDefaults)return;
    }
    if(vk==VK_SHIFT || vk==VK_CONTROL || vk==VK_MENU || vk==VK_LWIN || vk==VK_RWIN)return;
    if(e.recording>=0)e.Assign(mods|vk);
    else if(mods==KeyMap::ctrl && vk==VK_RETURN)ShortcutAction(E::Save);
    else if(!mods){
        int begin=KeyMap::First(e.page)*2,end=KeyMap::First(e.page+1)*2;
        if(vk==VK_PRIOR || vk==VK_NEXT){
            e.Switch((e.page+KeyMap::categories+(vk==VK_NEXT?1:-1))%KeyMap::categories);RequestRender();return;
        }
        if(!e.InPage(e.focus)){e.focus=begin;RequestRender();return;}
        if(vk==VK_LEFT || vk==VK_RIGHT)e.focus^=1;
        if(vk==VK_UP || vk==VK_DOWN)e.focus=begin+(e.focus-begin+(vk==VK_DOWN?2:-2)+end-begin)%(end-begin);
        if(vk==VK_TAB)e.focus=begin+(e.focus-begin+1)%(end-begin);
        if(vk==VK_RETURN)ShortcutAction(E::CellStart+e.focus);
        if(vk==VK_DELETE || vk==VK_BACK)e.draft.slots[e.focus]=0;
    }
    RequestRender();
}
bool InkApp::LessonKey(WPARAM key,bool ctrl,bool shift,bool repeat,bool alt){
    const UINT code=UINT(key)|(ctrl?KeyMap::ctrl:0)|(shift?KeyMap::shift:0)|(alt?KeyMap::alt:0);
    if(code==KeyMap::settings){if(!repeat)OpenShortcuts();return true;}
    int id=m_keys.Lookup(code);
    if(!id)return false;
    if(repeat && id!=Thin && id!=Thick && id!=PrevSheet && id!=NextSheet && id!=BackStep && id!=ForwardStep)return true;
    if(HasGesture()){
        if(id==BackStep){FinishGesture(true);return true;}
        if(id==SaveBoard || id==OpenBoard || id==ImportBook || id==QuickPng)FinishGesture();
        else return true;
    }
    switch(id){
    case BlackInk:case PurpleInk:case RedInk:SelectPreset(id-BlackInk);break;
    case Marker:SelectTool(ToolKind::Highlighter);break;
    case Rubber:SelectTool(ToolKind::Eraser);break;
    case LassoTool:SelectTool(ToolKind::Lasso);break;
    case PanTool:SelectTool(ToolKind::Hand);break;
    case Thin:case Thick:AdjustWidth(id==Thin?-1.f:1.f);break;
    case BackStep:Undo();break;
    case ForwardStep:Redo();break;
    case FocusView:m_focusMode=!m_focusMode;RequestRender();break;
    case FitView:FitToContent();break;
    case PrevSheet:case NextSheet:JumpPdfPage(id==PrevSheet?-1:1);break;
    case NewBoard:SwitchDocument(FileAction::New);break;
    case OpenBoard:SwitchDocument(FileAction::Open);break;
    case SaveBoard:SwitchDocument(FileAction::SaveAs);break;
    case RecoverBoard:SwitchDocument(FileAction::Recover);break;
    case LastBoard:SwitchDocument(FileAction::LastSaved);break;
    case ImportBook:DoImportPdf(OpenPdfDialog(m_hwnd));break;
    case QuickPng:case OptionsPng:DoExportPng(id==OptionsPng);break;
    case HelpTour:OpenTutorial();break;
    case Pressure:ExecuteHudButton({{},HudAction::TogglePressure});break;
    case ShapeHold:ExecuteHudButton({{},HudAction::ToggleShapeHold});break;
    case PaperStyle:ExecuteHudButton({{},HudAction::TogglePaper});break;
    case FilePopup:ShowFileMenu();break;
    default:DoCommand(id);break;
    }
    return true;
}
} // namespace ink

