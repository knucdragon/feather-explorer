// 파일 작업 엔진 — UI와 분리되어 자동 시험이 가능하도록 구성
// 대원칙: 파일 손실 금지
//  - 복사는 임시 이름(~fx????????.fxpart)으로 쓴 뒤 크기 확인 후 정식 이름으로 확정
//  - 다른 드라이브 이동은 복사 → 확인 → 원본 삭제 순서, 같은 드라이브는 이름 변경으로 한 번에
//  - 링크(심볼릭 링크·정션)는 삭제·이동 때 링크만 처리하고 원본 폴더 안으로 들어가지 않음
//  - 긴 경로(\\?\), 날짜·속성·대체 데이터 스트림 보존(CopyFile2)
//  - 실패는 조용히 넘기지 않고 목록으로 보고
#pragma once
#include "common.h"

namespace ops {

enum class Kind { Copy, Move, Delete, Recycle };

enum class ConflictAction { Overwrite, OverwriteIfNewer, Rename, Skip, Merge, Abort };

struct ConflictInfo {
    std::wstring src, dst;
    bool srcIsDir = false, dstIsDir = false;
    uint64_t srcSize = 0, dstSize = 0;
    FILETIME srcTime{}, dstTime{};
};

struct ConflictAnswer {
    ConflictAction action = ConflictAction::Skip;
    bool applyToAll = false;
};

enum class ErrorAction { Retry, Skip, Abort };

struct Progress {
    uint64_t bytesDone = 0, bytesTotal = 0;
    int filesDone = 0, filesTotal = 0;
    std::wstring current;
    bool scanning = false;
};

struct Failure {
    std::wstring path;
    std::wstring reason;
};

struct Result {
    int itemsDone = 0;
    int skipped = 0;
    std::vector<Failure> failures;
    bool aborted = false;
    std::wstring fatal;                       // 시작 전 거부 사유
    std::vector<std::wstring> topLevelTargets; // 작업 뒤 대상 쪽 최상위 항목(선택 표시용)
    // 되돌리기용: (원본, 이번 작업으로 새로 생긴 대상) — 덮어쓰거나 합친 대상은 넣지 않음(되돌리면 원래 있던 것이 사라지므로)
    std::vector<std::pair<std::wstring, std::wstring>> created;
    FILETIME started{};                        // 작업 시작 시각(UTC) — 휴지통에서 이번에 지운 것만 찾을 때 씀
};

class Host {
public:
    virtual ~Host() = default;
    virtual ConflictAnswer OnConflict(const ConflictInfo& info) = 0;
    virtual ErrorAction OnError(const std::wstring& path, DWORD err, const std::wstring& what) = 0;
    virtual void OnProgress(const Progress&) {}
    virtual bool Cancelled() { return false; }
    virtual void WaitIfPaused() {}
    virtual HWND OwnerWindow() { return nullptr; }
};

struct Request {
    Kind kind = Kind::Copy;
    std::vector<std::wstring> sources;
    std::wstring destDir;
};

// 실행 전 검사. 진행할 수 없으면 사유를 돌려줌(빈 문자열 = 진행 가능)
std::wstring Precheck(const Request& req);

// 작업 실행 (작업 스레드에서 호출)
Result Run(const Request& req, Host& host);

// 휴지통을 거치지 않고 바로 영구 삭제될 위험이 있는지 검사. 위험하면 사유 문자열
std::wstring RecycleWarning(const std::vector<std::wstring>& paths);

// 남은 임시 파일 이름인지 (~fx????????.fxpart)
bool IsTempPartName(const std::wstring& name);

// 휴지통으로 보낸 항목을 원래 자리로 되살림 (since 이후 지운 것 중 원래 경로가 같은 가장 최근 항목)
//  - 원래 자리에 같은 이름이 이미 있으면 되살리지 않음(덮어쓰지 않음)
struct RestoreResult {
    int restored = 0;
    std::vector<std::wstring> restoredPaths;
    std::vector<Failure> failures;
};
RestoreResult RestoreRecycled(const std::vector<std::wstring>& originals, const FILETIME& since);

} // namespace ops
