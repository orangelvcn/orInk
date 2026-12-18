#pragma once
#include <windows.h>
#include <memory>
#include <string>
#include <vector>

namespace ink::ai {
constexpr UINT PickMessage=WM_APP+47,InsertMessage=WM_APP+48,AgentMessage=WM_APP+49,RunMessage=WM_APP+50,StopMessage=WM_APP+51,ClassKeyMessage=WM_APP+52;
class Panel {
public:
    bool Prepare(HWND owner);
    void Show(HWND owner,bool settings=false);
    void SetPanelKeys(UINT first,UINT second,const std::wstring& label,const std::vector<UINT>& keys);
    bool Submit(HWND owner,std::vector<unsigned char> png);
    std::string TakePlot();
    std::wstring TakeAgent();
    std::wstring TakeTask();
    void WriterStatus(const std::wstring& message,bool running);
    void AgentNotice(const std::wstring& error);
    bool Cancel();
    void Reset();
    void ChangeDocument();
    bool SetVisible(bool visible);
    void InsertResult(bool inserted);
#ifdef AI_TEST
    bool Ready();
    void Preview(const wchar_t* path);
    void TestSize(int width,int height);
    void Script(const wchar_t* js);
    bool TestPassed();
#endif
private:
    struct State;
    UINT firstKey='Q',secondKey=VK_F7;
    std::wstring pickLabel=L"Q / F7";
    std::vector<UINT> classroom;
    std::shared_ptr<State> state;
};
}
