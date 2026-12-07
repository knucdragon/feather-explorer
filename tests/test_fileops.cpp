// 파일 작업 엔진 자동 시험 — 빌드마다 실행 (대원칙: 파일 손실 금지)
#include "../src/fileops.h"
#include "../src/util.h"
#include "../src/previewdata.h"
#include "../src/quickmenu.h"
#include <cstdio>
#include <fstream>
#include <io.h>
#include <fcntl.h>
#include <tuple>

static int g_fail = 0, g_pass = 0;
#define CHECK(cond) do { if (cond) { ++g_pass; } else { ++g_fail; wprintf(L"  실패: %hs (%d행)\n", #cond, __LINE__); } } while (0)

using util::Join;
using util::LongPath;

struct AutoHost : ops::Host {
    ops::ConflictAction conflict = ops::ConflictAction::Skip;
    bool applyAll = false;
    ops::ErrorAction onError = ops::ErrorAction::Skip;
    int conflicts = 0, errors = 0, progressCalls = 0;
    int cancelAfterProgress = -1;
    int cancelAfterChecks = -1;   // 엔진이 취소 여부를 이 횟수만큼 물으면 취소 (복사 도중 확실히 끊기)
    int checks = 0;
    ops::ConflictAnswer OnConflict(const ops::ConflictInfo&) override { ++conflicts; return {conflict, applyAll}; }
    ops::ErrorAction OnError(const std::wstring&, DWORD, const std::wstring&) override { ++errors; return onError; }
    void OnProgress(const ops::Progress&) override { ++progressCalls; }
    bool Cancelled() override {
        ++checks;
        if (cancelAfterChecks >= 0 && checks >= cancelAfterChecks) return true;
        return cancelAfterProgress >= 0 && progressCalls >= cancelAfterProgress;
    }
};

static std::wstring g_root;

