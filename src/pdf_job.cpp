#include "pdf_writer.h"
#include "scratch.h"
#include <fstream>
#include <winrt/base.h>

namespace ink {
PdfJob::PdfJob(const Document& doc):path(doc.pdfPath),lease(PinPdfSource(doc)) {
    if(!path.empty() && !lease)return;
    for(const auto& p:doc.pdfPages)
        pages.push_back({p.x,p.y,p.w,p.h,p.pageIndex,{},p.gaps,p.sourceHeight});
    for(auto& a:doc.strokes)if(!a.teacher){
        auto& copy=strokes.emplace_back(a);
        copy.InvalidateGpu();
    }
    if(pages.empty() && path.empty()){
        D2D1_RECT_F b{};
        if(ComputeDocumentBounds(doc,b,false))
            pages.push_back({b.left-36,b.top-36,b.right-b.left+72,b.bottom-b.top+72,-1,{},{}});
    }
}

namespace {
std::wstring FindPython() {
    wchar_t paths[32768]{},python[32768]{};
    auto len=GetEnvironmentVariableW(L"PATH",paths,ARRAYSIZE(paths));
    if(!len || len>=ARRAYSIZE(paths))return {};
    auto n=SearchPathW(paths,L"python.exe",nullptr,ARRAYSIZE(python),python,nullptr);
    if(!n || n>=ARRAYSIZE(python) || GetFileAttributesW(python)==INVALID_FILE_ATTRIBUTES)return {};
    // The Microsoft Store placeholder must not open an install prompt during a class.
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if(!GetFileAttributesExW(python,GetFileExInfoStandard,&info) ||
       (!info.nFileSizeLow && !info.nFileSizeHigh))return {};
    return python;
}

bool MergeSource(const std::wstring& python,const std::wstring& input,
                 const std::wstring& layout,const std::wstring& output,const std::shared_ptr<std::atomic_bool>& stop) {
    auto module=GetModuleHandleW(nullptr);
    auto resource=FindResourceW(module,MAKEINTRESOURCEW(101),RT_RCDATA);
    auto embedded=resource?LockResource(LoadResource(module,resource)):nullptr;
    if(!embedded)return false;
    Scratch script;
    std::ofstream py(script.name,std::ios::binary);
    py.write(static_cast<const char*>(embedded),SizeofResource(module,resource));
    py.close();if(!py)return false;
    auto quote=[](const std::wstring& name){return L"\""+name+L"\"";};
    auto cmd=quote(python)+L" -I "+quote(script.name)+L" "+quote(input)+L" "+quote(layout)+L" "+quote(output);
    if(cmd.size()>=32767)return false;
    // Assign the suspended helper before it can run or start child processes.
    winrt::handle job{CreateJobObjectW(nullptr,nullptr)};
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if(!job || !SetInformationJobObject(job.get(),JobObjectExtendedLimitInformation,&limits,sizeof(limits)))
        return false;
    STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
    if(*stop)return false;
    if(!CreateProcessW(python.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED,nullptr,nullptr,&si,&pi))
        return false;
    winrt::handle process{pi.hProcess},thread{pi.hThread};
    if(!AssignProcessToJobObject(job.get(),process.get()) || ResumeThread(thread.get())==DWORD(-1)) {
        TerminateProcess(process.get(),ERROR_CANCELLED);
        WaitForSingleObject(process.get(),INFINITE);
        return false;
    }
#ifdef LESSON_TEST
    if(onPdfStart)onPdfStart(process.get(),input,script.name,output);
#endif
    DWORD status;
    do {
        status=WaitForSingleObject(process.get(),20);
    } while(status==WAIT_TIMEOUT && !*stop);
    if(status!=WAIT_OBJECT_0) {
        // Closing our own job terminates just this export. Reap it before deleting its files.
        job.close();
        WaitForSingleObject(process.get(),INFINITE);
    }
    if(*stop)return false;
    DWORD code=1;GetExitCodeProcess(process.get(),&code);
    return code==0;
}
} // namespace

std::wstring PdfJob::Run(const std::wstring& dest,const std::shared_ptr<std::atomic_bool>& stop) try {
    if(*stop)return L"已取消导出";
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    struct Apartment { ~Apartment(){winrt::uninit_apartment();} } apartment;
    Scratch output{TemporaryFileName(dest)};
    PdfLoad source;
    bool merged=false;
    if(!path.empty()){
        source=ReadPdf(path,stop);
        if(*stop)return L"已取消导出";
        if(!lease || !source.source)return L"原讲义无法打开，请重新关联";
        auto python=FindPython();
        if(!python.empty()) {
            Scratch overlay,layout;
            WriteVectorPages(*this,source,overlay.name,layout.name,*stop);
            merged=MergeSource(python,overlay.name,layout.name,output.name,stop);
        }
    }
    if(*stop)return L"已取消导出";
    if(!merged)WriteVectorPages(*this,source,output.name,{},*stop);
    if(*stop)return L"已取消导出";
    if(!MoveFileExW(output.name.c_str(),NativePath(dest).c_str(),MOVEFILE_WRITE_THROUGH))
        return L"无法写入，请使用新的 PDF 文件名";
    return !merged && !path.empty()?L"已导出矢量批注，讲义底图为图片，原文不可搜索":L"已导出带批注的 PDF";
} catch(...) {
    return *stop?L"已取消导出":L"PDF 导出失败，请检查讲义、磁盘空间和图形设备";
}
} // namespace ink
