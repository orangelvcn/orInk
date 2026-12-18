#pragma once
#include "storage.h"

namespace ink {
inline std::wstring WorkFile(){
    wchar_t dir[32768]{};
    auto n=GetTempPathW(ARRAYSIZE(dir),dir);
    return n && n<ARRAYSIZE(dir)?TemporaryFileName(std::wstring(dir)+L"x"):L"";
}
struct Scratch {
    std::wstring name=WorkFile();
    ~Scratch(){if(!name.empty()) DeleteFileW(name.c_str());}
};
} // namespace ink
