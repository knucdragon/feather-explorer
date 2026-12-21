// 파일 작업 화면: 진행 창, 같은 이름 처리 창, 오류 창, 실패 목록
#pragma once
#include "ui.h"
#include "fileops.h"
#include <thread>

namespace ui {
ops::ConflictAnswer AskConflict(HWND owner, const ops::ConflictInfo& c, ops::Kind kind);
ops::ErrorAction AskError(HWND owner, const std::wstring& path, DWORD err, const std::wstring& what);
void ShowFailures(HWND owner, const std::wstring& title, const std::vector<ops::Failure>& f);
// 화면 확인용 견본
DialogSpec ConflictSpec(const ops::ConflictInfo& c, ops::Kind kind);
}

class Job;

class ProgressWindow : public gfx::D2DWindow {
public:
    explicit ProgressWindow(Job* j) : job_(j) {}
    bool Open(HWND owner, int slot = 0);   // slot: 동시에 여러 작업이면 아래로 비켜 띄움
protected:
    void OnPaint(ID2D1DeviceContext*) override;
    LRESULT OnMessage(UINT, WPARAM, LPARAM) override;
    void OnLookChanged() override;
private:
    void MakeFonts();
    D2D1_RECT_F BtnPause() const;
    D2D1_RECT_F BtnCancel() const;
    Job* job_;
    Com<IDWriteTextFormat> fTitle_, fBody_, fSmall_, fBtn_;
    int hover_ = -1;
};

class Job : public ops::Host {
public:
    Job(HWND main, ops::Request req, std::function<void(Job*)> done);
    ~Job() override;
    void Start();
    void Finish();   // UI 스레드에서: 스레드 정리
    // ops::Host
    ops::ConflictAnswer OnConflict(const ops::ConflictInfo& info) override;
    ops::ErrorAction OnError(const std::wstring& path, DWORD err, const std::wstring& what) override;
    void OnProgress(const ops::Progress& p) override;
    bool Cancelled() override { return cancel_; }
    void WaitIfPaused() override;
    HWND OwnerWindow() override { return main_; }

    ops::Progress Snapshot();
    const ops::Request& Request() const { return req_; }
    const ops::Result& Result() const { return result_; }
    void TogglePause() { paused_ = !paused_; }
    bool Paused() const { return paused_; }
    void Cancel() { cancel_ = true; paused_ = false; }
    std::wstring Title() const;
    const wchar_t* Emoji() const;
    ULONGLONG StartTick() const { return start_; }
    HWND DialogOwner() const;   // UI 스레드에서만
    std::function<void(Job*)> onDone;
    std::unique_ptr<ProgressWindow> window;
    bool shownWindow = false;

private:
    HWND main_;
    ops::Request req_;
    ops::Result result_;
    std::thread th_;
    std::mutex mu_;
    ops::Progress prog_;
    std::atomic<bool> cancel_{false}, paused_{false};
    ULONGLONG start_ = 0;
};

// 작업 관리: 여러 작업 동시 진행, 끝나면 정리
class OpsManager {
public:
    void Init(HWND main) { main_ = main; }
    void Start(ops::Request req, std::function<void(const ops::Result&, const ops::Request&)> done);
    bool Busy() const { return !jobs_.empty(); }
    void OnCall(LPARAM lp);        // WM_APP_OPS_CALL
    void OnDone(LPARAM lp);        // WM_APP_OPS_DONE
    void Tick();                   // 진행 창 표시 여부 확인 (타이머)
    void CancelAll();
    void ThemeChanged();
private:
    HWND main_ = nullptr;
    std::vector<std::unique_ptr<Job>> jobs_;
};
