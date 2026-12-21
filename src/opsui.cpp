#include "opsui.h"
#include "util.h"
#include <dwmapi.h>

using namespace gfx;

namespace ui {

static std::wstring Describe(bool isDir, uint64_t size, const FILETIME& t) {
    if (isDir) return L"폴더 · " + util::FormatTime(t);
    return util::FormatSize(size) + L" · " + util::FormatTime(t);
}

DialogSpec ConflictSpec(const ops::ConflictInfo& c, ops::Kind kind) {
    std::wstring name = util::FileName(c.dst);
    bool bothDirs = c.srcIsDir && c.dstIsDir;
    bool sameKind = c.srcIsDir == c.dstIsDir;
    int cmp = CompareFileTime(&c.srcTime, &c.dstTime);
    DialogSpec s;
    s.emoji = bothDirs ? L"1F4C1" : L"1F4C4";
    s.title = bothDirs ? L"같은 이름의 폴더가 이미 있음" : L"같은 이름의 파일이 이미 있음";
    s.body = L"'" + name + L"'\n위치: " + util::Parent(c.dst) + L"\n\n" +
             L"기존 항목: " + Describe(c.dstIsDir, c.dstSize, c.dstTime) + (cmp < 0 && sameKind && !bothDirs ? L"  · 더 최신" : L"") + L"\n" +
             (kind == ops::Kind::Move ? L"옮길 항목: " : L"복사할 항목: ") +
             Describe(c.srcIsDir, c.srcSize, c.srcTime) + (cmp > 0 && sameKind && !bothDirs ? L"  · 더 최신" : L"");
    if (bothDirs) {
        s.options.push_back({1, L"1F91D", L"폴더 합치기", L"안의 항목을 하나씩 확인하며 합침"});
    } else if (sameKind) {
        s.options.push_back({2, L"1F501", L"덮어쓰기", L"기존 파일을 새 파일로 바꿈"});
        s.options.push_back({3, L"1F195", L"새 파일일 때만 덮어쓰기", L"수정한 날짜가 더 최신일 때만 바꿈"});
    }
    s.options.push_back({4, L"1F4D1", L"둘 다 남기기",
                         L"새 항목 이름을 '" + util::UniqueName(util::Parent(c.dst), name, c.srcIsDir) + L"'(으)로 함"});
    s.options.push_back({5, L"23ED", L"건너뛰기", L"이 항목은 그대로 둠"});
    s.checkText = L"남은 항목도 모두 같게 처리";
    s.buttons = {{6, L"작업 중지"}};
    s.defaultId = 5;
    s.cancelId = 6;
    return s;
}

ops::ConflictAnswer AskConflict(HWND owner, const ops::ConflictInfo& c, ops::Kind kind) {
    DialogSpec s = ConflictSpec(c, kind);
    int r = ShowDialog(owner, s);
    ops::ConflictAnswer a;
    a.applyToAll = s.checkValue;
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
    DialogSpec s;
    s.emoji = L"26A0";
    s.title = what;
    s.body = path + L"\n\n" + util::ErrorText(err);
    if (err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION)
        s.body += L"\n\n다른 프로그램이 이 파일을 쓰고 있음. 그 프로그램을 닫은 뒤 '다시 시도'를 누르면 됨.";
    else if (err == ERROR_DISK_FULL || err == ERROR_HANDLE_DISK_FULL)
        s.body += L"\n\n대상 드라이브에 남은 공간이 부족함.";
    else if (err == ERROR_ACCESS_DENIED)
        s.body += L"\n\n이 위치에 쓸 권한이 없거나 읽기 전용임.";
    s.buttons = {{3, L"작업 중지"}, {2, L"건너뛰기"}, {1, L"다시 시도", BtnStyle::Primary}};
    s.defaultId = 1;
    s.cancelId = 3;
    int r = ShowDialog(owner, s);
    return r == 1 ? ops::ErrorAction::Retry : r == 2 ? ops::ErrorAction::Skip : ops::ErrorAction::Abort;
}

void ShowFailures(HWND owner, const std::wstring& title, const std::vector<ops::Failure>& f) {
    std::wstring list;
    for (size_t i = 0; i < f.size() && i < 500; ++i) list += f[i].path + L"\n  → " + f[i].reason + L"\n";
    if (f.size() > 500) list += L"… 외 " + std::to_wstring(f.size() - 500) + L"개";
    while (!list.empty() && list.back() == L'\n') list.pop_back();
    DialogSpec s;
    s.emoji = L"26A0";
    s.title = title;
    s.body = std::to_wstring(f.size()) + L"개 항목을 처리하지 못함. 처리하지 못한 원본은 그대로 남아 있음.";
    s.detail = list;
    s.buttons = {{2, L"목록 복사"}, {1, L"닫기", BtnStyle::Primary}};
    s.defaultId = 1;
    s.cancelId = 1;
    if (ShowDialog(owner, s) == 2 && OpenClipboard(owner)) {
        EmptyClipboard();
        HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (list.size() + 1) * sizeof(wchar_t));
        if (g) {
            if (void* p = GlobalLock(g)) { memcpy(p, list.c_str(), (list.size() + 1) * sizeof(wchar_t)); GlobalUnlock(g); }
            if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
        }
        CloseClipboard();
    }
}

} // namespace ui

