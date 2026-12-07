#include "fileops.h"
#include "util.h"
#include <set>
#include <map>
#include <cwctype>
#include <sddl.h>

using util::LongPath;
using util::Join;

namespace ops {

namespace {

struct Attr {
    bool exists = false;
    DWORD attrs = 0;
    DWORD tag = 0;          // 리파스 태그 (링크 종류)
    uint64_t size = 0;
    FILETIME mtime{};
    bool isDir() const { return exists && (attrs & FILE_ATTRIBUTE_DIRECTORY); }
    bool isReparse() const { return exists && (attrs & FILE_ATTRIBUTE_REPARSE_POINT); }
    // 다른 곳을 가리키는 링크(정션·심볼릭 링크 등)인지. 원드라이브 같은 클라우드 폴더는 링크가 아니라 진짜 폴더
    bool isLink() const { return isReparse() && (tag == 0 || IsReparseTagNameSurrogate(tag)); }
};

Attr GetAttr(const std::wstring& path) {
    Attr a;
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (GetFileAttributesExW(LongPath(path).c_str(), GetFileExInfoStandard, &d)) {
        a.exists = true;
        a.attrs = d.dwFileAttributes;
        a.size = util::ToU64(d.nFileSizeHigh, d.nFileSizeLow);
        a.mtime = d.ftLastWriteTime;
        if (a.attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
            // 태그를 못 읽으면 tag=0 → 링크로 보고 안으로 들어가지 않음 (안전한 쪽)
            HANDLE h = CreateFileW(LongPath(path).c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                FILE_ATTRIBUTE_TAG_INFO ti{};
                if (GetFileInformationByHandleEx(h, FileAttributeTagInfo, &ti, sizeof(ti))) a.tag = ti.ReparseTag;
                CloseHandle(h);
            }
        }
    }
    return a;
}

// 링크를 따라간 실제 파일 크기 (심볼릭 링크 파일 대비)
uint64_t RealFileSize(const std::wstring& path) {
    HANDLE h = CreateFileW(LongPath(path).c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return GetAttr(path).size;
    LARGE_INTEGER li{};
    GetFileSizeEx(h, &li);
    CloseHandle(h);
    return (uint64_t)li.QuadPart;
}

std::wstring FinalPath(const std::wstring& path) {
    HANDLE h = CreateFileW(LongPath(path).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return util::Lower(util::Normalize(path));
    wchar_t buf[4096];
    DWORD n = GetFinalPathNameByHandleW(h, buf, 4096, FILE_NAME_NORMALIZED);
    CloseHandle(h);
    if (n == 0 || n >= 4096) return util::Lower(util::Normalize(path));
    return util::Lower(std::wstring(buf, n));
}

// 실제로 같은 파일·폴더인지 (정션·심볼릭 링크·하드 링크·대소문자·짧은 이름 차이까지 구분)
bool FileIdentity(const std::wstring& path, FILE_ID_INFO& id) {
    HANDLE h = CreateFileW(LongPath(path).c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    memset(&id, 0, sizeof(id));
    BOOL ok = GetFileInformationByHandleEx(h, FileIdInfo, &id, sizeof(id));
    if (!ok) {
        BY_HANDLE_FILE_INFORMATION bi{};
        if (GetFileInformationByHandle(h, &bi)) {
            id.VolumeSerialNumber = bi.dwVolumeSerialNumber;
            memcpy(id.FileId.Identifier, &bi.nFileIndexLow, 4);
            memcpy(id.FileId.Identifier + 4, &bi.nFileIndexHigh, 4);
            ok = TRUE;
        }
    }
    CloseHandle(h);
    if (!ok) return false;
    // 일부 네트워크 드라이브는 번호를 0으로 돌려줌 → 비교에 쓰지 않음
    static const FILE_ID_128 zero{};
    return memcmp(&id.FileId, &zero, sizeof(zero)) != 0;
}

bool SameFile(const std::wstring& a, const std::wstring& b) {
    FILE_ID_INFO x{}, y{};
    if (!FileIdentity(a, x) || !FileIdentity(b, y)) return false;
    return x.VolumeSerialNumber == y.VolumeSerialNumber && memcmp(&x.FileId, &y.FileId, sizeof(x.FileId)) == 0;
}

// 덮어쓰기 실패 시 읽기 전용 속성을 되돌리기 위해 기억
struct ReadOnlyGuard {
    std::wstring path;
    DWORD attrs = INVALID_FILE_ATTRIBUTES;
    void Clear(const std::wstring& p) {
        path = p;
        attrs = GetFileAttributesW(LongPath(p).c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY))
            SetFileAttributesW(LongPath(p).c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
        else attrs = INVALID_FILE_ATTRIBUTES;
    }
    void Restore() {
        if (attrs != INVALID_FILE_ATTRIBUTES && GetFileAttributesW(LongPath(path).c_str()) != INVALID_FILE_ATTRIBUTES)
            SetFileAttributesW(LongPath(path).c_str(), attrs);
        attrs = INVALID_FILE_ATTRIBUTES;
    }
};

struct Child { std::wstring name; DWORD attrs; };

bool ListChildren(const std::wstring& dir, std::vector<Child>& out, DWORD& err) {
    out.clear();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(LongPath(Join(dir, L"*")).c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr,
                                FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND) { err = 0; return true; }
        return false;
    }
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        out.push_back({fd.cFileName, fd.dwFileAttributes});
    } while (FindNextFileW(h, &fd));
    err = GetLastError();
    FindClose(h);
    if (err == ERROR_NO_MORE_FILES) err = 0;
    return err == 0;
}

std::wstring TempName() {
    static std::atomic<unsigned> counter{0};
    unsigned v = (unsigned)GetTickCount64() ^ (GetCurrentProcessId() << 16) ^ (counter.fetch_add(1) * 2654435761u);
    wchar_t buf[32];
    swprintf(buf, 32, L"~fx%08x.fxpart", v);
    return buf;
}

void ClearReadOnly(const std::wstring& path) {
    DWORD a = GetFileAttributesW(LongPath(path).c_str());
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesW(LongPath(path).c_str(), a & ~FILE_ATTRIBUTE_READONLY);
}

void RemoveTemp(const std::wstring& tmp) {
    ClearReadOnly(tmp);
    DeleteFileW(LongPath(tmp).c_str());
}

void CopyDirTimes(const std::wstring& src, const std::wstring& dst) {
    HANDLE hs = CreateFileW(LongPath(src).c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (hs == INVALID_HANDLE_VALUE) return;
    FILETIME c, a, w;
    BOOL ok = GetFileTime(hs, &c, &a, &w);
    CloseHandle(hs);
    if (!ok) return;
    HANDLE hd = CreateFileW(LongPath(dst).c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (hd == INVALID_HANDLE_VALUE) return;
    SetFileTime(hd, &c, &a, &w);
    CloseHandle(hd);
}

class Engine {
public:
    Engine(const Request& r, Host& h) : req_(r), host_(h) {}

    Result Execute() {
        GetSystemTimeAsFileTime(&res_.started);
        switch (req_.kind) {
        case Kind::Copy:
        case Kind::Move: RunCopyMove(); break;
        case Kind::Delete: RunDelete(); break;
        case Kind::Recycle: RunRecycle(); break;
        }
        return std::move(res_);
    }

private:
    const Request& req_;
    Host& host_;
    Result res_;
    Progress prog_;
    ULONGLONG lastReport_ = 0;
    bool abort_ = false;
    // "이후 모두 동일하게" 기억
    bool fileAll_ = false, dirAll_ = false;
    ConflictAction fileAllAct_ = ConflictAction::Skip, dirAllAct_ = ConflictAction::Skip;
    std::vector<std::wstring> traversal_; // 순환 링크 감지용 (실제 경로)
    uint64_t fileBase_ = 0;               // 현재 파일 시작 시점의 누적 바이트

    // ── 진행 ──
    void Report(bool force = false) {
        ULONGLONG now = GetTickCount64();
        if (force || now - lastReport_ >= 60) {
            lastReport_ = now;
            host_.OnProgress(prog_);
        }
    }
    bool CheckStop() {
        host_.WaitIfPaused();
        if (host_.Cancelled()) { abort_ = true; res_.aborted = true; }
        return abort_;
    }

    // 오류 처리: true = 다시 시도
    bool HandleError(const std::wstring& path, DWORD err, const std::wstring& what) {
        if (abort_) return false;
        ErrorAction a = host_.OnError(path, err, what);
        if (a == ErrorAction::Retry) return true;
        if (a == ErrorAction::Abort) { abort_ = true; res_.aborted = true; }
        res_.failures.push_back({path, what + L" — " + util::ErrorText(err)});
        return false;
    }
    void AddFailure(const std::wstring& path, const std::wstring& why) { res_.failures.push_back({path, why}); }

    // ── 사전 집계 ──
    void Scan(const std::wstring& path, bool followDirLinks, int depth = 0) {
        if (CheckStop() || depth > 512) return;
        Attr a = GetAttr(path);
        if (!a.exists) return;
        if (!a.isDir()) {
            prog_.filesTotal++;
            prog_.bytesTotal += a.isReparse() ? RealFileSize(path) : a.size;
            return;
        }
        if (a.isLink() && !followDirLinks) { prog_.filesTotal++; return; }
        std::vector<Child> kids; DWORD err = 0;
        ListChildren(path, kids, err);
        for (auto& k : kids) Scan(Join(path, k.name), followDirLinks, depth + 1);
    }

    // ── 충돌 ──
    enum class Res { Proceed, Skip, Abort };

    // target이 있으면 사용자에게 묻고 target/replace/merge를 정함
    Res ResolveConflict(const std::wstring& src, const Attr& sa, std::wstring& target, bool& replace, bool& merge) {
        replace = merge = false;
        Attr ta = GetAttr(target);
        if (!ta.exists) return Res::Proceed;

        // 원본과 대상이 같은 항목 → 복사는 "이름 (2)" 사본, 이동은 할 일 없음
        if (util::PathEquals(src, target) || SameFile(src, target)) {
            if (req_.kind == Kind::Move) return Res::Skip;
            target = Join(util::Parent(target), util::UniqueName(util::Parent(target), util::FileName(target), sa.isDir()));
            return Res::Proceed;
        }

        bool srcDir = sa.isDir();
        ConflictAction act;
        if (srcDir && dirAll_) act = dirAllAct_;
        else if (!srcDir && fileAll_) act = fileAllAct_;
        else {
            ConflictInfo ci;
            ci.src = src; ci.dst = target;
            ci.srcIsDir = srcDir; ci.dstIsDir = ta.isDir();
            ci.srcSize = srcDir ? 0 : sa.size; ci.dstSize = ta.isDir() ? 0 : ta.size;
            ci.srcTime = sa.mtime; ci.dstTime = ta.mtime;
            ConflictAnswer ans = host_.OnConflict(ci);
            act = ans.action;
            if (ans.applyToAll) {
                if (srcDir) { dirAll_ = true; dirAllAct_ = act; }
                else { fileAll_ = true; fileAllAct_ = act; }
            }
        }

        // 종류가 다르면(파일↔폴더) 덮어쓰기·합치기 불가 → 이름 바꾸기
        if (srcDir != ta.isDir() && (act == ConflictAction::Overwrite || act == ConflictAction::OverwriteIfNewer ||
                                     act == ConflictAction::Merge))
            act = ConflictAction::Rename;

        switch (act) {
        case ConflictAction::Abort: abort_ = true; res_.aborted = true; return Res::Abort;
        case ConflictAction::Skip: return Res::Skip;
        case ConflictAction::Rename:
            target = Join(util::Parent(target), util::UniqueName(util::Parent(target), util::FileName(target), srcDir));
            return Res::Proceed;
        case ConflictAction::Merge:
        case ConflictAction::Overwrite:
            if (srcDir) merge = true; else replace = true;
            return Res::Proceed;
        case ConflictAction::OverwriteIfNewer:
            if (srcDir) { merge = true; return Res::Proceed; }
            if (CompareFileTime(&sa.mtime, &ta.mtime) > 0) { replace = true; return Res::Proceed; }
            return Res::Skip;
        }
        return Res::Skip;
    }

    // ── 파일 복사 (임시 이름 → 확인 → 확정) ──
    static COPYFILE2_MESSAGE_ACTION CALLBACK CopyCb(const COPYFILE2_MESSAGE* msg, PVOID ctx) {
        auto* self = static_cast<Engine*>(ctx);
        if (msg->Type == COPYFILE2_CALLBACK_CHUNK_FINISHED) {
            uint64_t done = msg->Info.ChunkFinished.uliTotalBytesTransferred.QuadPart;
            self->prog_.bytesDone = self->fileBase_ + done;
            self->Report();
        }
        if (self->CheckStop()) return COPYFILE2_PROGRESS_CANCEL;
        return COPYFILE2_PROGRESS_CONTINUE;
    }

    // true = 대상에 확정됨
    bool CopyFileSafe(const std::wstring& src, const std::wstring& target, bool replace) {
        std::wstring dir = util::Parent(target);
        int nameClashes = 0;
        for (;;) {
            if (CheckStop()) return false;
            std::wstring tmp = Join(dir, TempName());
            uint64_t srcSize = RealFileSize(src);
            fileBase_ = prog_.bytesDone;

            COPYFILE2_EXTENDED_PARAMETERS p{};
            p.dwSize = sizeof(p);
            p.dwCopyFlags = COPY_FILE_FAIL_IF_EXISTS;
            p.pProgressRoutine = &Engine::CopyCb;
            p.pvCallbackContext = this;
            HRESULT hr = CopyFile2(LongPath(src).c_str(), LongPath(tmp).c_str(), &p);
            if (FAILED(hr)) {
                DWORD err = HRESULT_FACILITY(hr) == FACILITY_WIN32 ? HRESULT_CODE(hr) : (DWORD)hr;
                prog_.bytesDone = fileBase_;
                // 임시 이름이 우연히 겹침(다른 작업의 임시 파일) → 그 파일은 건드리지 않고 다른 이름으로
                if ((err == ERROR_FILE_EXISTS || err == ERROR_ALREADY_EXISTS) && !abort_ && ++nameClashes < 50) continue;
                RemoveTemp(tmp);
                if (abort_) return false;
                if (err == ERROR_REQUEST_ABORTED && CheckStop()) return false;
                if (HandleError(src, err, L"복사하지 못했습니다")) continue;
                return false;
            }
            // 크기 확인
            uint64_t got = GetAttr(tmp).size;
            if (got != srcSize) {
                RemoveTemp(tmp);
                prog_.bytesDone = fileBase_;
                if (HandleError(src, ERROR_CRC, L"복사본 크기가 원본과 다릅니다")) continue;
                return false;
            }
            // 확정
            DWORD flags = MOVEFILE_WRITE_THROUGH;
            ReadOnlyGuard ro;
            if (replace) { ro.Clear(target); flags |= MOVEFILE_REPLACE_EXISTING; }
            if (!MoveFileExW(LongPath(tmp).c_str(), LongPath(target).c_str(), flags)) {
                DWORD err = GetLastError();
                ro.Restore();
                RemoveTemp(tmp);
                prog_.bytesDone = fileBase_;
                if (HandleError(target, err, L"복사본을 확정하지 못했습니다")) continue;
                return false;
            }
            prog_.bytesDone = fileBase_ + srcSize;
            prog_.filesDone++;
            Report();
            return true;
        }
    }

    // ── 폴더 만들기 (원본 속성 반영) ──
    // 원본이 링크 폴더(정션·심볼릭 링크)면 템플릿을 쓰지 않음 — 템플릿 방식은 링크 자체를 복제해
    // 대상이 원본과 같은 곳을 가리키게 되고, 이어지는 내용 복사가 원본 폴더 안에 사본을 만들 수 있음
    bool EnsureDir(const std::wstring& src, const std::wstring& target, bool existsOk) {
        bool useTemplate = !GetAttr(src).isLink();
        for (;;) {
            if (existsOk && GetAttr(target).isDir()) return true;
            if (useTemplate && CreateDirectoryExW(LongPath(src).c_str(), LongPath(target).c_str(), nullptr)) return true;
            DWORD err = GetLastError();
            if (useTemplate && err == ERROR_ALREADY_EXISTS && GetAttr(target).isDir() && existsOk) return true;
            if (CreateDirectoryW(LongPath(target).c_str(), nullptr)) {
                if (!useTemplate) {
                    // 숨김·읽기 전용 등 일반 속성만 옮김 (링크 속성 제외)
                    DWORD a = GetAttr(src).attrs & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_ARCHIVE);
                    if (a) SetFileAttributesW(LongPath(target).c_str(), a);
                }
                return true;
            }
            err = GetLastError();
            if (HandleError(target, err, L"폴더를 만들지 못했습니다")) continue;
            return false;
        }
    }

    bool InTraversal(const std::wstring& fp) {
        for (auto& t : traversal_) if (t == fp) return true;
        return false;
    }

    // 폴더 내용을 target으로 복사 (target은 이미 있음). 실패가 하나도 없으면 true
    bool CopyDirContents(const std::wstring& src, const std::wstring& target) {
        std::wstring fp = FinalPath(src);
        if (InTraversal(fp)) { AddFailure(src, L"순환하는 링크 폴더라 건너뜀"); return false; }
        traversal_.push_back(fp);
        bool allOk = true;
        std::vector<Child> kids;
        for (;;) {
            DWORD err = 0;
            if (ListChildren(src, kids, err)) break;
            if (HandleError(src, err, L"폴더 내용을 읽지 못했습니다")) continue;
            traversal_.pop_back();
            return false;
        }
        for (auto& k : kids) {
            if (CheckStop()) { allOk = false; break; }
            if (!CopyItem(Join(src, k.name), target, false)) allOk = false;
        }
        traversal_.pop_back();
        CopyDirTimes(src, target);
        return allOk && !abort_;
    }

    // 항목 하나 복사. 성공(건너뜀 제외)하면 true
    bool CopyItem(const std::wstring& src, const std::wstring& destDir, bool topLevel) {
        if (CheckStop()) return false;
        Attr sa = GetAttr(src);
        if (!sa.exists) { AddFailure(src, L"원본을 찾을 수 없습니다"); return false; }
        prog_.current = src;
        Report();
        std::wstring target = Join(destDir, util::FileName(src));
        bool replace, merge;
        Res r = ResolveConflict(src, sa, target, replace, merge);
        if (r == Res::Abort) return false;
        if (r == Res::Skip) { res_.skipped++; if (topLevel) res_.topLevelTargets.push_back(target); return false; }
        if (topLevel) res_.topLevelTargets.push_back(target);

        if (!sa.isDir()) {
            bool ok = CopyFileSafe(src, target, replace);
            if (ok && topLevel) { res_.itemsDone++; if (!replace) res_.created.push_back({src, target}); }
            return ok;
        }
        if (!EnsureDir(src, target, merge)) return false;
        // 새로 만든 폴더는 일부만 복사돼도 되돌리기 대상 (원래 없던 폴더이므로)
        if (topLevel && !merge) res_.created.push_back({src, target});
        bool ok = CopyDirContents(src, target);
        if (topLevel && ok) res_.itemsDone++;
        return ok;
    }

    // ── 이동 ──
    bool DeleteSourceFile(const std::wstring& src) {
        for (;;) {
            ClearReadOnly(src);
            if (DeleteFileW(LongPath(src).c_str())) return true;
            DWORD err = GetLastError();
            if (HandleError(src, err, L"복사는 끝났지만 원본을 지우지 못했습니다(대상에 복사본 있음)")) continue;
            return false;
        }
    }

    bool RemoveEmptyDir(const std::wstring& dir) {
        // 비어 있을 때만 지움. 남은 항목이 있으면 원본을 그대로 둠
        DWORD a = GetFileAttributesW(LongPath(dir).c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_READONLY))
            SetFileAttributesW(LongPath(dir).c_str(), a & ~FILE_ATTRIBUTE_READONLY);
        if (RemoveDirectoryW(LongPath(dir).c_str())) return true;
        DWORD err = GetLastError();
        if (err == ERROR_DIR_NOT_EMPTY) AddFailure(dir, L"옮기지 못한 항목이 남아 있어 원본 폴더를 남겨 둠");
        else res_.failures.push_back({dir, L"원본 폴더를 지우지 못했습니다 — " + util::ErrorText(err)});
        return false;
    }

    bool MoveItem(const std::wstring& src, const std::wstring& destDir, bool topLevel) {
        if (CheckStop()) return false;
        Attr sa = GetAttr(src);
        if (!sa.exists) { AddFailure(src, L"원본을 찾을 수 없습니다"); return false; }
        prog_.current = src;
        Report();

        // 같은 폴더로 이동 = 할 일 없음
        if (util::PathEquals(util::Parent(src), destDir)) {
            res_.skipped++;
            if (topLevel) res_.topLevelTargets.push_back(src);
            return false;
        }

        std::wstring target = Join(destDir, util::FileName(src));
        bool replace, merge;
        Res r = ResolveConflict(src, sa, target, replace, merge);
        if (r == Res::Abort) return false;
        if (r == Res::Skip) { res_.skipped++; if (topLevel) res_.topLevelTargets.push_back(target); return false; }
        if (topLevel) res_.topLevelTargets.push_back(target);

        bool sameVol = util::SameVolume(src, destDir);

        if (sameVol && !merge) {
            // 같은 드라이브: 이름 변경으로 한 번에(원자적) 처리
            for (;;) {
                if (CheckStop()) return false;
                DWORD flags = 0;
                ReadOnlyGuard ro;
                if (replace) { ro.Clear(target); flags |= MOVEFILE_REPLACE_EXISTING; }
                if (MoveFileExW(LongPath(src).c_str(), LongPath(target).c_str(), flags)) {
                    if (!sa.isDir()) { prog_.filesDone++; prog_.bytesDone += sa.size; }
                    else prog_.filesDone++;
                    Report();
                    if (topLevel) { res_.itemsDone++; if (!replace) res_.created.push_back({src, target}); }
                    return true;
                }
                DWORD err = GetLastError();
                ro.Restore();
                // 경로상 같은 드라이브로 보여도 정션 등으로 실제 드라이브가 다름 → 복사 후 삭제 방식으로
                if (err == ERROR_NOT_SAME_DEVICE) break;
                if (HandleError(src, err, L"옮기지 못했습니다")) continue;
                return false;
            }
        }

        if (!sa.isDir()) {
            // 다른 드라이브: 복사 → 확인 → 원본 삭제
            Attr before = GetAttr(src);
            if (!CopyFileSafe(src, target, replace)) return false;
            // 복사하는 동안 다른 프로그램이 원본을 고쳤으면 원본을 지우지 않음 (고친 내용이 사라지지 않도록)
            Attr after = GetAttr(src);
            if (after.exists && (after.size != before.size || CompareFileTime(&after.mtime, &before.mtime) != 0)) {
                AddFailure(src, L"옮기는 동안 원본이 바뀌어 원본을 지우지 않음 (대상에 복사본 있음)");
                return false;
            }
            if (!DeleteSourceFile(src)) return false;
            if (topLevel) { res_.itemsDone++; if (!replace) res_.created.push_back({src, target}); }
            return true;
        }

        if (sa.isLink()) {
            // 링크 폴더: 내용은 복사하되, 원본 쪽은 링크만 지움 (링크 안의 실제 파일은 건드리지 않음)
            if (!EnsureDir(src, target, merge)) return false;
            bool ok = CopyDirContents(src, target);
            if (!ok) return false;
            for (;;) {
                if (RemoveDirectoryW(LongPath(src).c_str())) break;
                DWORD err = GetLastError();
                if (HandleError(src, err, L"링크를 지우지 못했습니다")) continue;
                return false;
            }
            if (topLevel) { res_.itemsDone++; if (!merge) res_.created.push_back({src, target}); }
            return true;
        }

        // 일반 폴더: 하위 항목을 하나씩 옮기고, 다 옮겨졌을 때만 원본 폴더 삭제
        if (!EnsureDir(src, target, merge)) return false;
        std::vector<Child> kids;
        for (;;) {
            DWORD err = 0;
            if (ListChildren(src, kids, err)) break;
            if (HandleError(src, err, L"폴더 내용을 읽지 못했습니다")) continue;
            return false;
        }
        bool allOk = true;
        for (auto& k : kids) {
            if (CheckStop()) { allOk = false; break; }
            if (!MoveItem(Join(src, k.name), target, false)) {
                // 건너뛴 항목도 원본에 남아 있으므로 폴더는 지우지 않음
                allOk = false;
            }
        }
        CopyDirTimes(src, target);
        if (!allOk || abort_) return false;
        if (!RemoveEmptyDir(src)) return false;
        if (topLevel) { res_.itemsDone++; if (!merge) res_.created.push_back({src, target}); }
        return true;
    }

    void RunCopyMove() {
        std::wstring why = Precheck(req_);
        if (!why.empty()) { res_.fatal = why; return; }
        prog_.scanning = true;
        Report(true);
        bool sameVolAll = true;
        for (auto& s : req_.sources) if (!util::SameVolume(s, req_.destDir)) sameVolAll = false;
        if (req_.kind == Kind::Copy || !sameVolAll)
            for (auto& s : req_.sources) Scan(s, req_.kind == Kind::Copy);
        else
            prog_.filesTotal = (int)req_.sources.size();
        prog_.scanning = false;
        Report(true);
        std::wstring dest = util::Normalize(req_.destDir);
        for (auto& s : req_.sources) {
            if (abort_) break;
            if (req_.kind == Kind::Copy) CopyItem(util::Normalize(s), dest, true);
            else MoveItem(util::Normalize(s), dest, true);
        }
        prog_.current.clear();
        Report(true);
    }

    // ── 영구 삭제 (링크는 링크만) ──
    bool DeleteItem(const std::wstring& path, bool topLevel) {
        if (CheckStop()) return false;
        Attr a = GetAttr(path);
        if (!a.exists) return true;
        prog_.current = path;
        Report();
        if (a.isDir()) {
            if (!a.isLink()) {
                std::vector<Child> kids;
                for (;;) {
                    DWORD err = 0;
                    if (ListChildren(path, kids, err)) break;
                    if (HandleError(path, err, L"폴더 내용을 읽지 못했습니다")) continue;
                    return false;
                }
                bool allOk = true;
                for (auto& k : kids) if (!DeleteItem(Join(path, k.name), false)) allOk = false;
                if (!allOk || abort_) return false;
            }
            for (;;) {
                if (a.attrs & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(LongPath(path).c_str(), a.attrs & ~FILE_ATTRIBUTE_READONLY);
                if (RemoveDirectoryW(LongPath(path).c_str())) break;
                DWORD err = GetLastError();
                if (HandleError(path, err, L"폴더를 지우지 못했습니다")) continue;
                return false;
            }
            prog_.filesDone++;
        } else {
            for (;;) {
                ClearReadOnly(path);
                if (DeleteFileW(LongPath(path).c_str())) break;
                DWORD err = GetLastError();
                if (HandleError(path, err, L"파일을 지우지 못했습니다")) continue;
                return false;
            }
            prog_.filesDone++;
            prog_.bytesDone += a.size;
        }
        Report();
        if (topLevel) res_.itemsDone++;
        return true;
    }

    void RunDelete() {
        prog_.scanning = true;
        Report(true);
        for (auto& s : req_.sources) Scan(s, false);
        prog_.scanning = false;
        for (auto& s : req_.sources) {
            if (abort_) break;
            DeleteItem(util::Normalize(s), true);
        }
        Report(true);
    }

    // ── 휴지통 (윈도 셸 IFileOperation) ──
    class Sink : public IFileOperationProgressSink {
    public:
        explicit Sink(Engine* e) : e_(e) {}
        virtual ~Sink() = default;
        ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
        ULONG STDMETHODCALLTYPE Release() override { ULONG r = --ref_; if (!r) delete this; return r; }
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
            if (riid == IID_IUnknown || riid == __uuidof(IFileOperationProgressSink)) {
                *ppv = static_cast<IFileOperationProgressSink*>(this); AddRef(); return S_OK;
            }
            *ppv = nullptr; return E_NOINTERFACE;
        }
        HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
        HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD, IShellItem* item) override {
            if (e_->CheckStop()) return E_ABORT;
            e_->prog_.current = ItemPath(item);
            e_->Report();
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem* item, HRESULT hr, IShellItem*) override {
            if (FAILED(hr)) e_->res_.failures.push_back({ItemPath(item), L"휴지통으로 보내지 못했습니다 — " + util::ErrorText(HRESULT_CODE(hr))});
            // 진행 표시만 (셸이 폴더 안 항목까지 알려 줄 수 있어 처리 개수는 끝난 뒤 따로 셈)
            if (e_->prog_.filesDone < e_->prog_.filesTotal) e_->prog_.filesDone++;
            e_->Report();
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE UpdateProgress(UINT total, UINT sofar) override {
            (void)total; (void)sofar;
            return e_->CheckStop() ? E_ABORT : S_OK;
        }
        HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }
        HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
        HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }
    private:
        static std::wstring ItemPath(IShellItem* item) {
            std::wstring s;
            PWSTR p = nullptr;
            if (item && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) { s = p; CoTaskMemFree(p); }
            return s;
        }
        Engine* e_;
        std::atomic<ULONG> ref_{1};
    };

