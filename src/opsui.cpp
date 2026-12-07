#include "opsui.h"
#include "util.h"

using namespace gfx;

namespace ui {

static int RunTaskDialog(TASKDIALOGCONFIG& tc, BOOL* verify = nullptr) {
    int btn = 0;
    TaskDialogIndirect(&tc, &btn, nullptr, verify);
    return btn;
}

bool Confirm(HWND owner, const std::wstring& title, const std::wstring& body, const std::wstring& yes, bool danger) {
    TASKDIALOGCONFIG tc{sizeof(tc)};
    tc.hwndParent = owner;
    tc.dwFlags = TDF_POSITION_RELATIVE_TO_WINDOW | TDF_ALLOW_DIALOG_CANCELLATION;
    tc.pszWindowTitle = APP_NAME;
    tc.pszMainIcon = danger ? TD_WARNING_ICON : nullptr;
    tc.pszMainInstruction = title.c_str();
    tc.pszContent = body.c_str();
    TASKDIALOG_BUTTON btns[] = {{100, yes.c_str()}, {IDCANCEL, L"아니요"}};
    tc.pButtons = btns;
    tc.cButtons = 2;
    tc.nDefaultButton = danger ? IDCANCEL : 100;
    return RunTaskDialog(tc) == 100;
}

void Info(HWND owner, const std::wstring& title, const std::wstring& body, bool warn) {
    TASKDIALOGCONFIG tc{sizeof(tc)};
    tc.hwndParent = owner;
    tc.dwFlags = TDF_POSITION_RELATIVE_TO_WINDOW | TDF_ALLOW_DIALOG_CANCELLATION;
    tc.pszWindowTitle = APP_NAME;
    tc.pszMainIcon = warn ? TD_WARNING_ICON : TD_INFORMATION_ICON;
    tc.pszMainInstruction = title.c_str();
    tc.pszContent = body.c_str();
    tc.dwCommonButtons = TDCBF_OK_BUTTON;
    RunTaskDialog(tc);
}

static std::wstring Describe(bool isDir, uint64_t size, const FILETIME& t) {
    if (isDir) return L"폴더 · " + util::FormatTime(t);
    return util::FormatSize(size) + L" · " + util::FormatTime(t);
}

ops::ConflictAnswer AskConflict(HWND owner, const ops::ConflictInfo& c, ops::Kind kind) {
    std::wstring name = util::FileName(c.dst);
    bool bothDirs = c.srcIsDir && c.dstIsDir;
    bool sameKind = c.srcIsDir == c.dstIsDir;
    int cmp = CompareFileTime(&c.srcTime, &c.dstTime);
    std::wstring title = bothDirs ? L"같은 이름의 폴더가 이미 있습니다" : L"같은 이름의 파일이 이미 있습니다";
    std::wstring body = L"'" + name + L"'\n위치: " + util::Parent(c.dst) + L"\n\n" +
                        L"기존: " + Describe(c.dstIsDir, c.dstSize, c.dstTime) + (cmp < 0 && sameKind && !bothDirs ? L"  (더 최신)" : L"") + L"\n" +
                        (kind == ops::Kind::Move ? L"옮길 항목: " : L"복사할 항목: ") +
                        Describe(c.srcIsDir, c.srcSize, c.srcTime) + (cmp > 0 && sameKind && !bothDirs ? L"  (더 최신)" : L"");
    std::vector<TASKDIALOG_BUTTON> btns;
    if (bothDirs) {
        btns.push_back({1, L"폴더 합치기\n안의 항목을 하나씩 확인하며 합침"});
    } else if (sameKind) {
        btns.push_back({2, L"덮어쓰기\n기존 파일을 새 파일로 바꿈"});
        btns.push_back({3, L"새 파일일 때만 덮어쓰기\n수정한 날짜가 더 최신일 때만 바꿈"});
    }
    std::wstring renameLabel = L"둘 다 남기기\n새 항목 이름을 '" + util::UniqueName(util::Parent(c.dst), name, c.srcIsDir) + L"'(으)로 함";
    btns.push_back({4, renameLabel.c_str()});
    btns.push_back({5, L"건너뛰기\n이 항목은 그대로 둠"});
    TASKDIALOG_BUTTON common[] = {{6, L"작업 중지"}};
    (void)common;
    TASKDIALOGCONFIG tc{sizeof(tc)};
    tc.hwndParent = owner;
    tc.dwFlags = TDF_POSITION_RELATIVE_TO_WINDOW | TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION;
    tc.pszWindowTitle = APP_NAME;
    tc.pszMainInstruction = title.c_str();
    tc.pszContent = body.c_str();
    tc.pButtons = btns.data();
    tc.cButtons = (UINT)btns.size();
    tc.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    tc.nDefaultButton = 5;
    tc.pszVerificationText = L"남은 항목도 모두 같게 처리";
    BOOL all = FALSE;
    int r = RunTaskDialog(tc, &all);
    ops::ConflictAnswer a;
    a.applyToAll = all != FALSE;
    switch (r) {
    case 1: a.action = ops::ConflictAction::Merge; break;
    case 2: a.action = ops::ConflictAction::Overwrite; break;
    case 3: a.action = ops::ConflictAction::OverwriteIfNewer; break;
    case 4: a.action = ops::ConflictAction::Rename; break;
    case 5: a.action = ops::ConflictAction::Skip; break;
    default: a.action = ops::ConflictAction::Abort; a.applyToAll = false; break;
    }
    return a;
}

ops::ErrorAction AskError(HWND owner, const std::wstring& path, DWORD err, const std::wstring& what) {
    std::wstring body = path + L"\n\n" + util::ErrorText(err);
    if (err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION)
        body += L"\n\n다른 프로그램이 이 파일을 쓰고 있습니다. 그 프로그램을 닫은 뒤 '다시 시도'를 눌러 주세요.";
    else if (err == ERROR_DISK_FULL || err == ERROR_HANDLE_DISK_FULL)
        body += L"\n\n대상 드라이브에 남은 공간이 부족합니다.";
    else if (err == ERROR_ACCESS_DENIED)
        body += L"\n\n이 위치에 쓸 권한이 없거나 읽기 전용입니다.";
    TASKDIALOG_BUTTON btns[] = {{1, L"다시 시도"}, {2, L"건너뛰기"}, {3, L"작업 중지"}};
    TASKDIALOGCONFIG tc{sizeof(tc)};
    tc.hwndParent = owner;
    tc.dwFlags = TDF_POSITION_RELATIVE_TO_WINDOW;
    tc.pszWindowTitle = APP_NAME;
    tc.pszMainIcon = TD_WARNING_ICON;
    tc.pszMainInstruction = what.c_str();
    tc.pszContent = body.c_str();
    tc.pButtons = btns;
    tc.cButtons = 3;
    tc.nDefaultButton = 1;
    int r = RunTaskDialog(tc);
    return r == 1 ? ops::ErrorAction::Retry : r == 2 ? ops::ErrorAction::Skip : ops::ErrorAction::Abort;
}

void ShowFailures(HWND owner, const std::wstring& title, const std::vector<ops::Failure>& f) {
    std::wstring list;
    for (size_t i = 0; i < f.size() && i < 200; ++i) list += f[i].path + L"\n  → " + f[i].reason + L"\n";
    if (f.size() > 200) list += L"… 외 " + std::to_wstring(f.size() - 200) + L"개";
    std::wstring body = std::to_wstring(f.size()) + L"개 항목을 처리하지 못했습니다. 원본은 그대로 남아 있습니다.";
    TASKDIALOGCONFIG tc{sizeof(tc)};
    tc.hwndParent = owner;
    tc.dwFlags = TDF_POSITION_RELATIVE_TO_WINDOW | TDF_EXPANDED_BY_DEFAULT | TDF_ALLOW_DIALOG_CANCELLATION;
    tc.pszWindowTitle = APP_NAME;
    tc.pszMainIcon = TD_WARNING_ICON;
    tc.pszMainInstruction = title.c_str();
    tc.pszContent = body.c_str();
    tc.pszExpandedInformation = list.c_str();
    tc.pszExpandedControlText = L"목록 접기";
    tc.pszCollapsedControlText = L"목록 보기";
    TASKDIALOG_BUTTON btns[] = {{1, L"목록 복사"}};
    tc.pButtons = btns;
    tc.cButtons = 1;
    tc.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    tc.nDefaultButton = IDCLOSE;
    if (RunTaskDialog(tc) == 1 && OpenClipboard(owner)) {
        EmptyClipboard();
        HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (list.size() + 1) * sizeof(wchar_t));
        memcpy(GlobalLock(g), list.c_str(), (list.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(g);
        SetClipboardData(CF_UNICODETEXT, g);
        CloseClipboard();
    }
}

} // namespace ui

// ════════════════ Job ════════════════
Job::Job(HWND main, ops::Request req, std::function<void(Job*)> done) : onDone(std::move(done)), main_(main), req_(std::move(req)) {}
Job::~Job() { if (th_.joinable()) th_.join(); }

void Job::Start() {
    start_ = GetTickCount64();
    th_ = std::thread([this]() {
        result_ = ops::Run(req_, *this);
        PostMessageW(main_, WM_APP_OPS_DONE, 0, (LPARAM)this);
    });
}

void Job::Finish() { if (th_.joinable()) th_.join(); }

// 작업 스레드 → UI 스레드에서 실행하고 끝날 때까지 기다림
static void CallOnUi(HWND main, const std::function<void()>& fn) {
    SendMessageW(main, WM_APP_OPS_CALL, 0, (LPARAM)&fn);
}

ops::ConflictAnswer Job::OnConflict(const ops::ConflictInfo& info) {
    ops::ConflictAnswer ans;
    HWND owner = window && shownWindow ? window->hwnd() : main_;
    CallOnUi(main_, [&]() { ans = ui::AskConflict(owner, info, req_.kind); });
    return ans;
}

ops::ErrorAction Job::OnError(const std::wstring& path, DWORD err, const std::wstring& what) {
    ops::ErrorAction a = ops::ErrorAction::Skip;
    HWND owner = window && shownWindow ? window->hwnd() : main_;
    CallOnUi(main_, [&]() { a = ui::AskError(owner, path, err, what); });
    return a;
}

void Job::OnProgress(const ops::Progress& p) {
    std::lock_guard<std::mutex> g(mu_);
    prog_ = p;
}

ops::Progress Job::Snapshot() {
    std::lock_guard<std::mutex> g(mu_);
    return prog_;
}

void Job::WaitIfPaused() {
    while (paused_ && !cancel_) Sleep(100);
}

std::wstring Job::Title() const {
    switch (req_.kind) {
    case ops::Kind::Copy: return L"복사하는 중";
    case ops::Kind::Move: return L"옮기는 중";
    case ops::Kind::Delete: return L"영구 삭제하는 중";
    case ops::Kind::Recycle: return L"휴지통으로 보내는 중";
    }
    return L"";
}

// ════════════════ ProgressWindow ════════════════
bool ProgressWindow::Open(HWND owner) {
    RECT or_{};
    GetWindowRect(owner, &or_);
    float s = DpiScale(owner);
    int w = (int)(440 * s), h = (int)(190 * s);
    int x = or_.left + ((or_.right - or_.left) - w) / 2, y = or_.top + ((or_.bottom - or_.top) - h) / 3;
    if (!CreateTop(APP_NAME, WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_DLGMODALFRAME, owner, x, y, w, h)) return false;
    fTitle_ = Format(15.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, TitleFont());
    fBody_ = Format(12.5f);
    fSmall_ = Format(11.5f);
    fBtn_ = Format(12.5f, DWRITE_FONT_WEIGHT_MEDIUM);
    SetTimer(hwnd_, 1, 120, nullptr);
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    return true;
}

D2D1_RECT_F ProgressWindow::BtnCancel() const { float W = ClientW(), H = ClientH(); return D2D1::RectF(W - 104, H - 46, W - 20, H - 14); }
D2D1_RECT_F ProgressWindow::BtnPause() const { float W = ClientW(), H = ClientH(); return D2D1::RectF(W - 200, H - 46, W - 112, H - 14); }

void ProgressWindow::OnPaint(ID2D1DeviceContext*) {
    const auto& c = C();
    float W = ClientW();
    ops::Progress p = job_->Snapshot();
    std::wstring title = job_->Paused() ? L"일시 중지됨" : (p.scanning ? L"항목을 세는 중" : job_->Title());
    Text(title, fTitle_.Get(), D2D1::RectF(20, 14, W - 20, 40), c.text);
    std::wstring cur = p.current.empty() ? L"" : util::FileName(p.current);
    Text(cur, fBody_.Get(), D2D1::RectF(20, 44, W - 20, 64), c.text2);
    // 진행 막대
    D2D1_RECT_F bar = D2D1::RectF(20, 74, W - 20, 82);
    FillRound(bar, 4, c.bgBar);
    double frac = 0;
    if (p.bytesTotal > 0) frac = (double)p.bytesDone / p.bytesTotal;
    else if (p.filesTotal > 0) frac = (double)p.filesDone / p.filesTotal;
    frac = std::clamp(frac, 0.0, 1.0);
    if (frac > 0) FillRound(D2D1::RectF(bar.left, bar.top, bar.left + (float)((bar.right - bar.left) * frac), bar.bottom), 4,
                            job_->Paused() ? c.text3 : c.accent);
    // 수치
    std::wstring info = std::to_wstring(p.filesDone) + L" / " + std::to_wstring(p.filesTotal) + L"개";
    if (p.bytesTotal) info += L" · " + util::FormatSize(p.bytesDone) + L" / " + util::FormatSize(p.bytesTotal);
    double secs = (GetTickCount64() - job_->StartTick()) / 1000.0;
    if (secs > 1 && p.bytesDone > 0) info += L" · " + util::FormatSize((uint64_t)(p.bytesDone / secs)) + L"/초";
    Text(info, fSmall_.Get(), D2D1::RectF(20, 88, W - 20, 108), c.text3);
    // 버튼
    D2D1_RECT_F bp = BtnPause(), bc = BtnCancel();
    FillRound(bp, 8, hover_ == 0 ? 0xE5E8EB : c.bgBar);
    Text(job_->Paused() ? L"다시 시작" : L"일시 중지", fBtn_.Get(), bp, c.text, DWRITE_TEXT_ALIGNMENT_CENTER);
    FillRound(bc, 8, hover_ == 1 ? 0xFFE3E5 : 0xFFEEF0);
    Text(L"취소", fBtn_.Get(), bc, c.danger, DWRITE_TEXT_ALIGNMENT_CENTER);
}

LRESULT ProgressWindow::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TIMER: Invalidate(); return 0;
    case WM_MOUSEMOVE: {
        float x = Dip(GET_X_LPARAM(lp)), y = Dip(GET_Y_LPARAM(lp));
        auto in = [&](D2D1_RECT_F r) { return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom; };
        int h = in(BtnPause()) ? 0 : in(BtnCancel()) ? 1 : -1;
        if (h != hover_) { hover_ = h; Invalidate(); }
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE: hover_ = -1; Invalidate(); return 0;
    case WM_LBUTTONUP: {
        if (hover_ == 0) job_->TogglePause();
        else if (hover_ == 1) job_->Cancel();
        Invalidate();
        return 0;
    }
    case WM_CLOSE: job_->Cancel(); return 0;
    }
    return D2DWindow::OnMessage(msg, wp, lp);
}