static void WriteFile(const std::wstring& path, const std::string& data) {
    HANDLE h = CreateFileW(LongPath(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD w = 0;
    if (h != INVALID_HANDLE_VALUE) { WriteFile(h, data.data(), (DWORD)data.size(), &w, nullptr); CloseHandle(h); }
}
static std::string ReadAll(const std::wstring& path) {
    HANDLE h = CreateFileW(LongPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "<없음>";
    std::string s; char buf[65536]; DWORD r = 0;
    while (ReadFile(h, buf, sizeof(buf), &r, nullptr) && r) s.append(buf, r);
    CloseHandle(h);
    return s;
}
static bool Exists(const std::wstring& p) { return GetFileAttributesW(LongPath(p).c_str()) != INVALID_FILE_ATTRIBUTES; }
static void MkDir(const std::wstring& p) { CreateDirectoryW(LongPath(p).c_str(), nullptr); }
static void RmTree(const std::wstring& p) {
    DWORD a = GetFileAttributesW(LongPath(p).c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return;
    if ((a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT)) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(LongPath(Join(p, L"*")).c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do { if (wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L"..")) RmTree(Join(p, fd.cFileName)); } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    SetFileAttributesW(LongPath(p).c_str(), FILE_ATTRIBUTE_NORMAL);
    if (a & FILE_ATTRIBUTE_DIRECTORY) RemoveDirectoryW(LongPath(p).c_str()); else DeleteFileW(LongPath(p).c_str());
}
static int CountTempParts(const std::wstring& dir) {
    int n = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(LongPath(Join(dir, L"*")).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (ops::IsTempPartName(fd.cFileName)) ++n;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            n += CountTempParts(Join(dir, fd.cFileName));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}
static FILETIME MTime(const std::wstring& p) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    GetFileAttributesExW(LongPath(p).c_str(), GetFileExInfoStandard, &d);
    return d.ftLastWriteTime;
}
static void SetMTime(const std::wstring& p, int64_t daysAgo) {
    HANDLE h = CreateFileW(LongPath(p).c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    FILETIME now; GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER u; u.LowPart = now.dwLowDateTime; u.HighPart = now.dwHighDateTime;
    u.QuadPart -= (ULONGLONG)daysAgo * 24ull * 3600ull * 10000000ull;
    FILETIME ft; ft.dwLowDateTime = u.LowPart; ft.dwHighDateTime = u.HighPart;
    SetFileTime(h, nullptr, nullptr, &ft);
    CloseHandle(h);
}
static std::wstring Fresh(const wchar_t* name) {
    std::wstring d = Join(g_root, name);
    RmTree(d);
    MkDir(d);
    return d;
}
static ops::Result RunOp(ops::Kind k, std::vector<std::wstring> src, std::wstring dest, AutoHost& h) {
    ops::Request r; r.kind = k; r.sources = std::move(src); r.destDir = std::move(dest);
    return ops::Run(r, h);
}

static void TestNames() {
    wprintf(L"[이름 검사]\n");
    CHECK(util::ValidateName(L"보고서.hwpx").empty());
    CHECK(!util::ValidateName(L"a:b").empty());
    CHECK(!util::ValidateName(L"con.txt").empty());
    CHECK(!util::ValidateName(L"NUL").empty());
    CHECK(!util::ValidateName(L"끝에 공백 ").empty());
    CHECK(!util::ValidateName(L"끝에마침표.").empty());
    CHECK(!util::ValidateName(L"   ").empty());
    CHECK(util::ValidateName(L"console.txt").empty());
    CHECK(ops::IsTempPartName(L"~fx0a1b2c3d.fxpart"));
    CHECK(!ops::IsTempPartName(L"보고서.fxpart"));
    CHECK(util::IsSameOrInside(L"C:\\a\\b", L"C:\\a"));
    CHECK(!util::IsSameOrInside(L"C:\\ab", L"C:\\a"));
    CHECK(util::Parent(L"C:\\a") == L"C:\\");
    CHECK(util::Parent(L"C:\\") == L"");
    // 빠른 거르기
    CHECK(util::MatchFilter(L"사업계획서_최종.hwpx", L"계획"));
    CHECK(util::MatchFilter(L"사업계획서_최종.hwpx", L"ㅅㅇ"));
    CHECK(util::MatchFilter(L"사업계획서_최종.hwpx", L"ㅅㅇ 최종"));
    CHECK(!util::MatchFilter(L"사업계획서_최종.hwpx", L"ㅅㅇ 초안"));
    CHECK(util::MatchFilter(L"Report 2026.PDF", L"report pdf"));
    CHECK(util::MatchFilter(L"IMG_0012.jpg", L"*.jpg"));
    CHECK(!util::MatchFilter(L"IMG_0012.jpeg", L"*.jpg"));
    CHECK(util::MatchFilter(L"IMG_0012.jpg", L"img_00??.*"));
}

static void TestCopyFile() {
    wprintf(L"[파일 복사: 내용·날짜 보존, 임시 파일 없음]\n");
    auto s = Fresh(L"cf_src"), d = Fresh(L"cf_dst");
    WriteFile(Join(s, L"한글 파일.txt"), "hello 깃털");
    SetMTime(Join(s, L"한글 파일.txt"), 30);
    AutoHost h;
    auto r = RunOp(ops::Kind::Copy, {Join(s, L"한글 파일.txt")}, d, h);
    CHECK(r.failures.empty());
    CHECK(r.itemsDone == 1);
    CHECK(ReadAll(Join(d, L"한글 파일.txt")) == "hello 깃털");
    FILETIME a = MTime(Join(s, L"한글 파일.txt")), b = MTime(Join(d, L"한글 파일.txt"));
    CHECK(CompareFileTime(&a, &b) == 0);
    CHECK(Exists(Join(s, L"한글 파일.txt")));
    CHECK(CountTempParts(d) == 0);
}

static void TestCopyTree() {
    wprintf(L"[폴더 통째 복사]\n");
    auto s = Fresh(L"ct_src"), d = Fresh(L"ct_dst");
    MkDir(Join(s, L"A")); MkDir(Join(s, L"A\\B")); MkDir(Join(s, L"A\\빈 폴더"));
    WriteFile(Join(s, L"A\\1.txt"), "1");
    WriteFile(Join(s, L"A\\B\\2.txt"), std::string(300000, 'x'));
    AutoHost h;
    auto r = RunOp(ops::Kind::Copy, {Join(s, L"A")}, d, h);
    CHECK(r.failures.empty());
    CHECK(ReadAll(Join(d, L"A\\1.txt")) == "1");
    CHECK(ReadAll(Join(d, L"A\\B\\2.txt")).size() == 300000);
    CHECK(Exists(Join(d, L"A\\빈 폴더")));
    CHECK(CountTempParts(d) == 0);
}

static void TestCopySameFolder() {
    wprintf(L"[같은 폴더에 복사 → 사본]\n");
    auto s = Fresh(L"cs");
    WriteFile(Join(s, L"a.txt"), "a");
    AutoHost h;
    auto r = RunOp(ops::Kind::Copy, {Join(s, L"a.txt")}, s, h);
    CHECK(r.failures.empty());
    CHECK(ReadAll(Join(s, L"a (2).txt")) == "a");
    CHECK(ReadAll(Join(s, L"a.txt")) == "a");
}

static void TestIntoSelf() {
    wprintf(L"[자기 하위 폴더로 복사·이동 차단]\n");
    auto s = Fresh(L"self");
    MkDir(Join(s, L"P")); MkDir(Join(s, L"P\\C"));
    WriteFile(Join(s, L"P\\f.txt"), "f");
    AutoHost h;
    auto r1 = RunOp(ops::Kind::Copy, {Join(s, L"P")}, Join(s, L"P\\C"), h);
    CHECK(!r1.fatal.empty());
    auto r2 = RunOp(ops::Kind::Move, {Join(s, L"P")}, Join(s, L"P\\C"), h);
    CHECK(!r2.fatal.empty());
    CHECK(ReadAll(Join(s, L"P\\f.txt")) == "f");
}

static void TestConflicts() {
    wprintf(L"[같은 이름 처리: 건너뛰기·덮어쓰기·이름 바꾸기·새 파일만]\n");
    auto s = Fresh(L"cc_src"), d = Fresh(L"cc_dst");
    WriteFile(Join(s, L"x.txt"), "new");
    WriteFile(Join(d, L"x.txt"), "old");
    {
        AutoHost h; h.conflict = ops::ConflictAction::Skip;
        auto r = RunOp(ops::Kind::Copy, {Join(s, L"x.txt")}, d, h);
        CHECK(h.conflicts == 1);
        CHECK(r.skipped == 1);
        CHECK(ReadAll(Join(d, L"x.txt")) == "old");
    }
    {
        AutoHost h; h.conflict = ops::ConflictAction::Rename;
        RunOp(ops::Kind::Copy, {Join(s, L"x.txt")}, d, h);
        CHECK(ReadAll(Join(d, L"x.txt")) == "old");
        CHECK(ReadAll(Join(d, L"x (2).txt")) == "new");
    }
    {
        SetMTime(Join(s, L"x.txt"), 10); // 원본이 더 오래됨
        AutoHost h; h.conflict = ops::ConflictAction::OverwriteIfNewer;
        auto r = RunOp(ops::Kind::Copy, {Join(s, L"x.txt")}, d, h);
        CHECK(r.skipped == 1);
        CHECK(ReadAll(Join(d, L"x.txt")) == "old");
    }
    {
        // 읽기 전용 대상 덮어쓰기
        SetFileAttributesW(LongPath(Join(d, L"x.txt")).c_str(), FILE_ATTRIBUTE_READONLY);
        AutoHost h; h.conflict = ops::ConflictAction::Overwrite;
        auto r = RunOp(ops::Kind::Copy, {Join(s, L"x.txt")}, d, h);
        CHECK(r.failures.empty());
        CHECK(ReadAll(Join(d, L"x.txt")) == "new");
    }
    CHECK(CountTempParts(d) == 0);
}

static void TestMoveSameVolume() {
    wprintf(L"[같은 드라이브 이동]\n");
    auto s = Fresh(L"mv_src"), d = Fresh(L"mv_dst");
    MkDir(Join(s, L"F"));
    WriteFile(Join(s, L"F\\a.txt"), "a");
    WriteFile(Join(s, L"b.txt"), "b");
    SetFileAttributesW(LongPath(Join(s, L"b.txt")).c_str(), FILE_ATTRIBUTE_READONLY);
    AutoHost h;
    auto r = RunOp(ops::Kind::Move, {Join(s, L"F"), Join(s, L"b.txt")}, d, h);
    CHECK(r.failures.empty());
    CHECK(!Exists(Join(s, L"F")));
    CHECK(!Exists(Join(s, L"b.txt")));
    CHECK(ReadAll(Join(d, L"F\\a.txt")) == "a");
    CHECK(ReadAll(Join(d, L"b.txt")) == "b");
}

static void TestMoveMergeKeepsSkipped() {
    wprintf(L"[이동 중 건너뛴 파일은 원본에 남음]\n");
    auto s = Fresh(L"mm_src"), d = Fresh(L"mm_dst");
    MkDir(Join(s, L"F")); MkDir(Join(d, L"F"));
    WriteFile(Join(s, L"F\\keep.txt"), "src");
    WriteFile(Join(s, L"F\\go.txt"), "go");
    WriteFile(Join(d, L"F\\keep.txt"), "dst");
    AutoHost h;
    // 폴더는 합치고, 파일 충돌은 건너뛰기
    struct H2 : AutoHost {
        ops::ConflictAnswer OnConflict(const ops::ConflictInfo& c) override {
            ++conflicts;
            return {c.srcIsDir ? ops::ConflictAction::Merge : ops::ConflictAction::Skip, false};
        }
    } h2;
    auto r = RunOp(ops::Kind::Move, {Join(s, L"F")}, d, h2);
    CHECK(ReadAll(Join(d, L"F\\go.txt")) == "go");
    CHECK(!Exists(Join(s, L"F\\go.txt")));
    CHECK(ReadAll(Join(s, L"F\\keep.txt")) == "src");   // 원본 보존
    CHECK(ReadAll(Join(d, L"F\\keep.txt")) == "dst");   // 대상 보존
    CHECK(Exists(Join(s, L"F")));                        // 원본 폴더 남음
    (void)r; (void)h;
}

static bool MakeJunction(const std::wstring& link, const std::wstring& target) {
    std::wstring cmd = L"cmd.exe /c mklink /J \"" + link + L"\" \"" + target + L"\" >nul 2>nul";
    STARTUPINFOW si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, 10000);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    DWORD a = GetFileAttributesW(link.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT);
}

static void TestDeleteJunctionSafe() {
    wprintf(L"[링크 폴더 삭제 시 원본 내용 보호]\n");
    auto s = Fresh(L"jn");
    MkDir(Join(s, L"real"));
    WriteFile(Join(s, L"real\\중요.txt"), "important");
    MkDir(Join(s, L"del"));
    if (!MakeJunction(Join(s, L"del\\link"), Join(s, L"real"))) {
        wprintf(L"  (정션을 만들 수 없는 환경이라 건너뜀)\n");
        return;
    }
    AutoHost h;
    auto r = RunOp(ops::Kind::Delete, {Join(s, L"del")}, L"", h);
    CHECK(r.failures.empty());
    CHECK(!Exists(Join(s, L"del")));
    CHECK(ReadAll(Join(s, L"real\\중요.txt")) == "important");
}

static void TestCopyJunctionMakesRealFolder() {
    wprintf(L"[링크 폴더 복사: 실제 폴더로 복사, 원본 폴더에 사본 안 생김]\n");
    auto s = Fresh(L"jc"), d = Fresh(L"jc_dst");
    MkDir(Join(s, L"real"));
    WriteFile(Join(s, L"real\\a.txt"), "a");
    if (!MakeJunction(Join(s, L"link"), Join(s, L"real"))) { wprintf(L"  (정션 불가 환경이라 건너뜀)\n"); return; }
    AutoHost h; h.conflict = ops::ConflictAction::Rename;
    auto r = RunOp(ops::Kind::Copy, {Join(s, L"link")}, d, h);
    CHECK(r.failures.empty());
    DWORD a = GetFileAttributesW(LongPath(Join(d, L"link")).c_str());
    CHECK(a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT));
    CHECK(ReadAll(Join(d, L"link\\a.txt")) == "a");
    CHECK(h.conflicts == 0);
    CHECK(!Exists(Join(s, L"real\\a (2).txt")));
}

static void TestSameFileThroughLink() {
    wprintf(L"[링크로 본 같은 파일에 덮어쓰기·이동: 원본 보존]\n");
    auto s = Fresh(L"sf");
    MkDir(Join(s, L"dir"));
    WriteFile(Join(s, L"dir\\f.txt"), "only copy");
    if (!MakeJunction(Join(s, L"j"), Join(s, L"dir"))) { wprintf(L"  (정션 불가 환경이라 건너뜀)\n"); return; }
    {
        AutoHost h; h.conflict = ops::ConflictAction::Overwrite;
        auto r = RunOp(ops::Kind::Move, {Join(s, L"dir\\f.txt")}, Join(s, L"j"), h);
        CHECK(ReadAll(Join(s, L"dir\\f.txt")) == "only copy");
        (void)r;
    }
    {
        AutoHost h; h.conflict = ops::ConflictAction::Overwrite;
        auto r = RunOp(ops::Kind::Copy, {Join(s, L"dir\\f.txt")}, Join(s, L"j"), h);
        CHECK(r.failures.empty());
        CHECK(ReadAll(Join(s, L"dir\\f.txt")) == "only copy");
        CHECK(ReadAll(Join(s, L"dir\\f (2).txt")) == "only copy");
    }
    {
        // 링크를 거쳐 자기 하위 폴더로 복사하는 것도 차단
        MkDir(Join(s, L"P")); MkDir(Join(s, L"P\\C"));
        if (MakeJunction(Join(s, L"toC"), Join(s, L"P\\C"))) {
            AutoHost h;
            auto r = RunOp(ops::Kind::Copy, {Join(s, L"P")}, Join(s, L"toC"), h);
            CHECK(!r.fatal.empty());
        }
    }
}

static void TestLockedFile() {
    wprintf(L"[사용 중 파일: 실패 보고, 임시 파일 없음]\n");
    auto s = Fresh(L"lk_src"), d = Fresh(L"lk_dst");
    WriteFile(Join(s, L"locked.txt"), "x");
    WriteFile(Join(s, L"ok.txt"), "y");
    HANDLE h0 = CreateFileW(LongPath(Join(s, L"locked.txt")).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    AutoHost h; h.onError = ops::ErrorAction::Skip;
    auto r = RunOp(ops::Kind::Move, {Join(s, L"locked.txt"), Join(s, L"ok.txt")}, d, h);
    // 같은 드라이브 이동은 잠긴 파일이라도 이름 변경이 될 수 있어 복사로 확인
    auto r2 = RunOp(ops::Kind::Copy, {Join(s, L"locked.txt")}, Fresh(L"lk_dst2"), h);
    CloseHandle(h0);
    CHECK(r2.failures.size() == 1);
    CHECK(h.errors >= 1);
    CHECK(CountTempParts(Join(g_root, L"lk_dst2")) == 0);
    CHECK(ReadAll(Join(d, L"ok.txt")) == "y");
    (void)r;
}

static void TestCancel() {
    wprintf(L"[중간 취소: 반쪽 파일이 남지 않음]\n");
    auto s = Fresh(L"cn_src"), d = Fresh(L"cn_dst");
    WriteFile(Join(s, L"big.bin"), std::string(128 * 1024 * 1024, 'z'));
    AutoHost h; h.cancelAfterChecks = 12; // 파일 복사 시작 뒤 몇 조각 지나서 취소
    auto r = RunOp(ops::Kind::Copy, {Join(s, L"big.bin")}, d, h);
    CHECK(r.aborted);
    CHECK(!Exists(Join(d, L"big.bin")));    // 중간에 끊긴 파일은 정식 이름으로 남지 않음
    CHECK(CountTempParts(d) == 0);
    CHECK(Exists(Join(s, L"big.bin")));
}

static void TestLongPath() {
    wprintf(L"[260자 넘는 경로]\n");
    auto s = Fresh(L"lp_src"), d = Fresh(L"lp_dst");
    std::wstring deep = s;
    for (int i = 0; i < 12; ++i) { deep = Join(deep, L"아주긴폴더이름_" + std::wstring(20, L'가' + i)); MkDir(deep); }
    WriteFile(Join(deep, L"끝.txt"), "deep");
    CHECK(deep.size() > 260);
    AutoHost h;
    std::wstring top = Join(s, L"아주긴폴더이름_" + std::wstring(20, L'가'));
    auto r = RunOp(ops::Kind::Copy, {top}, d, h);
    CHECK(r.failures.empty());
    std::wstring rel = deep.substr(s.size());
    CHECK(ReadAll(d + rel + L"\\끝.txt") == "deep");
}

static void TestCrossVolumeMove() {
    wprintf(L"[다른 드라이브 이동: 복사 → 확인 → 원본 삭제]\n");
    wchar_t other[] = L"D:\\";
    if (util::SameVolume(g_root, other) || GetDriveTypeW(other) != DRIVE_FIXED) {
        wprintf(L"  (다른 고정 드라이브가 없어 건너뜀)\n");
        return;
    }
    std::wstring d = L"D:\\fe_test_xvol";
    RmTree(d); MkDir(d);
    auto s = Fresh(L"xv_src");
    MkDir(Join(s, L"F"));
    WriteFile(Join(s, L"F\\a.txt"), "a");
    WriteFile(Join(s, L"F\\b.txt"), "b");
    AutoHost h;
    auto r = RunOp(ops::Kind::Move, {Join(s, L"F")}, d, h);
    CHECK(r.failures.empty());
    CHECK(ReadAll(Join(d, L"F\\a.txt")) == "a");
    CHECK(!Exists(Join(s, L"F")));
    CHECK(CountTempParts(d) == 0);
    // 같은 드라이브처럼 보이지만 정션으로 다른 드라이브를 가리키는 폴더로 이동
    MkDir(Join(d, L"via"));
    WriteFile(Join(s, L"x.txt"), "x");
    if (MakeJunction(Join(s, L"toD"), Join(d, L"via"))) {
        AutoHost h2;
        auto r2 = RunOp(ops::Kind::Move, {Join(s, L"x.txt")}, Join(s, L"toD"), h2);
        CHECK(r2.failures.empty());
        CHECK(ReadAll(Join(d, L"via\\x.txt")) == "x");
        CHECK(!Exists(Join(s, L"x.txt")));
        RmTree(Join(s, L"toD"));
    }
    RmTree(d);
}

// 되돌리기 기록: 새로 생긴 대상만 (덮어쓴 대상은 되돌리면 원래 것이 사라지므로 제외)
static void TestCreatedForUndo() {
    std::wstring s = Fresh(L"undo_src"), d = Fresh(L"undo_dst");
    WriteFile(Join(s, L"a.txt"), "a");
    WriteFile(Join(s, L"b.txt"), "b");
    MkDir(Join(s, L"폴더"));
    WriteFile(Join(s, L"폴더\\c.txt"), "c");
    WriteFile(Join(d, L"b.txt"), "old b");
    AutoHost h;
    h.conflict = ops::ConflictAction::Overwrite;
    h.applyAll = true;
    ops::Result r = RunOp(ops::Kind::Copy, {Join(s, L"a.txt"), Join(s, L"b.txt"), Join(s, L"폴더")}, d, h);
    CHECK(r.failures.empty());
    CHECK(r.itemsDone == 3);
    CHECK(r.created.size() == 2);   // a.txt, 폴더 (b.txt는 덮어씀)
    bool hasB = false;
    for (auto& c : r.created) if (util::FileName(c.second) == L"b.txt") hasB = true;
    CHECK(!hasB);
    std::wstring m = Fresh(L"undo_mv");
    AutoHost h2;
    ops::Result r2 = RunOp(ops::Kind::Move, {Join(s, L"a.txt")}, m, h2);
    CHECK(r2.created.size() == 1);
    CHECK(r2.created.size() == 1 && util::PathEquals(r2.created[0].first, Join(s, L"a.txt")) &&
          util::PathEquals(r2.created[0].second, Join(m, L"a.txt")));
    RmTree(s); RmTree(d); RmTree(m);
}

// 휴지통으로 보낸 뒤 되살리기 (내용·위치 그대로, 원래 자리에 같은 이름이 있으면 덮어쓰지 않음)
static void TestRecycleRestore() {
    std::wstring d = Fresh(L"recycle");
    WriteFile(Join(d, L"되살릴 파일.txt"), "restore me");
    MkDir(Join(d, L"되살릴 폴더"));
    WriteFile(Join(d, L"되살릴 폴더\\안.txt"), "inside");
    AutoHost h;
    ops::Result r = RunOp(ops::Kind::Recycle, {Join(d, L"되살릴 파일.txt"), Join(d, L"되살릴 폴더")}, L"", h);
    CHECK(r.fatal.empty());
    CHECK(r.itemsDone == 2);
    CHECK(!Exists(Join(d, L"되살릴 파일.txt")));
    ops::RestoreResult rr = ops::RestoreRecycled({Join(d, L"되살릴 파일.txt"), Join(d, L"되살릴 폴더")}, r.started);
    for (auto& f : rr.failures) wprintf(L"  되살리기 실패: %ls — %ls\n", f.path.c_str(), f.reason.c_str());
    CHECK(rr.restored == 2);
    CHECK(ReadAll(Join(d, L"되살릴 파일.txt")) == "restore me");
    CHECK(ReadAll(Join(d, L"되살릴 폴더\\안.txt")) == "inside");
    // 원래 자리에 같은 이름이 생겼으면 되살리지 않음
    ops::Result r2 = RunOp(ops::Kind::Recycle, {Join(d, L"되살릴 파일.txt")}, L"", h);
    CHECK(r2.itemsDone == 1);
    WriteFile(Join(d, L"되살릴 파일.txt"), "new one");
    ops::RestoreResult rr2 = ops::RestoreRecycled({Join(d, L"되살릴 파일.txt")}, r2.started);
    CHECK(rr2.restored == 0);
    CHECK(ReadAll(Join(d, L"되살릴 파일.txt")) == "new one");
    RmTree(d);
}

// ── 미리보기: 글 인코딩 판별 ──
static void TestTextDecode() {
    std::wstring enc;
    CHECK(qv::DecodeText("\xEA\xB9\x83\xED\x84\xB8", false, enc) == L"깃털");
    CHECK(enc == L"UTF-8");
    CHECK(qv::DecodeText("\xC7\xD1\xB1\xDB", false, enc) == L"한글");   // 한글 윈도(CP949)
    CHECK(enc.find(L"CP949") != std::wstring::npos);
    CHECK(qv::DecodeText(std::string("\xFF\xFE" "A\0B\0", 6), false, enc) == L"AB");
    CHECK(enc == L"UTF-16");
    // 앞부분만 읽어 마지막 글자가 잘린 UTF-8 → 잘린 글자만 빼고 UTF-8로
    CHECK(qv::DecodeText("\xEA\xB0\x80\xEB", true, enc) == L"가");
    CHECK(enc == L"UTF-8");
    CHECK(qv::LooksBinary(std::string("ab\0cd", 5)));
    CHECK(!qv::LooksBinary("hello"));
}

// ── 미리보기: ZIP 안 목록 (압축하지 않은 ZIP을 직접 만들어 읽어 봄) ──
static void Put16(std::string& b, uint16_t v) { b.push_back((char)(v & 0xFF)); b.push_back((char)(v >> 8)); }
static void Put32(std::string& b, uint32_t v) { Put16(b, (uint16_t)(v & 0xFFFF)); Put16(b, (uint16_t)(v >> 16)); }
static void WriteStoredZip(const std::wstring& path, const std::vector<std::tuple<std::string, std::string, bool>>& entries) {
    std::string out, cd;
    for (auto& [name, data, utf8] : entries) {
        uint32_t off = (uint32_t)out.size();
        uint16_t flags = utf8 ? 0x800 : 0;
        Put32(out, 0x04034b50); Put16(out, 20); Put16(out, flags); Put16(out, 0); Put16(out, 0); Put16(out, 0x5B87);
        Put32(out, 0); Put32(out, (uint32_t)data.size()); Put32(out, (uint32_t)data.size());
        Put16(out, (uint16_t)name.size()); Put16(out, 0);
        out += name; out += data;
        Put32(cd, 0x02014b50); Put16(cd, 20); Put16(cd, 20); Put16(cd, flags); Put16(cd, 0); Put16(cd, 0); Put16(cd, 0x5B87);
        Put32(cd, 0); Put32(cd, (uint32_t)data.size()); Put32(cd, (uint32_t)data.size());
        Put16(cd, (uint16_t)name.size()); Put16(cd, 0); Put16(cd, 0); Put16(cd, 0); Put16(cd, 0); Put32(cd, 0); Put32(cd, off);
        cd += name;
    }
    uint32_t cdOff = (uint32_t)out.size();
    out += cd;
    Put32(out, 0x06054b50); Put16(out, 0); Put16(out, 0); Put16(out, (uint16_t)entries.size()); Put16(out, (uint16_t)entries.size());
    Put32(out, (uint32_t)cd.size()); Put32(out, cdOff); Put16(out, 0);
    WriteFile(path, out);
}

static void TestZipList() {
    std::wstring d = Fresh(L"ziplist");
    std::wstring z = Join(d, L"묶음.zip");
    WriteStoredZip(z, {{"\xED\x8F\xB4\xEB\x8D\x94/", "", true},                           // 폴더/ (UTF-8 표시)
                       {"\xED\x8F\xB4\xEB\x8D\x94/\xEA\xB0\x80.txt", "hello", true},      // 폴더/가.txt
                       {"\xC7\xD1\xB1\xDB.txt", "abc", false}});                          // 한글.txt (한글 윈도 이름)
    qv::ZipList zl;
    CHECK(qv::ReadZip(z, zl));
    CHECK(zl.error.empty());
    CHECK(zl.entries.size() == 3);
    if (zl.entries.size() == 3) {
        CHECK(zl.entries[0].name == L"폴더\\" && zl.entries[0].dir);
        CHECK(zl.entries[1].name == L"폴더\\가.txt" && zl.entries[1].size == 5 && !zl.entries[1].dir);
        CHECK(zl.entries[2].name == L"한글.txt" && zl.entries[2].size == 3);
    }
    CHECK(zl.total == 8);
    WriteFile(Join(d, L"가짜.zip"), "not a zip file at all");
    qv::ZipList bad;
    CHECK(!qv::ReadZip(Join(d, L"가짜.zip"), bad) && !bad.error.empty());
    RmTree(d);
}

// ── 퀵메뉴: 그림 작업 (원본은 그대로, 새 파일) ──
static void WriteBmpFile(const std::wstring& path, int W, int H) {
    int stride = (W * 3 + 3) & ~3;
    std::string px((size_t)stride * H, '\0');
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) { size_t i = (size_t)y * stride + x * 3; px[i] = (char)(x & 0xFF); px[i + 1] = (char)(y & 0xFF); px[i + 2] = (char)0x80; }
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{};
    ih.biSize = sizeof(ih); ih.biWidth = W; ih.biHeight = H; ih.biPlanes = 1; ih.biBitCount = 24; ih.biSizeImage = (DWORD)px.size();
    fh.bfType = 0x4D42; fh.bfOffBits = sizeof(fh) + sizeof(ih); fh.bfSize = fh.bfOffBits + (DWORD)px.size();
    std::string all((const char*)&fh, sizeof(fh));
    all.append((const char*)&ih, sizeof(ih));
    all += px;
    WriteFile(path, all);
}
static bool ImgSize(const std::wstring& path, UINT& w, UINT& h) {
    Com<IWICImagingFactory> f = qv::NewWic();
    Com<IWICBitmapDecoder> dec;
    Com<IWICBitmapFrameDecode> fr;
    if (!f || FAILED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, dec.Put())) ||
        FAILED(dec->GetFrame(0, fr.Put())))
        return false;
    return SUCCEEDED(fr->GetSize(&w, &h));
}

static void TestImageOps() {
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::wstring d = Fresh(L"imgops");
    std::wstring big = Join(d, L"큰 사진.bmp"), smallImg = Join(d, L"작은 그림.bmp");
    WriteBmpFile(big, 2400, 1600);
    WriteBmpFile(smallImg, 300, 200);
    std::string bigBefore = ReadAll(big);
    UINT w = 0, h = 0;
    {
        std::unique_ptr<qm::OpResult> r(qm::RunImageOp(qm::ImgOp::Shrink1920, {big, smallImg}));
        for (auto& f : r->failures) wprintf(L"  그림 실패: %ls — %ls\n", f.path.c_str(), f.reason.c_str());
        CHECK(r->failures.empty());
        CHECK(r->created.size() == 1 && r->skipped == 1);   // 작은 그림은 이미 작아서 건너뜀
        CHECK(Exists(Join(d, L"큰 사진_1920px.bmp")));
        CHECK(ImgSize(Join(d, L"큰 사진_1920px.bmp"), w, h) && w == 1920 && h == 1280);
        CHECK(ReadAll(big) == bigBefore);                    // 원본 그대로
    }
    {
        std::unique_ptr<qm::OpResult> r(qm::RunImageOp(qm::ImgOp::RotateLeft, {smallImg}));
        CHECK(r->created.size() == 1);
        CHECK(ImgSize(Join(d, L"작은 그림_회전.bmp"), w, h) && w == 200 && h == 300);
    }
    {
        std::unique_ptr<qm::OpResult> r(qm::RunImageOp(qm::ImgOp::ToPng, {smallImg}));
        CHECK(r->created.size() == 1);
        CHECK(ImgSize(Join(d, L"작은 그림.png"), w, h) && w == 300 && h == 200);
        std::unique_ptr<qm::OpResult> r2(qm::RunImageOp(qm::ImgOp::ToPng, {smallImg}));   // 같은 이름이 있으면 덮어쓰지 않고 새 이름
        CHECK(r2->created.size() == 1 && !util::PathEquals(r2->created[0].second, Join(d, L"작은 그림.png")));
    }
    {
        std::unique_ptr<qm::OpResult> r(qm::RunImageOp(qm::ImgOp::ToJpg, {smallImg}));
        CHECK(r->created.size() == 1);
        CHECK(ImgSize(Join(d, L"작은 그림.jpg"), w, h) && w == 300 && h == 200);
    }
    CHECK(CountTempParts(d) == 0);
    RmTree(d);
    if (SUCCEEDED(hrCo)) CoUninitialize();
}

int wmain() {
    SetConsoleOutputCP(CP_UTF8);
#ifdef _MSC_VER
    _setmode(_fileno(stdout), _O_U8TEXT);
#endif
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    g_root = util::Normalize(Join(tmp, L"fe_tests"));
    RmTree(g_root);
    MkDir(g_root);
    wprintf(L"시험 폴더: %ls\n", g_root.c_str());

    TestNames();
    TestCopyFile();
    TestCopyTree();
    TestCopySameFolder();
    TestIntoSelf();
    TestConflicts();
    TestMoveSameVolume();
    TestMoveMergeKeepsSkipped();
    TestDeleteJunctionSafe();
    TestCopyJunctionMakesRealFolder();
    TestSameFileThroughLink();
    TestLockedFile();
    TestCancel();
    TestLongPath();
    TestCrossVolumeMove();
    TestCreatedForUndo();
    TestRecycleRestore();
    TestTextDecode();
    TestZipList();
    TestImageOps();

    RmTree(g_root);
    wprintf(L"\n결과: 통과 %d, 실패 %d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