// ════════════════ Job ════════════════
Job::Job(HWND main, ops::Request req, std::function<void(Job*)> done) : onDone(std::move(done)), main_(main), req_(std::move(req)) {}
Job::~Job() { cancel_ = true; if (th_.joinable()) th_.join(); }

void Job::Start() {
    start_ = GetTickCount64();
    th_ = std::thread([this]() {
        result_ = ops::Run(req_, *this);
        PostMessageW(main_, WM_APP_OPS_DONE, 0, (LPARAM)this);
    });
}

void Job::Finish() { if (th_.joinable()) th_.join(); }

HWND Job::DialogOwner() const { return window && shownWindow && window->hwnd() ? window->hwnd() : main_; }

// 작업 스레드 → UI 스레드에서 실행하고 끝날 때까지 기다림
static void CallOnUi(HWND main, const std::function<void()>& fn) {
    SendMessageW(main, WM_APP_OPS_CALL, 0, (LPARAM)&fn);
}

ops::ConflictAnswer Job::OnConflict(const ops::ConflictInfo& info) {
    ops::ConflictAnswer ans;
    ans.action = ops::ConflictAction::Abort; // 창이 닫혀 대답을 못 받으면 멈춤
    CallOnUi(main_, [&]() { ans = ui::AskConflict(DialogOwner(), info, req_.kind); });
    return ans;
}

ops::ErrorAction Job::OnError(const std::wstring& path, DWORD err, const std::wstring& what) {
    ops::ErrorAction a = ops::ErrorAction::Abort;
    CallOnUi(main_, [&]() { a = ui::AskError(DialogOwner(), path, err, what); });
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

const wchar_t* Job::Emoji() const {
    switch (req_.kind) {
    case ops::Kind::Copy: return L"1F4CB";
    case ops::Kind::Move: return L"1F69A";
    default: return L"1F5D1";
    }
}

// ════════════════ ProgressWindow ════════════════
bool ProgressWindow::Open(HWND owner, int slot) {
    RECT or_{};
    GetWindowRect(owner, &or_);
    float s = DpiScale(owner);
    int w = (int)(460 * s), h = (int)(206 * s);
    int x = or_.left + ((or_.right - or_.left) - w) / 2, y = or_.top + ((or_.bottom - or_.top) - h) / 3;
    if (!IsWindowVisible(owner) || IsIconic(owner)) {
        MONITORINFO mi{sizeof(mi)};
        POINT cp; GetCursorPos(&cp);
        GetMonitorInfoW(MonitorFromPoint(cp, MONITOR_DEFAULTTONEAREST), &mi);
        x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2;
        y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - h) / 3;
    }
    if (slot > 0) {
        // 이미 떠 있는 진행 창과 겹치지 않게 아래로, 화면 밖이면 오른쪽 아래로 비킴
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromRect(&or_, MONITOR_DEFAULTTONEAREST), &mi);
        int step = (int)(30 * s);
        x += step * slot;
        y += (h + (int)(12 * s)) * slot;
        if (y + h > mi.rcWork.bottom) y = std::max((int)mi.rcWork.top, (int)mi.rcWork.bottom - h - step * (slot % 4));
        if (x + w > mi.rcWork.right) x = std::max((int)mi.rcWork.left, (int)mi.rcWork.right - w);
    }
    if (!CreateTop(APP_NAME, WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME, 0, owner, x, y, w, h)) return false;
    MARGINS m{1, 1, 1, 1};
    DwmExtendFrameIntoClientArea(hwnd_, &m);
    SetWindowPos(hwnd_, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    MakeFonts();
    SetTimer(hwnd_, 1, 120, nullptr);
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    return true;
}