// ════════════════ OpsManager ════════════════
void OpsManager::Start(ops::Request req, std::function<void(const ops::Result&, const ops::Request&)> done) {
    auto job = std::make_unique<Job>(main_, std::move(req), [done](Job* j) { if (done) done(j->Result(), j->Request()); });
    Job* raw = job.get();
    jobs_.push_back(std::move(job));
    raw->window = std::make_unique<ProgressWindow>(raw);
    raw->Start();
    SetTimer(main_, 77, 150, nullptr);
}

void OpsManager::Tick() {
    bool any = false;
    for (auto& j : jobs_) {
        any = true;
        // 0.4초 넘게 걸리는 작업만 진행 창을 띄움 (빠른 작업은 깜빡임 없이 끝냄)
        if (!j->shownWindow && GetTickCount64() - j->StartTick() > 400) {
            j->shownWindow = j->window->Open(main_);
        }
    }
    if (!any) KillTimer(main_, 77);
}

void OpsManager::OnCall(LPARAM lp) {
    auto* fn = reinterpret_cast<const std::function<void()>*>(lp);
    (*fn)();
}

void OpsManager::OnDone(LPARAM lp) {
    Job* j = reinterpret_cast<Job*>(lp);
    for (auto it = jobs_.begin(); it != jobs_.end(); ++it) {
        if (it->get() != j) continue;
        std::unique_ptr<Job> job = std::move(*it);
        jobs_.erase(it);
        job->Finish();
        job->window.reset();
        const ops::Result& r = job->Result();
        if (!r.fatal.empty()) ui::Info(main_, L"작업을 시작할 수 없습니다", r.fatal, true);
        else if (!r.failures.empty()) ui::ShowFailures(main_, job->Title() == L"복사하는 중" ? L"일부 항목을 복사하지 못했습니다"
                                                             : L"일부 항목을 처리하지 못했습니다", r.failures);
        if (job->onDone) job->onDone(job.get());
        return;
    }
}

void OpsManager::CancelAll() {
    for (auto& j : jobs_) j->Cancel();
}