    void RunRecycle() {
        HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        {
            prog_.filesTotal = (int)req_.sources.size();
            Report(true);
            Com<IFileOperation> fo;
            HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, __uuidof(IFileOperation), fo.PutVoid());
            if (FAILED(hr)) { res_.fatal = L"휴지통 기능을 불러오지 못했습니다."; goto done; }
            fo->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOFX_RECYCLEONDELETE | FOF_WANTNUKEWARNING |
                                  FOF_NOERRORUI | FOF_SILENT);
            if (HWND owner = host_.OwnerWindow()) fo->SetOwnerWindow(owner);
            Sink* sink = new Sink(this);
            DWORD cookie = 0;
            fo->Advise(sink, &cookie);
            int added = 0;
            std::vector<std::wstring> addedPaths;
            for (auto& s : req_.sources) {
                Com<IShellItem> item;
                if (SUCCEEDED(SHCreateItemFromParsingName(util::Normalize(s).c_str(), nullptr, __uuidof(IShellItem), item.PutVoid()))) {
                    if (SUCCEEDED(fo->DeleteItem(item.Get(), nullptr))) { added++; addedPaths.push_back(s); }
                } else {
                    AddFailure(s, L"항목을 찾을 수 없습니다");
                }
            }
            if (added) {
                hr = fo->PerformOperations();
                BOOL anyAborted = FALSE;
                fo->GetAnyOperationsAborted(&anyAborted);
                if (anyAborted || hr == HRESULT_FROM_WIN32(ERROR_CANCELLED) || hr == E_ABORT) res_.aborted = true;
                // 처리 개수 = 실제로 원래 자리에서 사라진 항목 수
                res_.itemsDone = 0;
                for (auto& p : addedPaths)
                    if (GetFileAttributesW(LongPath(p).c_str()) == INVALID_FILE_ATTRIBUTES) res_.itemsDone++;
            }
            fo->Unadvise(cookie);
            sink->Release();
        }
    done:
        Report(true);
        if (SUCCEEDED(hrInit)) CoUninitialize();
    }
};

} // namespace