void ProgressWindow::MakeFonts() {
    fTitle_ = Format(17.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, TitleFont());
    fBody_ = Format(13.f);
    fSmall_ = Format(12.f);
    fBtn_ = Format(13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
}

// 작업 중에 글자 크기·글꼴을 바꿈: 같은 자리에서 새 크기로
void ProgressWindow::OnLookChanged() {
    MakeFonts();
    RECT r{};
    GetWindowRect(hwnd_, &r);
    SetWindowPos(hwnd_, nullptr, r.left, r.top, PxI(460), PxI(206), SWP_NOZORDER | SWP_NOACTIVATE);
}

D2D1_RECT_F ProgressWindow::BtnCancel() const { float W = ClientW(), H = ClientH(); return D2D1::RectF(W - 112, H - 58, W - 24, H - 20); }
D2D1_RECT_F ProgressWindow::BtnPause() const { float W = ClientW(), H = ClientH(); return D2D1::RectF(W - 216, H - 58, W - 120, H - 20); }

void ProgressWindow::OnPaint(ID2D1DeviceContext*) {
    const auto& c = C();
    float W = ClientW();
    ops::Progress p = job_->Snapshot();
    Emoji(job_->Emoji(), D2D1::RectF(24, 22, 56, 54));
    std::wstring title = job_->Paused() ? L"일시 중지됨" : (p.scanning ? L"항목을 세는 중" : job_->Title());
    Text(title, fTitle_.Get(), D2D1::RectF(68, 22, W - 24, 54), c.text);
    std::wstring cur = p.current.empty() ? L"" : util::FileName(p.current);
    Text(cur, fBody_.Get(), D2D1::RectF(24, 66, W - 24, 88), c.text2);
    // 진행 막대
    D2D1_RECT_F bar = D2D1::RectF(24, 98, W - 24, 106);
    FillRound(bar, 4, c.bgBar);
    double frac = 0;
    if (p.bytesTotal > 0) frac = (double)p.bytesDone / p.bytesTotal;
    else if (p.filesTotal > 0) frac = (double)p.filesDone / p.filesTotal;
    frac = std::clamp(frac, 0.0, 1.0);
    if (frac > 0) FillRound(D2D1::RectF(bar.left, bar.top, bar.left + (float)((bar.right - bar.left) * frac), bar.bottom), 4,
                            job_->Paused() ? c.text3 : c.accent);
    // 수치
    std::wstring info = std::to_wstring(std::min(p.filesDone, std::max(p.filesTotal, p.filesDone))) + L" / " +
                        std::to_wstring(std::max(p.filesTotal, p.filesDone)) + L"개";
    if (p.bytesTotal) info += L" · " + util::FormatSize(p.bytesDone) + L" / " + util::FormatSize(p.bytesTotal);
    double secs = (GetTickCount64() - job_->StartTick()) / 1000.0;
    if (secs > 1 && p.bytesDone > 0) {
        double speed = p.bytesDone / secs;
        info += L" · " + util::FormatSize((uint64_t)speed) + L"/초";
        if (p.bytesTotal > p.bytesDone && speed > 0 && !job_->Paused()) {
            int left = (int)((p.bytesTotal - p.bytesDone) / speed);
            info += left >= 60 ? L" · 약 " + std::to_wstring(left / 60 + 1) + L"분 남음" : L" · 약 " + std::to_wstring(left + 1) + L"초 남음";
        }
    }
    Text(info, fSmall_.Get(), D2D1::RectF(24, 112, W - 24, 132), c.text3);
    // 단추
    D2D1_RECT_F bp = BtnPause(), bc = BtnCancel();
    FillRound(bp, 11, hover_ == 0 ? c.hoverStrong : c.bgBar);
    Text(job_->Paused() ? L"다시 시작" : L"일시 중지", fBtn_.Get(), bp, c.text, DWRITE_TEXT_ALIGNMENT_CENTER);
    FillRound(bc, 11, hover_ == 1 ? c.dangerSoftHover : c.dangerSoft);
    Text(L"취소", fBtn_.Get(), bc, c.danger, DWRITE_TEXT_ALIGNMENT_CENTER);
}

LRESULT ProgressWindow::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    auto in = [&](D2D1_RECT_F r, float x, float y) { return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom; };
    switch (msg) {
    case WM_NCCALCSIZE: if (wp) return 0; break;
    case WM_NCACTIVATE: return DefWindowProcW(hwnd_, msg, wp, -1);
    case WM_NCHITTEST: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd_, &p);
        float x = Dip(p.x), y = Dip(p.y);
        return (in(BtnPause(), x, y) || in(BtnCancel(), x, y)) ? HTCLIENT : HTCAPTION;
    }
    case WM_TIMER: Invalidate(); return 0;
    case WM_MOUSEMOVE: {
        float x = Dip(GET_X_LPARAM(lp)), y = Dip(GET_Y_LPARAM(lp));
        int h = in(BtnPause(), x, y) ? 0 : in(BtnCancel(), x, y) ? 1 : -1;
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
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) { job_->Cancel(); return 0; }
        if (wp == VK_SPACE || wp == VK_PAUSE) { job_->TogglePause(); Invalidate(); return 0; }
        break;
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
            int slot = 0;
            for (auto& o : jobs_) if (o.get() != j.get() && o->shownWindow) ++slot;
            j->shownWindow = j->window->Open(main_, slot);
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
        if (!r.fatal.empty()) ui::Info(main_, L"작업을 시작할 수 없음", r.fatal, true);
        else if (!r.failures.empty()) {
            const wchar_t* t = job->Request().kind == ops::Kind::Copy ? L"일부 항목을 복사하지 못함"
                             : job->Request().kind == ops::Kind::Move ? L"일부 항목을 옮기지 못함"
                                                                      : L"일부 항목을 지우지 못함";
            ui::ShowFailures(main_, t, r.failures);
        }
        if (job->onDone) job->onDone(job.get());
        return;
    }
}

void OpsManager::CancelAll() {
    for (auto& j : jobs_) j->Cancel();
}

void OpsManager::ThemeChanged() {
    for (auto& j : jobs_)
        if (j->window && j->window->hwnd()) { gfx::ApplyFrame(j->window->hwnd()); j->window->Invalidate(); }
}
