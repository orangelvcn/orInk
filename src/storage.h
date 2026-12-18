#pragma once
#include "ink_types.h"

namespace ink {
inline constexpr size_t kMaxStrokes = 1000000;
inline constexpr size_t kMaxPoints = 4000000;
inline constexpr size_t kTotalPoints = 32000000;
std::wstring NativePath(std::wstring path);
std::wstring RecoveryPath(const std::wstring& path);
std::wstring PreviousVersion(const std::wstring& path);
bool IsBackupPath(const std::wstring& path);


// Exclusive writer for the lifetime of the open document. File sharing works
// across processes and sessions, including different spellings of the path.
class DocumentLock {
    HANDLE file = INVALID_HANDLE_VALUE;
public:
    DocumentLock() = default;
    DocumentLock(const DocumentLock&) = delete;
    ~DocumentLock() { if (file != INVALID_HANDLE_VALUE) CloseHandle(file); }
    void Swap(DocumentLock& other) { std::swap(file, other.file); }
    bool Acquire(const std::wstring& path, HWND owner);
};

struct Snapshot {
    std::string header;
    std::vector<std::shared_ptr<const std::string>> parts;
    std::string Flatten() const;
};
enum class CaptureStatus { Ready, Continue, Invalid };
CaptureStatus CollectSnapshot(Document& doc, Snapshot& snap, bool timed = false, const Pt* committedView = nullptr);
bool ReadSnapshot(Document& doc, const Snapshot& snap);
// Immutable snapshot contains no Direct2D or UI objects. Empty means invalid.
std::string CaptureDocument(const Document& doc);
bool WriteSnapshot(const Snapshot& snapshot, const std::wstring& filePath, bool exclusive=false);
bool SaveDocumentBinary(const Document& doc, const std::wstring& filePath);
bool ReadDocumentBinary(Document& doc, const std::wstring& filePath);
std::wstring ChooseInkFile(HWND owner, bool save);
std::wstring TemporaryFileName(const std::wstring& path);
} // namespace ink