std::wstring Precheck(const Request& req) {
    if (req.sources.empty()) return L"선택한 항목이 없습니다.";
    // 드라이브 자체(C:\ 등)는 복사·이동·삭제 대상이 아님 (내 PC에서 끌어 놓거나 메뉴로 잘못 고른 경우)
    for (auto& s : req.sources)
        if (util::Parent(util::Normalize(s)).empty() || util::FileName(util::Normalize(s)).empty())
            return L"드라이브 전체는 복사·이동·삭제할 수 없습니다:\n" + s;
    if (req.kind == Kind::Copy || req.kind == Kind::Move) {
        DWORD da = GetFileAttributesW(LongPath(req.destDir).c_str());
        if (da == INVALID_FILE_ATTRIBUTES || !(da & FILE_ATTRIBUTE_DIRECTORY))
            return L"대상 폴더를 찾을 수 없습니다:\n" + req.destDir;
        for (auto& s : req.sources) {
            DWORD sa = GetFileAttributesW(LongPath(s).c_str());
            if (sa == INVALID_FILE_ATTRIBUTES) return L"원본을 찾을 수 없습니다:\n" + s;
            // 정션·심볼릭 링크를 거친 경우까지 실제 경로로 한 번 더 확인
            if ((sa & FILE_ATTRIBUTE_DIRECTORY) &&
                (util::IsSameOrInside(req.destDir, s) || util::IsSameOrInside(FinalPath(req.destDir), FinalPath(s))))
                return L"폴더를 자기 자신이나 그 하위 폴더 안으로 " +
                       std::wstring(req.kind == Kind::Copy ? L"복사" : L"이동") + L"할 수 없습니다:\n" + s;
        }
    }
    return L"";
}

