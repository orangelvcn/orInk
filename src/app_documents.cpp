#include "ink_app.h"

namespace ink {

void InkApp::UpdateTitle() {
    std::wstring title = L"InkStudio · " + m_autosavePath;
    if (!m_doc.pdfPath.empty() && m_doc.pdfPages.empty())
        title += m_pdfTask.valid()
            ? L"  [正在读取底图]" : L"  [底图缺失，请用文件菜单重新关联]";
    if (!m_recoveryCopy.empty()) title += L"   [恢复副本] "+m_recoveryCopy;
    SetWindowTextW(m_hwnd, title.c_str());
}

void InkApp::RestorePdfLink() {
    if (!m_doc.pdfPath.empty() && m_doc.pdfPages.empty()) DoImportPdf(m_doc.pdfPath,true);
    UpdateTitle();
}

bool InkApp::RestoreAtStartup(const std::wstring& directory) {
    m_autosavePath = directory + L"\\autosave.ink";
    if (!m_lock.Acquire(m_autosavePath, m_hwnd)) {
        if (GetLastError() != ERROR_SHARING_VIOLATION)
            MessageBoxW(m_hwnd, L"无法锁定板书，请检查目录的写入权限。", L"InkStudio", MB_ICONWARNING);
        return false;
    }
    bool missing = GetFileAttributesW(NativePath(m_autosavePath).c_str()) == INVALID_FILE_ATTRIBUTES &&
                   GetLastError() == ERROR_FILE_NOT_FOUND;
    if (!missing && ReadDocumentBinary(m_doc, m_autosavePath)) {
        ShowToast(L"已恢复上次板书");
    } else if (!missing || GetFileAttributesW(NativePath(PreviousVersion(m_autosavePath)).c_str()) != INVALID_FILE_ATTRIBUTES) {
        bool recovered = ReadDocumentBinary(m_doc, PreviousVersion(m_autosavePath));
        auto path = RecoveryPath(m_autosavePath);
        DocumentLock recovery;
        if (!recovery.Acquire(path, m_hwnd)) return false;
        m_lock.Swap(recovery);
        m_autosavePath = path;
        ShowToast(recovered ? L"原存档异常，已从备份恢复到独立副本" : L"原存档读取失败，已保留原件并改用独立文件");
        if (recovered) ScheduleAutoSave();
    }
    RestorePdfLink();
    return true;
}

void InkApp::SaveFailed() {
    KillTimer(m_hwnd,kTimerCheckpoint);
    m_retryAt = NowMs()+3000;
    ShowToast(L"保存失败，原件已保留。请检查空间或另存板书");
    SetTimer(m_hwnd, kTimerAutoSave, 3000, nullptr);
}

void InkApp::MarkSaved() {
    m_retryAt = 0;
    m_doc.dirty = false;
    KillTimer(m_hwnd, kTimerAutoSave);
    KillTimer(m_hwnd, kTimerCheckpoint);
}

void InkApp::CompleteSave(bool wait) {
    if (!m_saveTask.valid()) return;
    if (!wait && m_saveTask.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    KillTimer(m_hwnd, kTimerSaveComplete);
    bool ok = false;
    try { ok = m_saveTask.get(); }
    catch (...) { ok = false; }
    if (!ok) { SaveFailed(); return; }
    if (m_savedRevision == m_revision) MarkSaved();
    else if (m_doc.dirty) {
        SetTimer(m_hwnd,kTimerCheckpoint,2000,nullptr);
        SetTimer(m_hwnd,kTimerAutoSave,800,nullptr);
    }
    NotifyBackup();
}

void InkApp::NotifyBackup() {
    auto previous=PreviousVersion(m_autosavePath);
    if (previous!=m_autosavePath+L".bak")
        ShowToast(L"备份更新受阻，已保留上一版，可从文件菜单恢复");
}

void InkApp::RememberRecovery(const std::wstring& dest) {
    m_recoveryCopy=dest;
    UpdateTitle();
}

bool InkApp::ProtectRecovery() {
    if (m_protectedSource.empty()) return true;
    auto dest=RecoveryPath(m_autosavePath);
    Document original;
    Snapshot pinned;
    if (ReadDocumentBinary(original,m_protectedSource) &&
        CollectSnapshot(original,pinned)==CaptureStatus::Ready && WriteSnapshot(pinned,dest,true)) {
        m_protectedSource.clear();
        RememberRecovery(dest);
        ShowToast(L"所选版本已保存在 "+dest);
        return true;
    }
    ShowToast(L"无法保留恢复副本，已暂停覆盖原件，请将当前板书另存到其他目录");
    return false;
}

void InkApp::BeginAutoSave() {
    CompleteSave(false);
    if (!m_doc.dirty || m_saveTask.valid() || m_choosingRecovery) return;
    if (m_isErasing) {
        SetTimer(m_hwnd,kTimerAutoSave,250,nullptr);
        return;
    }
    double remaining = m_retryAt-NowMs();
    if (remaining>0) {
        // WM_TIMER can arrive just before the steady-clock deadline.
        SetTimer(m_hwnd,kTimerAutoSave,UINT(std::ceil(remaining)),nullptr);
        return;
    }
    m_retryAt = 0;
    if (!ProtectRecovery()) {
        KillTimer(m_hwnd,kTimerCheckpoint);
        m_retryAt=NowMs()+3000;
        SetTimer(m_hwnd,kTimerAutoSave,3000,nullptr);
        return;
    }
    Snapshot snapshot;
    auto status = CollectSnapshot(m_doc,snapshot,true,m_isPanning ? &m_panOrigin : nullptr);
    if (status==CaptureStatus::Continue) {
        SetTimer(m_hwnd,kTimerAutoSave,16,nullptr);
        return;
    }
    if (status==CaptureStatus::Invalid) { SaveFailed(); return; }
    KillTimer(m_hwnd,kTimerAutoSave);
    KillTimer(m_hwnd,kTimerCheckpoint);
    m_savedRevision = m_revision;
    try {
        m_saveTask = std::async(std::launch::async,
            [path=m_autosavePath, bytes=std::move(snapshot)] { return WriteSnapshot(bytes,path); });
        SetTimer(m_hwnd,kTimerSaveComplete,50,nullptr);
    } catch (...) { SaveFailed(); }
}

bool InkApp::FlushDocument() {
    CompleteSave(true);
    if (m_doc.dirty && !ProtectRecovery()) return false;
    if (m_doc.dirty) {
        Snapshot snapshot;
        if (CollectSnapshot(m_doc,snapshot)!=CaptureStatus::Ready || !WriteSnapshot(snapshot,m_autosavePath)) {
            SaveFailed();
            return false;
        }
        NotifyBackup();
    }
    MarkSaved();
    return true;
}

void InkApp::SwitchDocument(FileAction action) {
    if (m_choosingRecovery) return;
    if (action==FileAction::Recover || action==FileAction::LastSaved) {
        SwitchToFile(action,{});
        return;
    }
    auto path = ChooseInkFile(m_hwnd, action != FileAction::Open);
    if (!path.empty()) SwitchToFile(action, std::move(path));
}

void InkApp::SwitchToFile(FileAction action, std::wstring path) {
    const bool open = action == FileAction::Open;
    const bool recover = action==FileAction::Recover || action==FileAction::LastSaved;
    const bool backup = open && IsBackupPath(path);
    CompleteSave(true);
    if (!m_protectedSource.empty() && action!=FileAction::SaveAs && !ProtectRecovery()) return;
    std::wstring source = path;
    if (recover) source = action==FileAction::LastSaved ? m_autosavePath : PreviousVersion(m_autosavePath);
    bool separate = backup;
    if (backup) path = RecoveryPath(source);
    DocumentLock next;
    if (open && !next.Acquire(path,m_hwnd)) {
        ShowToast(L"文件已打开或不可写，当前板书未变");
        return;
    }
    Document candidate;
    if (open || recover) {
        if (!ReadDocumentBinary(candidate, source)) {
            if (!open || backup || !ReadDocumentBinary(candidate, PreviousVersion(source))) {
                ShowToast(recover ? L"所选版本尚不存在或无法读取，当前板书未变" : L"板书和备份无法读取，已保留当前内容");
                return;
            }
            path = RecoveryPath(source);
            DocumentLock copy;
            if (!copy.Acquire(path,m_hwnd)) { ShowToast(L"无法创建恢复副本"); return; }
            next.Swap(copy);
            separate = true;
        }
    } else if (action == FileAction::New) {
        candidate.camX = m_renderer.Width() * .5f;
        candidate.camY = m_renderer.ToolbarBottom() + 20 * m_renderer.DpiScale();
        candidate.camZ = m_renderer.DpiScale();
    }
    if(recover && path.empty()) {
        // Validate and hold this exact version before opening the nested dialog loop.
        m_choosingRecovery=true;
        path=ChooseInkFile(m_hwnd,true);
        m_choosingRecovery=false;
        if(path.empty())return;
    }
    auto failure=[&] {
        if (!recover) { ShowToast(L"文件已打开或不可写，当前板书未变"); return; }
        // Pin the requested version before any later autosave can rotate it.
        m_protectedSource=source;
        if (ProtectRecovery()) {
            ShowToast(L"目标写入失败，"+m_toastText);
        }
    };
    if (!open && !next.Acquire(path, m_hwnd)) { failure(); return; }
    if (recover || separate) {
        // Commit the selected version first. Never roll back this copy if the
        // following flush of unrelated edits fails.
        Snapshot snapshot;
        if (CollectSnapshot(candidate,snapshot)!=CaptureStatus::Ready ||
            !WriteSnapshot(snapshot,path,separate)) { failure(); return; }
    }
    if (action != FileAction::SaveAs && !FlushDocument()) {
        if (recover || separate) {
            RememberRecovery(path);
            ShowToast(L"当前修改尚未保存，恢复副本已写入 "+path);
        }
        return;
    }
    if (action==FileAction::SaveAs || action==FileAction::New) {
        Snapshot snapshot;
        auto& doc=action==FileAction::SaveAs ? m_doc : candidate;
        if (CollectSnapshot(doc,snapshot)!=CaptureStatus::Ready || !WriteSnapshot(snapshot,path)) {
            ShowToast(L"写入失败，已保留当前板书");
            return;
        }
    }
    m_protectedSource.clear();
    m_recoveryCopy.clear();
    if (action != FileAction::SaveAs) {
        ClearSelection();
        m_ai.ChangeDocument();lesson.ResetTransient();
        m_doc = std::move(candidate);
        m_alignedPage = SIZE_MAX;
    }
    MarkSaved();
    if (action != FileAction::SaveAs) CancelImport();
    m_lock.Swap(next);
    m_autosavePath = std::move(path);
    m_renderer.MarkDryDirty();
    ShowToast(separate ? L"已从备份恢复到独立副本，原文件已保留" : L"正在编辑独立板书");
    if (action == FileAction::SaveAs) UpdateTitle();
    else RestorePdfLink();
}

void InkApp::ScheduleAutoSave() {
    ++m_revision;
    if (m_doc.pdfSource) SetTimer(m_hwnd,kTimerPrefetch,300,nullptr);
    if ((!m_doc.dirty || m_saveTask.valid()) && !m_retryAt) SetTimer(m_hwnd, kTimerCheckpoint, 2000, nullptr);
    m_doc.dirty = true;
    if (!m_retryAt) SetTimer(m_hwnd, kTimerAutoSave, 800, nullptr);
}

} // namespace ink
