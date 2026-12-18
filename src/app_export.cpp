#include "ink_app.h"
#include "pdf_writer.h"

namespace ink {

namespace {
struct ExportJob {
    Snapshot snapshot;
    std::shared_ptr<void> lease;
    std::shared_ptr<std::mutex> publish;
    std::vector<PdfPageItem> pages;
    std::wstring stem;
    float scale = 1;
    std::shared_ptr<std::atomic_bool> stop;
    std::wstring Name(size_t i) const { return stem+L"-"+std::to_wstring(i+1)+L".png"; }

    std::wstring Run() {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Scope { ~Scope() { winrt::uninit_apartment(); } } scope;
        for (size_t i=0;i<pages.size();++i) {
            if (*stop) return L"已取消导出";
            if (GetFileAttributesW(NativePath(Name(i)).c_str())!=INVALID_FILE_ATTRIBUTES)
                return L"目标已有同名页面，请换一个文件名";
        }
        if (*stop) return L"已取消导出";
        Document doc;
        if (!ReadSnapshot(doc,snapshot)) return L"读取导出快照失败";
        snapshot={};
        auto loaded=ReadPdf(doc.pdfPath,stop);
        if(*stop)return L"已取消导出";
        if(!loaded.source)return L"无法独立读取导出讲义";
        doc.pdfSource=std::move(loaded.source);
        doc.pdfPages=std::move(pages);
        auto& sheets=doc.pdfPages;
        std::vector<std::vector<size_t>> byPage(sheets.size());
        for (size_t i=0;i<doc.strokes.size();++i) {
            if (*stop) return L"已取消导出";
            auto box=doc.strokes[i].bounds;
            auto it=std::lower_bound(sheets.begin(),sheets.end(),box.top,
                [](const PdfPageItem& p,float y){ return p.y+p.h<y; });
            for (;it!=sheets.end() && it->y<=box.bottom;++it)
                if (box.right>=it->x && box.left<=it->x+it->w)
                    byPage[it-sheets.begin()].push_back(i);
        }
        if (*stop) return L"已取消导出";
        Renderer worker;
        if (!worker.Init(nullptr,1,1,1)) return L"无法创建独立导出设备";
        for (size_t i=0;i<sheets.size();++i) {
            if (*stop) return L"已取消导出，已完成的页面已保留";
            std::wstring err;
            PngOptions config{scale,int(i),nullptr,true,&byPage[i],stop.get()};
            config.publish=publish.get();
            if (!ExportDocumentToPng(worker,doc,Name(i),err,config)) {
                if (*stop) return L"已取消导出，已完成的页面已保留";
                return L"第 "+std::to_wstring(i+1)+L" 页导出失败："+err;
            }
            for (size_t idx:byPage[i]) doc.strokes[idx].InvalidateGpu();
        }
        return L"已逐页导出 PNG";
    }
};

} // namespace

void InkApp::ExportPdf() try {
    if(m_exportTask.valid()){ShowToast(L"已有导出任务");return;}
    auto revision=m_revision;auto source=m_doc.pdfSource;auto active=m_autosavePath;
    wchar_t path[32768]=L"课堂讲义.pdf";
    OPENFILENAMEW ofn{sizeof(ofn)};ofn.hwndOwner=m_hwnd;ofn.lpstrFilter=L"PDF (*.pdf)\0*.pdf\0";
    ofn.lpstrDefExt=L"pdf";ofn.lpstrFile=path;ofn.nMaxFile=ARRAYSIZE(path);
    ofn.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST;
    if(!GetSaveFileNameW(&ofn))return;
    std::wstring dest=path;
    auto ext=wcsrchr(path,L'.');
    if(!ext || _wcsicmp(ext,L".pdf")){ShowToast(L"请选择 PDF 文件名");return;}
    if(GetFileAttributesW(NativePath(dest).c_str())!=INVALID_FILE_ATTRIBUTES){
        // Preserve the source and previously distributed handouts. Offer a
        // numbered sibling without making the teacher go through Save As again.
        auto stem=dest.substr(0,dest.size()-4);
        for(int n=2;n<=9999;++n){
            dest=stem+L" ("+std::to_wstring(n)+L").pdf";
            auto name=NativePath(dest);
            if(GetFileAttributesW(name.c_str())==INVALID_FILE_ATTRIBUTES){
                if(GetLastError()==ERROR_FILE_NOT_FOUND)break;
                ShowToast(L"请检查 PDF 路径和访问权限");return;
            }
            if(n==9999 || dest.size()>=32760){ShowToast(L"无法创建副本，请选择其他 PDF 文件名");return;}
        }
        auto prompt=L"同名 PDF 已存在。保留原件，另存为以下文件吗？\n\n"+dest;
        if(MessageBoxW(m_hwnd,prompt.c_str(),L"导出批注 PDF",MB_YESNO|MB_ICONQUESTION)!=IDYES)return;
    }
    if(m_exportTask.valid() || active!=m_autosavePath || source!=m_doc.pdfSource || m_revision!=revision ||
       (!m_doc.pdfPath.empty() && m_doc.pdfPages.empty())){ShowToast(L"讲义已变化或缺失，请重试");return;}
    PdfJob plan(m_doc);
    if(!plan.path.empty() && !plan.lease){ShowToast(L"原讲义已变化或正被写入，请重新关联再导出");return;}
    if(plan.pages.empty()){ShowToast(L"没有可导出的公开内容");return;}
    m_exportStop=std::make_shared<std::atomic_bool>(false);
    std::packaged_task<std::wstring()> job([plan=std::move(plan),dest=std::move(dest),stop=m_exportStop]() mutable {
        return plan.Run(dest,stop);
    });
    auto future=job.get_future();
    m_pdfWriter=std::jthread(std::move(job));
    m_exportTask=std::move(future);
    SetTimer(m_hwnd,kTimerBatch,100,nullptr);
    ShowToast(L"正在导出公开内容，幕布下的原题也会导出");
} catch(...) {ShowToast(L"无法生成 PDF 快照");}

void InkApp::BeginBatch(const std::wstring& stem,float scale) try {
    if (m_exportTask.valid()) { ShowToast(L"正在逐页导出，按 Esc 可取消"); return; }
    ExportJob job;
    if (CollectSnapshot(m_doc,job.snapshot)!=CaptureStatus::Ready) {
        ShowToast(L"无法创建导出快照");
        return;
    }
    job.lease=PinPdfSource(m_doc);
    if(!job.lease){ShowToast(L"原讲义已变化或正被写入，请重新关联再导出");return;}
    job.publish=m_publish;
    for (const auto& pg:m_doc.pdfPages)
        job.pages.push_back({pg.x,pg.y,pg.w,pg.h,pg.pageIndex,{},pg.gaps,pg.sourceHeight});
    job.stem=stem;
    job.scale=scale;
    job.stop=m_exportStop=std::make_shared<std::atomic_bool>(false);
    // The worker owns a frozen snapshot, a private renderer and no window pointers.
    std::packaged_task<std::wstring()> task([job=std::move(job)]() mutable { return job.Run(); });
    auto result=task.get_future();
    std::thread(std::move(task)).detach();
    m_exportTask=std::move(result);
    SetTimer(m_hwnd,kTimerBatch,100,nullptr);
    ShowToast(L"正在后台逐页导出，按 Esc 可取消");
} catch (...) { ShowToast(L"无法启动导出"); }

void InkApp::StopExports() {
    if(m_exportStop)*m_exportStop=true;
    if(m_pdfWriter.joinable())m_pdfWriter.join();
    // The PNG worker uses only its private memory outside this section.
    std::lock_guard guard(*m_publish);
}

void InkApp::CompleteBatch() {
    if (!m_exportTask.valid() || m_exportTask.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
    KillTimer(m_hwnd,kTimerBatch);
    try { ShowToast(m_exportTask.get()); }
    catch (...) { ShowToast(L"导出失败，已完成的页面已保留"); }
}

void InkApp::DoExportPng(bool options) {
    if (!m_doc.pdfPath.empty() && m_doc.pdfPages.empty()) {
        ShowToast(L"底图缺失，请从文件菜单重新关联后再导出");
        return;
    }
    // Native menus and save dialogs can dispatch nested import/document messages.
    auto revision=m_revision;
    auto pathAtStart=m_autosavePath;
    auto source=m_doc.pdfSource;
    auto selection=m_selected;
    const auto changed=[&] {
        if (m_revision==revision && m_autosavePath==pathAtStart && source==m_doc.pdfSource &&
            m_selected==selection) return false;
        ShowToast(L"板书或底图已切换，已取消导出，请重新选择");
        return true;
    };
    PngOptions config;
    config.white=IsDark(lesson.theme,m_doc);
    bool batch = false;
    if (options) {
        HMENU menu = CreatePopupMenu();
        bool pdf = !m_doc.pdfPages.empty();
        for (UINT i=0; i<3; ++i) {
            HMENU sizes = CreatePopupMenu();
            AppendMenuW(sizes,MF_STRING,10*i+1,L"整张画布");
            if (pdf) {
                AppendMenuW(sizes,MF_STRING,10*i+2,L"当前页");
                AppendMenuW(sizes,MF_STRING|(m_exportTask.valid()?MF_GRAYED:0),10*i+3,
                    m_exportTask.valid()?L"全部页面 · 请等待当前导出":L"全部页面 · 每页一张");
            }
            if (!m_selected.empty() && !lesson.privateInk) AppendMenuW(sizes,MF_STRING,10*i+4,L"选中笔迹及底图");
            if (IsDark(lesson.theme,m_doc))AppendMenuW(sizes,MF_STRING,10*i+5,L"整张画布 · 保留深色底");
            AppendMenuW(menu,MF_POPUP,UINT_PTR(sizes),i==0 ? L"1×" : i==1 ? L"2×" : L"4×");
        }
        POINT p{};
        if (m_menuAnchor) p = *m_menuAnchor;
        else { GetCursorPos(&p); p.y+=8; }
        int pick = TrackPopupMenu(menu,TPM_RETURNCMD,p.x,p.y,0,m_hwnd,nullptr);
        DestroyMenu(menu);
        if (!pick || changed()) return;
        config.scale = float(1 << (pick/10));
        if (pick%10==2) config.page = CurrentPage();
        if (pick%10==3) batch = true;
        if (pick%10==4) config.selection = &m_selected;
        if (pick%10==5) config.theme=lesson.theme;
    }
    if(batch && m_exportTask.valid()){ShowToast(L"已有导出任务，按 Esc 可取消");return;}
    auto path = SavePngDialog(m_hwnd,batch?m_doc.pdfPages.size():0);
    if (path.empty() || changed()) return;
    auto ext = path.find_last_of(L'.');
    if (ext==std::wstring::npos || _wcsicmp(path.c_str()+ext,L".png")) {
        ShowToast(L"请选择 PNG 文件名");
        return;
    }
    std::wstring err;
    if (batch) {
        BeginBatch(path.substr(0,ext),config.scale);
    } else if (ExportDocumentToPng(m_renderer,m_doc,path,err,config)) {
        ShowToast(L"已导出 PNG");
    } else ShowToast(L"导出失败："+err);
}

} // namespace ink