Result Run(const Request& req, Host& host) {
    Engine e(req, host);
    return e.Execute();
}

static std::wstring VolumeGuid(const std::wstring& root) {
    wchar_t vol[MAX_PATH] = {};
    std::wstring r = root;
    if (!r.empty() && r.back() != L'\\') r += L'\\';
    if (!GetVolumeNameForVolumeMountPointW(r.c_str(), vol, MAX_PATH)) return L"";
    std::wstring v = vol; // \\?\Volume{GUID}\.
    size_t a = v.find(L'{'), b = v.find(L'}');
    if (a == std::wstring::npos || b == std::wstring::npos) return L"";
    return v.substr(a, b - a + 1);
}

std::wstring RecycleWarning(const std::vector<std::wstring>& paths) {
    std::set<std::wstring> roots;
    for (auto& p : paths) roots.insert(util::Lower(util::VolumeRoot(p)));
    for (auto& root : roots) {
        UINT t = GetDriveTypeW(root.c_str());
        if (t == DRIVE_REMOTE || (root.size() > 2 && root[0] == L'\\' && root[1] == L'\\'))
            return L"네트워크 드라이브는 휴지통이 없어 지우면 바로 영구 삭제됩니다. 복원할 수 없습니다.";
        if (t == DRIVE_REMOVABLE)
            return L"이동식 드라이브(USB 메모리 등)는 휴지통이 없어 지우면 바로 영구 삭제됩니다. 복원할 수 없습니다.";
        if (t == DRIVE_CDROM) return L"이 드라이브의 파일은 휴지통으로 보낼 수 없습니다.";
        // 휴지통 사용 안 함 설정 확인
        std::wstring guid = VolumeGuid(root);
        if (!guid.empty()) {
            std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\BitBucket\\Volume\\" + guid;
            DWORD nuke = 0, cb = sizeof(nuke);
            if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), L"NukeOnDelete", RRF_RT_REG_DWORD, nullptr, &nuke, &cb) == ERROR_SUCCESS && nuke)
                return L"이 드라이브는 '휴지통 사용 안 함'으로 설정되어 있어 지우면 바로 영구 삭제됩니다.";
        }
    }
    return L"";
}

bool IsTempPartName(const std::wstring& name) {
    if (name.size() != 18) return false;
    if (name.compare(0, 3, L"~fx") != 0) return false;
    if (name.compare(11, 7, L".fxpart") != 0) return false;
    for (int i = 3; i < 11; ++i) if (!iswxdigit(name[i])) return false;
    return true;
}

// ── 휴지통 되살리기 ──
// 휴지통 구조: <드라이브>\$Recycle.Bin\<사용자 SID>\ 아래 $Ixxxxxx(정보)와 $Rxxxxxx(내용)가 짝을 이룸
//  $I 파일: 판(8바이트, 1 또는 2) · 크기(8) · 지운 시각 FILETIME(8) · [판 2: 경로 글자 수(4)] · 원래 경로(UTF-16)
namespace {

std::wstring CurrentUserSid() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return L"";
    DWORD n = 0;
    GetTokenInformation(tok, TokenUser, nullptr, 0, &n);
    std::wstring out;
    if (n) {
        std::vector<BYTE> buf(n);
        if (GetTokenInformation(tok, TokenUser, buf.data(), n, &n)) {
            LPWSTR str = nullptr;
            if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &str)) { out = str; LocalFree(str); }
        }
    }
    CloseHandle(tok);
    return out;
}

struct BinEntry {
    std::wstring info, data, original;
    uint64_t when = 0;
    bool used = false;
};

bool ReadBinInfo(const std::wstring& path, std::wstring& original, uint64_t& when) {
    HANDLE h = CreateFileW(LongPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::vector<BYTE> buf(28 + 2 * 32768);
    DWORD got = 0;
    BOOL ok = ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr);
    CloseHandle(h);
    if (!ok || got < 26) return false;
    int64_t ver = 0;
    memcpy(&ver, buf.data(), 8);
    memcpy(&when, buf.data() + 16, 8);
    size_t off = 0, maxChars = 0;
    if (ver == 1) { off = 24; maxChars = (got - 24) / 2; }
    else if (ver == 2) {
        if (got < 30) return false;
        uint32_t len = 0;
        memcpy(&len, buf.data() + 24, 4);
        off = 28;
        maxChars = std::min<size_t>(len, (got - 28) / 2);
    } else return false;
    original.clear();
    for (size_t i = 0; i < maxChars; ++i) {
        wchar_t ch;
        memcpy(&ch, buf.data() + off + i * 2, 2);
        if (!ch) break;
        original.push_back(ch);
    }
    return !original.empty();
}

std::wstring VolumeRootOf(const std::wstring& path) {
    wchar_t buf[MAX_PATH] = {};
    // 지워져 없는 경로여도 문자열로 드라이브(또는 연결 폴더) 뿌리를 찾아 줌
    if (GetVolumePathNameW(path.c_str(), buf, MAX_PATH) && buf[0]) {
        std::wstring r = buf;
        if (r.back() != L'\\') r += L'\\';
        return r;
    }
    if (path.size() >= 3 && path[1] == L':') return path.substr(0, 2) + L"\\";
    return L"";
}

// 짧은 이름(RUNNER~1 등)이 섞인 경로를 긴 이름으로 — 휴지통에는 긴 이름으로 기록되므로 맞춰 봄
std::wstring LongForm(const std::wstring& p) {
    std::wstring par = util::Parent(p);
    if (par.empty()) return p;
    std::wstring lp = LongPath(par);
    DWORD n = GetLongPathNameW(lp.c_str(), nullptr, 0);
    if (!n) return p;
    std::wstring buf(n, L'\0');
    DWORD m = GetLongPathNameW(lp.c_str(), buf.data(), n);
    if (!m || m >= n) return p;
    buf.resize(m);
    return Join(util::Normalize(buf), util::FileName(p));
}

} // namespace

RestoreResult RestoreRecycled(const std::vector<std::wstring>& originals, const FILETIME& sinceFt) {
    RestoreResult rr;
    std::wstring sid = CurrentUserSid();
    uint64_t since = util::ToU64(sinceFt.dwHighDateTime, sinceFt.dwLowDateTime);
    const uint64_t slack = 3ull * 10000000ull;  // 시계 오차 3초
    since = since > slack ? since - slack : 0;
    std::map<std::wstring, std::vector<BinEntry>> bins;   // 드라이브별 휴지통 내용 (한 번만 읽음)
    std::vector<std::wstring> touched;
    for (auto& o : originals) {
        std::wstring orig = util::Normalize(o);
        std::wstring origLong = LongForm(orig);
        std::wstring root = VolumeRootOf(orig);
        if (sid.empty() || root.empty()) { rr.failures.push_back({orig, L"휴지통 위치를 찾지 못함"}); continue; }
        std::wstring key = util::Lower(root);
        auto it = bins.find(key);
        if (it == bins.end()) {
            std::vector<BinEntry> list;
            std::wstring dir = root + L"$Recycle.Bin\\" + sid;
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileExW(LongPath(Join(dir, L"$I*")).c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    // 이번 작업 전에 지운 것은 열어 보지 않음 (휴지통이 커도 빠르게)
                    uint64_t wt = util::ToU64(fd.ftLastWriteTime.dwHighDateTime, fd.ftLastWriteTime.dwLowDateTime);
                    if (wt + slack < since) continue;
                    std::wstring name = fd.cFileName;
                    if (name.size() < 3) continue;
                    BinEntry e;
                    e.info = Join(dir, name);
                    e.data = Join(dir, L"$R" + name.substr(2));
                    if (!ReadBinInfo(e.info, e.original, e.when) || e.when < since) continue;
                    list.push_back(std::move(e));
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            it = bins.emplace(key, std::move(list)).first;
            touched.push_back(dir);
        }
        BinEntry* best = nullptr;
        for (auto& e : it->second) {
            if (e.used) continue;
            if (CompareStringOrdinal(e.original.c_str(), -1, orig.c_str(), -1, TRUE) != CSTR_EQUAL &&
                CompareStringOrdinal(e.original.c_str(), -1, origLong.c_str(), -1, TRUE) != CSTR_EQUAL)
                continue;
            if (GetFileAttributesW(LongPath(e.data).c_str()) == INVALID_FILE_ATTRIBUTES) continue;
            if (!best || e.when > best->when) best = &e;
        }
        if (!best) { rr.failures.push_back({orig, L"휴지통에서 찾지 못함 (휴지통을 비웠거나 이미 되살렸을 수 있음)"}); continue; }
        if (GetFileAttributesW(LongPath(orig).c_str()) != INVALID_FILE_ATTRIBUTES) {
            rr.failures.push_back({orig, L"원래 자리에 같은 이름이 있어 되살리지 않음 (휴지통에 그대로 있음)"});
            continue;
        }
        std::wstring parent = util::Parent(orig);
        if (!parent.empty() && GetFileAttributesW(LongPath(parent).c_str()) == INVALID_FILE_ATTRIBUTES)
            SHCreateDirectoryExW(nullptr, parent.c_str(), nullptr);
        bool isDir = (GetFileAttributesW(LongPath(best->data).c_str()) & FILE_ATTRIBUTE_DIRECTORY) != 0;
        // 같은 드라이브 안에서 이름만 바꾸므로 한 번에 끝남 (복사·삭제 없음)
        if (!MoveFileExW(LongPath(best->data).c_str(), LongPath(orig).c_str(), 0)) {
            rr.failures.push_back({orig, L"되살리지 못함 — " + util::ErrorText(GetLastError())});
            continue;
        }
        best->used = true;
        DeleteFileW(LongPath(best->info).c_str());
        SHChangeNotify(isDir ? SHCNE_MKDIR : SHCNE_CREATE, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, orig.c_str(), nullptr);
        rr.restored++;
        rr.restoredPaths.push_back(orig);
    }
    for (auto& d : touched) SHChangeNotify(SHCNE_UPDATEDIR, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, d.c_str(), nullptr);
    if (rr.restored) {
        // 바탕 화면 휴지통 아이콘(빈 통/찬 통)도 맞춰 줌
        using UpdateFn = void(WINAPI*)();
        if (HMODULE sh = GetModuleHandleW(L"shell32.dll"))
            if (auto fn = reinterpret_cast<UpdateFn>(reinterpret_cast<void*>(GetProcAddress(sh, "SHUpdateRecycleBinIcon")))) fn();
    }
    return rr;
}

} // namespace ops
