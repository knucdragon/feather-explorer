#include "mainwnd.h"
#include "util.h"
#include "settings.h"
#include "integration.h"
#include <cmath>
#include <map>
#include <dbt.h>

using namespace gfx;

static MainWindow* g_main = nullptr;

static LRESULT CALLBACK IpcProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COPYDATA && g_main) {
        auto* cds = reinterpret_cast<COPYDATASTRUCT*>(l);
        if (cds && cds->dwData == 0xFE01 && cds->lpData) {
            std::wstring cmd((const wchar_t*)cds->lpData, cds->cbData / sizeof(wchar_t));
            while (!cmd.empty() && cmd.back() == L'\0') cmd.pop_back();
            g_main->HandleCommandLine(cmd, true);
        }
        return TRUE;
    }
    return DefWindowProcW(h, m, w, l);
}

static void Pump(int ms) {
    ULONGLONG until = GetTickCount64() + ms;
    while (GetTickCount64() < until) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        Sleep(15);
    }
}

static bool SetClipboardText(HWND owner, const std::wstring& s) {
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    bool ok = false;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
    if (g) {
        if (void* p = GlobalLock(g)) { memcpy(p, s.c_str(), (s.size() + 1) * sizeof(wchar_t)); GlobalUnlock(g); }
        ok = SetClipboardData(CF_UNICODETEXT, g) != nullptr;
        if (!ok) GlobalFree(g);
    }
    CloseClipboard();
    return ok;
}

MainWindow::MainWindow() {
    panes_[0] = std::make_unique<Pane>(0, this);
    panes_[1] = std::make_unique<Pane>(1, this);
    g_main = this;
}

MainWindow::~MainWindow() {
    if (hwnd_) RemoveClipboardFormatListener(hwnd_);
    RemoveTray();
    if (ipc_) DestroyWindow(ipc_);
    g_main = nullptr;
}

bool MainWindow::Create(bool startHidden) {
    Settings& s = Cfg();
    if (!CreateTop(APP_NAME, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, 0, nullptr, s.x, s.y, s.w, s.h)) return false;
    // 저장해 둔 창 위치 (작업 영역 좌표 · 화면 밖이면 윈도가 알아서 안으로)
    if (s.x != (int)CW_USEDEFAULT && s.w > 200 && s.h > 150) {
        WINDOWPLACEMENT wp{sizeof(wp)};
        GetWindowPlacement(hwnd_, &wp);
        wp.rcNormalPosition = {s.x, s.y, s.x + s.w, s.y + s.h};
        wp.showCmd = SW_HIDE;
        wp.flags = 0;
        SetWindowPlacement(hwnd_, &wp);
    }
    fStatus_ = Format(12.f);
    fStatusB_ = Format(12.f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    ops_.Init(hwnd_);
    SetFavoriteFolders(s.favorites);
    for (auto& p : panes_) if (!p->Create(hwnd_)) return false;
    nav_ = std::make_unique<NavPane>(this);
    if (!nav_->Create(hwnd_)) return false;
    nav_->Reload();
    AddClipboardFormatListener(hwnd_);   // 붙여넣기 단추를 클립보드에 맞춰 켜고 끔
    for (int i = 0; i < 2; ++i) panes_[i]->LoadFrom(s.pane[i]);
    active_ = s.dual ? s.activePane : 0;

    // 다른 실행이 찾아올 수 있는 메시지 전용 창
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = IpcProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"FeatherExplorerIPC";
    RegisterClassExW(&wc);
    ipc_ = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);

    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    AddTray();
    RegisterHotkey();
    // Win+E·폴더 열기 연결 상태를 설정과 맞춤 (프로그램 위치가 바뀌었을 수 있음)
    if (s.winEHook || s.defaultExplorer) integration::SetWinEHook(true);
    if (s.defaultExplorer) integration::SetFolderHook(true);
    if (integration::IsAutoStartOn()) integration::SetAutoStart(true);
    UpdateWatcher();

    ApplyTheme();
    LayoutChildren();
    SetActive(active_);
    if (!startHidden) {
        ShowWindow(hwnd_, s.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
        SetFocus(Active().List().hwnd());
        ShowNewFeatureTip();
        PostMessageW(hwnd_, WM_APP_ASK_WINE, 0, 0);
    }
    return true;
}

void MainWindow::ApplyTheme() {
    int mode = Cfg().theme;
    SetDark(mode == 0 ? SystemPrefersDark() : mode == 2);
    ApplyFrame(hwnd_);
    for (auto& p : panes_) p->ThemeChanged();
    if (nav_) nav_->ThemeChanged();
    ops_.ThemeChanged();
    if (qv_) qv_->ThemeChanged();
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
}

// ── 배치 ──
D2D1_RECT_F MainWindow::CapBtn(int i) const {
    float W = ClientW();
    float x = W - CapW() * (3 - i);
    return D2D1::RectF(x, 0, x + CapW(), TabH());
}

D2D1_RECT_F MainWindow::SplitterRect() const {
    float W = ClientW(), H = ClientH() - StatusH();
    float x = std::round((W - 5) * Cfg().split);
    return D2D1::RectF(x, 0, x + 5, H);
}

D2D1_RECT_F MainWindow::MenuBtnRect() const {
    if (Explorer()) return D2D1::RectF(-100, -100, -100, -100);   // 탐색기형: 명령 줄의 ⋯가 대신함
    float H = ClientH();
    return D2D1::RectF(4, H - StatusH() + 3, 34, H - 3);
}

// 탐색기형: [탭 · 주소 + 검색 · 명령 줄] 아래에 [탐색 창 | 목록], 맨 아래 상태 줄 (윈도 11 탐색기와 같은 큰 배치)
// 간결형: 탭 · 주소 · 목록만 (목록을 가장 넓게)
void MainWindow::LayoutChildren() {
    if (!hwnd_) return;
    RECT rc;
    GetClientRect(hwnd_, &rc);
    int W = rc.right, H = rc.bottom - PxI(StatusH());
    int cap = PxI(CapW() * 3);
    int sx = W, sw = 0;
    if (Cfg().dual) {
        D2D1_RECT_F sp = SplitterRect();
        sx = PxI(sp.left);
        sw = PxI(5);
    }
    // 탐색 창: 붙는 쪽 목록이 너무 좁아지면 감춤
    int navPx = 0;
    if (Explorer() && Cfg().showNav) {
        navPx = PxI((float)Cfg().navW);
        if (sx - navPx < PxI(260)) navPx = 0;
    }
    if (Cfg().dual) {
        panes_[0]->Layout(0, 0, sx, H, 0, navPx);
        panes_[1]->Layout(sx + sw, 0, W - sx - sw, H, cap);
        panes_[0]->Show(true);
        panes_[1]->Show(true);
    } else {
        Pane& a = *panes_[active_];
        Pane& b = *panes_[1 - active_];
        a.Layout(0, 0, W, H, cap, navPx);
        a.Show(true);
        b.Show(false);
    }
    if (nav_) {
        if (navPx > 0) {
            float sc = DpiScale(hwnd_);
            int head = (int)(38 * sc) * 2 + (int)(40 * sc);   // Pane::Layout과 같은 셈
            nav_->Move(0, head, navPx, std::max(0, H - head));
            ShowWindow(nav_->hwnd(), SW_SHOWNA);
        } else ShowWindow(nav_->hwnd(), SW_HIDE);
    }
    if (qv_) qv_->Redock();
    Invalidate();
}

void MainWindow::SetLayout(int layout) {
    if (Cfg().layout == layout) return;
    Cfg().layout = layout;
    for (auto& p : panes_) { p->Address().Invalidate(); p->Commands().Invalidate(); }
    LayoutChildren();
    BarsChanged();
    Toast(layout == 0 ? L"1F5C2" : L"1FAB6",
          layout == 0 ? L"탐색기형 배치 · 왼쪽 탐색 창·검색 상자·명령 줄" : L"간결형 배치 · 목록을 가장 넓게 · 기능은 상태 줄 단추와 단축키로");
}

void MainWindow::ToggleNav() {
    if (!Explorer()) { SetLayout(0); if (Cfg().showNav) return; }
    Cfg().showNav = !Cfg().showNav;
    LayoutChildren();
}

void MainWindow::BarsChanged() {
    for (auto& p : panes_) p->Commands().Invalidate();
    if (nav_) nav_->Invalidate();
}

void MainWindow::OnPaint(ID2D1DeviceContext*) {
    const auto& c = C();
    float W = ClientW(), H = ClientH();
    // 제목 표시줄 자리의 창 단추 (최소화·최대화·닫기)
    Fill(D2D1::RectF(W - CapW() * 3 - 1, 0, W, TabH()), c.bgBar);
    bool activeWnd = GetForegroundWindow() == hwnd_;
    for (int i = 0; i < 3; ++i) {
        D2D1_RECT_F r = CapBtn(i);
        bool hov = capHover_ == i, prs = capPress_ == i && hov;
        UINT32 glyph = activeWnd ? c.text : c.text3;
        if (i == 2 && hov) { Fill(r, prs ? 0xB32718 : 0xC42B1C); glyph = 0xFFFFFF; }
        else if (hov) Fill(r, prs ? c.line : c.hoverStrong);
        float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        if (i == 0) LineH(cx - 5, cx + 5, cy + 0.5f, glyph, 1.f);
        else if (i == 1) {
            if (IsZoomed(hwnd_)) {
                StrokeRound(D2D1::RectF(cx - 5, cy - 3, cx + 3, cy + 5), 1.5f, glyph, 1.f);
                Line({cx - 3, cy - 5}, {cx + 4, cy - 5}, glyph, 1.f);
                Line({cx + 5, cy - 3}, {cx + 5, cy + 3}, glyph, 1.f);
            } else StrokeRound(D2D1::RectF(cx - 5, cy - 5, cx + 5, cy + 5), 1.5f, glyph, 1.f);
        } else Cross(cx, cy, 10, glyph, 1.f);
    }
    if (Cfg().dual) {
        D2D1_RECT_F sp = SplitterRect();
        Fill(D2D1::RectF(sp.left, 0, sp.right, sp.bottom), c.bgBar);
        Fill(D2D1::RectF(sp.left, TabH(), sp.right, sp.bottom), c.bgBar);
        LineV(sp.left + 2.5f, TabH() + 6, sp.bottom - 6, c.line);
    }
    // 상태 줄
    float top = H - StatusH();
    Fill(D2D1::RectF(0, top, W, H), c.bgBar);
    LineH(0, W, top + 0.5f, c.line);
    D2D1_RECT_F mb = MenuBtnRect();
    if (!Explorer()) {
        if (hoverMenu_) FillRound(mb, 7, c.hoverStrong);
        for (int i = 0; i < 3; ++i) LineH(mb.left + 9, mb.right - 9, (mb.top + mb.bottom) / 2 - 5 + i * 5, c.text2, 1.5f);
    } else {
        // 탐색기형: 오른쪽 끝 보기 단추 (자세히 · 여러 열 목록) — 윈도 탐색기와 같은 자리
        TabState* at = Active().Active();
        for (int i = 4; i < 6; ++i) {
            D2D1_RECT_F r = StatusBtnRect(i);
            bool on = at && at->viewMode == (i == 4 ? 1 : 0);
            if (on) FillRound(r, 6, c.accentSoft);
            else if (hoverStatus_ == i) FillRound(r, 6, c.hoverStrong);
            UINT32 g = on ? c.accent : c.text2;
            float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
            if (i == 4) {
                for (int k = 0; k < 3; ++k) {
                    float ly = cy - 4.5f + k * 4.5f;
                    Fill(D2D1::RectF(cx - 7, ly - 1, cx - 4.5f, ly + 1.5f), g);
                    LineH(cx - 3, cx + 7, ly + 0.25f, g, 1.4f);
                }
            } else {
                for (int col = 0; col < 2; ++col)
                    for (int k = 0; k < 3; ++k) {
                        float lx = cx - 7 + col * 7.5f, ly = cy - 4.5f + k * 4.5f;
                        Fill(D2D1::RectF(lx, ly - 1, lx + 2, ly + 1.5f), g);
                        LineH(lx + 3, lx + 6, ly + 0.25f, g, 1.4f);
                    }
            }
        }
    }
    // 자주 쓰는 기능 단추 (간결형: 화면을 줄이지 않도록 상태 줄 안에) — 마우스를 올리면 오른쪽에 설명
    if (!Explorer()) {
        TabState* at = Active().Active();
        bool pc = !at || IsDrivesPath(at->path);
        bool on[4] = {qv_ && qv_->IsOpen(), false, false, !pc && at && Cfg().IsFavorite(at->path)};
        bool dim[4] = {false, false, undo_.empty(), pc};
        const wchar_t* em[4] = {L"1F3DE", L"26A1", L"21A9", L"2B50"};
        for (int i = 0; i < 4; ++i) {
            D2D1_RECT_F r = StatusBtnRect(i);
            if (on[i]) FillRound(r, 7, c.accentSoft);
            else if (hoverStatus_ == i && !dim[i]) FillRound(r, 7, c.hoverStrong);
            float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
            if (i == 2) LineIcon(kIconUndo, cx, cy, dim[i] ? c.disabled : c.text2);   // 밝은 바탕에서도 또렷하게 선 아이콘
            else Emoji(em[i], D2D1::RectF(cx - 8, cy - 8, cx + 8, cy + 8), dim[i] ? 0.35f : 1.f);
        }
    }

    Pane& p = Active();
    TabState* t = p.Active();
    std::wstring left, right;
    if (t) {
        int dirs = 0, files = 0;
        uint64_t bytes = 0;
        for (auto& e : t->items) { if (e.isDir()) ++dirs; else { ++files; bytes += e.size; } }
        if (IsDrivesPath(t->path)) {
            int favs = 0, places = 0, drives = 0;
            for (auto& e : t->items) { if (e.place == 1) ++favs; else if (e.place == 2) ++places; else ++drives; }
            left = (favs ? L"즐겨찾기 " + std::to_wstring(favs) + L" · " : L"") + L"자주 쓰는 폴더 " + std::to_wstring(places) +
                   L" · 드라이브 " + std::to_wstring(drives);
        }
        else left = L"폴더 " + std::to_wstring(dirs) + L" · 파일 " + std::to_wstring(files) + L" (" + util::FormatSize(bytes) + L")";
        if (!t->filter.empty()) left += L"  · 전체 " + std::to_wstring(t->all.size()) + L"개 중 거름";
        int sel = p.List().SelectedCount();
        if (sel > 0) {
            left += L"    선택 " + std::to_wstring(sel) + L"개";
            uint64_t sb = p.List().SelectedBytes();
            if (sb) left += L" (" + util::FormatSize(sb) + L")";
        }
        if (!IsDrivesPath(t->path) && t->path.size() >= 3 && t->path[1] == L':') {
            // 남은 공간은 몇 초에 한 번만 다시 읽음. 네트워크 경로는 묻지 않음 (응답이 늦으면 화면이 멈추므로)
            static std::wstring cacheRoot, cacheText;
            static ULONGLONG cacheTick = 0;
            std::wstring root = t->path.substr(0, 3);
            if (cacheRoot != root || GetTickCount64() - cacheTick > 5000) {
                cacheRoot = root;
                cacheTick = GetTickCount64();
                cacheText.clear();
                if (GetDriveTypeW(root.c_str()) != DRIVE_REMOTE) {
                    ULARGE_INTEGER fr{}, tot{};
                    if (GetDiskFreeSpaceExW(root.c_str(), &fr, &tot, nullptr))
                        cacheText = root.substr(0, 2) + L" " + util::FormatSize(fr.QuadPart) + L" 남음 (총 " + util::FormatSize(tot.QuadPart) + L")";
                }
            }
            right = cacheText;
        }
    }
    if (ops_.Busy()) right = L"작업 진행 중    " + right;
    float leftX = Explorer() ? 12.f : StatusBtnRect(3).right + 10;
    float R = Explorer() ? StatusBtnRect(4).left - 10 : W - 12;   // 오른쪽 글의 끝 (탐색기형은 보기 단추 앞)
    float leftEnd = W * 0.62f;
    toastRect_ = {};
    std::wstring hint = hoverStatus_ >= 0 ? StatusBtnHint(hoverStatus_) : cmdHint_;
    if (!hint.empty()) {
        // 단추 설명
        float tw = MeasureText(fStatus_.Get(), hint) + 12;
        leftEnd = std::min(leftEnd, R - tw - 12);
        Text(hint, fStatus_.Get(), D2D1::RectF(std::max(leftX, R - tw), top, R, H), c.text, DWRITE_TEXT_ALIGNMENT_TRAILING);
    } else if (!toastText_.empty() && GetTickCount64() - toastAt_ < toastMs_) {
        // 방금 끝난 일 알림 (몇 초 뒤 사라짐) — 되돌릴 수 있으면 눌러서 바로 되돌림
        float tw = MeasureText(fStatusB_.Get(), toastText_) + 30;
        float x0 = std::max(std::max(leftX + 120, W * 0.3f), R - tw);   // 알림은 잠깐이므로 왼쪽 글보다 먼저 자리를 줌
        toastRect_ = D2D1::RectF(x0 - 8, top + 4, R + 6, H - 4);
        FillRound(toastRect_, 7, toastUndo_ && hoverToast_ ? c.select : c.accentSoft);
        Emoji(toastEmoji_, D2D1::RectF(x0, top + 6.5f, x0 + 15, top + 21.5f));
        Text(toastText_, fStatusB_.Get(), D2D1::RectF(x0 + 22, top, R, H), c.accent);
        leftEnd = std::min(leftEnd, x0 - 16);
    } else {
        Text(right, fStatus_.Get(), D2D1::RectF(W * 0.5f, top, R, H), c.text3, DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    Text(left, fStatus_.Get(), D2D1::RectF(leftX, top, std::max(leftX, leftEnd), H), c.text2);
}

void MainWindow::SetActive(int i) {
    if (!Cfg().dual) i = active_;
    bool changed = active_ != i;
    active_ = i;
    if (changed && qv_) qv_->Redock();   // 미리보기는 늘 반대편 창 자리에
    BarsChanged();
    for (auto& p : panes_) { p->Tabs().Invalidate(); p->List().Invalidate(); }
    UpdateTitle();
    Invalidate();
}

void MainWindow::UpdateTitle() {
    TabState* t = Active().Active();
    std::wstring title = (t ? DisplayName(t->path) + L" - " : L"") + APP_NAME;
    SetWindowTextW(hwnd_, title.c_str());
}

Pane* MainWindow::PaneOf(FileList* l) {
    for (auto& p : panes_) if (&p->List() == l) return p.get();
    return panes_[0].get();
}

// ── PaneHost ──
void MainWindow::PaneActivated(Pane* p) { if (p->Id() != active_) { SetActive(p->Id()); UpdateQuickView(); } }
void MainWindow::PaneChanged(Pane* p) { if (p->Id() == active_) { UpdateTitle(); UpdateQuickView(); } Invalidate(); BarsChanged(); }
void MainWindow::ListActivated(FileList* l) { PaneActivated(PaneOf(l)); }
bool MainWindow::ListIsActive(FileList* l) { return &Active().List() == l; }
void MainWindow::ListSelectionChanged(FileList* l) {
    if (&Active().List() == l) UpdateQuickView();
    Invalidate();
    PaneOf(l)->Commands().Invalidate();
}

std::vector<std::wstring> MainWindow::SelectedPaths(Pane& p) {
    std::vector<std::wstring> v;
    for (int i : p.List().SelectedIndexes()) v.push_back(p.List().FullPath(i));
    return v;
}

void MainWindow::OpenPath(Pane& p, const std::wstring& full, bool isDir, bool newTab) {
    if (full.empty()) return;
    std::wstring target;
    if (isDir) target = full;
    else if (util::Lower(util::Extension(full)) == L"lnk") target = shell::ResolveLinkToFolder(full);
    if (target.empty()) {
        if (!newTab) { if (qv_ && qv_->IsOpen()) qv_->Close(); shell::Open(hwnd_, full); }
        return;
    }
    if (newTab) p.NewTab(target, false);
    else p.Navigate(target);
}

void MainWindow::OpenEntry(Pane& p, int index, bool newTab) {
    TabState* t = p.Active();
    if (!t || index < 0 || index >= (int)t->items.size()) return;
    OpenPath(p, p.List().FullPath(index), t->items[index].isDir(), newTab);
}

void MainWindow::ListOpen(FileList* l, int index) { OpenEntry(*PaneOf(l), index, false); }
void MainWindow::ListOpenNewTab(FileList* l, int index) { OpenEntry(*PaneOf(l), index, true); }

bool MainWindow::ListKey(FileList* l, UINT vk, bool ctrl, bool shift, bool alt) {
    Pane& p = *PaneOf(l);
    FileList& L = p.List();
    TabState* t = p.Active();
    if (!t) return false;
    bool none = !ctrl && !shift && !alt;
    // 탭
    if (ctrl && !shift && !alt && vk == 'T') { p.NewTab(p.Path()); return true; }
    if (ctrl && shift && !alt && vk == 'T') { if (!p.ReopenClosedTab()) Toast(L"21A9", L"다시 열 탭이 없음"); return true; }
    if (ctrl && !alt && vk == 'W') { p.CloseTab(p.ActiveIndex()); return true; }
    if (ctrl && vk == VK_TAB) { int n = p.TabCount(); p.ActivateTab((p.ActiveIndex() + (shift ? n - 1 : 1)) % n); return true; }
    if (ctrl && !shift && !alt && vk >= '1' && vk <= '9') { int i = vk == '9' ? p.TabCount() - 1 : (int)(vk - '1'); if (i < p.TabCount()) p.ActivateTab(i); return true; }
    // 창 전환
    if (none && vk == VK_TAB) { SwitchPane(); return true; }
    // 이동
    if ((alt && vk == VK_LEFT) || vk == VK_BROWSER_BACK || (none && vk == VK_BACK)) { p.Back(); return true; }
    if ((alt && vk == VK_RIGHT) || vk == VK_BROWSER_FORWARD) { p.Forward(); return true; }
    if (alt && vk == VK_UP) { p.Up(); return true; }
    if ((ctrl && vk == 'L') || (alt && vk == 'D') || (none && vk == VK_F4)) { p.Address().BeginEdit(); return true; }
    if ((none && vk == VK_F5) || (ctrl && vk == 'R')) { p.Refresh(true); return true; }
    // 미리보기 (Space로 열고 닫기, Esc로 닫기), 미리보기 중 Shift는 퀵메뉴(ListShiftTap)
    if (none && vk == VK_SPACE) { ToggleQuickView(); return true; }
    if (none && vk == VK_ESCAPE && qv_ && qv_->IsOpen()) { qv_->Close(); return true; }
    // 빠른 거르기
    if ((ctrl && !shift && !alt && vk == 'F') || (none && vk == VK_F3)) { if (!IsDrivesPath(p.Path())) p.Address().BeginFilter(); return true; }
    if (none && vk == VK_ESCAPE && !p.Filter().empty()) { p.SetFilter(L""); Toast(L"1F50D", L"거르기를 그만둠"); return true; }
    if (ctrl && vk == VK_RETURN) { for (int i : L.TargetIndexes()) ListOpenNewTab(l, i); return true; }
    // 되돌리기·즐겨찾기
    if (ctrl && !shift && !alt && vk == 'Z') { Undo(); return true; }
    if (ctrl && !shift && !alt && vk == 'D') {
        if (!IsDrivesPath(p.Path())) ToggleFavorite(p.Path());
        else { auto v = L.TargetIndexes(); if (!v.empty()) ToggleFavorite(L.FullPath(v.front())); }
        return true;
    }
    // 파일 작업
    if (none && vk == VK_F2) { auto v = L.TargetIndexes(); if (!v.empty()) L.BeginRename(v.front()); return true; }
    if (vk == VK_DELETE && !ctrl && !alt) { DeleteSelected(shift); return true; }
    if (ctrl && !shift && vk == 'C') { ClipboardPut(false); return true; }
    if (ctrl && !shift && vk == 'X') { ClipboardPut(true); return true; }
    if (ctrl && !shift && vk == 'V') { Paste(); return true; }
    if (ctrl && shift && vk == 'C') { CopyPaths(); return true; }
    if (ctrl && !shift && vk == 'A') { L.SelectAll(true); return true; }
    if (ctrl && shift && vk == 'N') { NewFolder(); return true; }
    if (none && vk == VK_F7) { CopyMoveToOther(false); return true; }
    if (ctrl && shift && vk == VK_F7) { CopyMoveToFolder(false); return true; }
    if (ctrl && shift && vk == VK_F8) { CopyMoveToFolder(true); return true; }
    if (none && vk == VK_F8) { CopyMoveToOther(true); return true; }
    if (alt && vk == VK_RETURN) {
        std::vector<std::wstring> v;
        for (int i : L.TargetIndexes()) v.push_back(L.FullPath(i));
        if (!v.empty()) shell::ShowProperties(hwnd_, v);
        return true;
    }
    // 보기
    if (ctrl && !shift && vk == 'H') { ToggleHidden(); return true; }
    if (ctrl && !shift && !alt && vk == VK_OEM_COMMA) { ShowSettings(); return true; }
    // 글자 크기: Ctrl + + / − / 0 (숫자판도) · Ctrl+휠
    if (ctrl && !alt && (vk == VK_OEM_PLUS || vk == VK_ADD)) { StepZoom(1); return true; }
    if (ctrl && !alt && (vk == VK_OEM_MINUS || vk == VK_SUBTRACT)) { StepZoom(-1); return true; }
    if (ctrl && !shift && !alt && (vk == '0' || vk == VK_NUMPAD0)) { StepZoom(0); return true; }
    if (ctrl && shift && vk == '5') { SetView(0); return true; }
    if (ctrl && shift && vk == '6') { SetView(1); return true; }
    if (alt && vk == VK_F2) { ToggleDual(); return true; }
    if (ctrl && shift && vk == 'I') { L.InvertSelection(); return true; }
    return false;
}

void MainWindow::ListContextMenu(FileList* l, POINT pt, bool onItem, bool extended) {
    Pane& p = *PaneOf(l);
    TabState* t = p.Active();
    if (!t) return;
    if (onItem) {
        // 메뉴가 떠 있는 동안 목록이 다시 읽혀도 엉뚱한 항목에 실행되지 않도록 경로를 먼저 잡아 둠
        auto idx = l->SelectedIndexes();
        if (idx.empty()) return;
        std::vector<std::wstring> paths;
        for (int i : idx) paths.push_back(l->FullPath(i));
        bool firstIsDir = t->items[idx[0]].isDir();
        bool singleFolder = idx.size() == 1 && firstIsDir;
        std::wstring first = paths[0];
        bool inPC = IsDrivesPath(t->path);
        bool anyDrive = false;
        for (int i : idx) if (t->items[i].isDrive && !t->items[i].place) anyDrive = true;
        std::wstring fav = singleFolder ? (Cfg().IsFavorite(first) ? L"⭐ 즐겨찾기에서 빼기" : L"⭐ 즐겨찾기에 추가") : L"";
        bool quick = false;
        if (!inPC) {
            bool zipApp = !qm::FeatherZipExe().empty();  // 깃털집이 있으면 어떤 파일이든 압축 작업이 있음
            for (auto& f : paths) if (zipApp || qm::IsImage(f) || qm::IsPdf(f) || qm::IsZip(f)) { quick = true; break; }
        }
        shell::Ctx r = shell::ItemMenu(l->hwnd(), paths, pt, extended, singleFolder, fav, quick);
        // 내 PC에서는 드라이브·자주 쓰는 폴더 자체를 지우거나 옮기지 않음 ('삭제'는 즐겨찾기에서 빼기로)
        if (inPC) {
            if (r == shell::Ctx::Delete) { RemoveFavorites(paths); return; }
            if (r == shell::Ctx::Cut || r == shell::Ctx::Rename || r == shell::Ctx::MoveTo ||
                (anyDrive && (r == shell::Ctx::Copy || r == shell::Ctx::CopyTo))) { MessageBeep(MB_ICONWARNING); return; }
        }
        switch (r) {
        case shell::Ctx::Favorite: ToggleFavorite(first); break;
        case shell::Ctx::QuickMenu: ShowQuickMenu(pt, paths); break;
        case shell::Ctx::Open: OpenPath(p, first, firstIsDir, false); break;
        case shell::Ctx::OpenNewTab: OpenPath(p, first, firstIsDir, true); break;
        case shell::Ctx::Rename: if (p.ShowsPath(util::Parent(first))) l->BeginRenameName(util::FileName(first)); break;
        case shell::Ctx::Delete: DeletePaths(paths, GetKeyState(VK_SHIFT) < 0); break;
        case shell::Ctx::Cut: ClipboardPut(true, paths); break;
        case shell::Ctx::Copy: ClipboardPut(false, paths); break;
        case shell::Ctx::CopyTo: CopyMoveToFolder(false, paths); break;
        case shell::Ctx::MoveTo: CopyMoveToFolder(true, paths); break;
        default: break;
        }
    } else if (!IsDrivesPath(t->path)) {
        std::wstring fav = Cfg().IsFavorite(t->path) ? L"⭐ 이 폴더를 즐겨찾기에서 빼기" : L"⭐ 이 폴더를 즐겨찾기에 추가";
        shell::Ctx r = shell::BackgroundMenu(l->hwnd(), t->path, pt, extended, fav);
        if (r == shell::Ctx::Paste) Paste();
        else if (r == shell::Ctx::NewFolder) NewFolder();
        else if (r == shell::Ctx::Favorite) ToggleFavorite(t->path);
    }
}

void MainWindow::ListRename(FileList* l, const std::wstring& from, const std::wstring& newNameRaw) {
    Pane& p = *PaneOf(l);
    std::wstring dir = util::Parent(from), oldName = util::FileName(from);
    // 잘못된 이름이면 친 글자를 그대로 둔 채 다시 고치게 함
    auto reopen = [&]() { if (p.ShowsPath(dir)) l->BeginRenameName(oldName, newNameRaw); };
    std::wstring newName = util::Trim(newNameRaw);
    if (newName == oldName) return;   // 끝 공백만 바뀐 경우 등 실제로 바뀐 것이 없음
    std::wstring why = util::ValidateName(newName);
    if (!why.empty()) { ui::Info(hwnd_, L"이름을 바꿀 수 없음", why, true, L"270F"); reopen(); return; }
    std::wstring to = util::Join(dir, newName);
    DWORD fa = GetFileAttributesW(util::LongPath(from).c_str());
    if (fa == INVALID_FILE_ATTRIBUTES) { ui::Info(hwnd_, L"이름을 바꾸지 못함", L"'" + oldName + L"'을(를) 찾을 수 없음. 다른 곳에서 옮기거나 지웠을 수 있음.", true); return; }
    bool caseOnly = CompareStringOrdinal(from.c_str(), -1, to.c_str(), -1, TRUE) == CSTR_EQUAL;
    if (!caseOnly && GetFileAttributesW(util::LongPath(to).c_str()) != INVALID_FILE_ATTRIBUTES) {
        ui::Info(hwnd_, L"같은 이름이 이미 있음", L"'" + newName + L"'은(는) 이 폴더에 이미 있음. 다른 이름을 입력하면 됨.", true, L"1F4D1");
        reopen();
        return;
    }
    // 확장자를 바꾸면 알림 (파일이 열리지 않을 수 있음)
    bool isDir = (fa & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (!isDir && !util::Extension(oldName).empty() && util::Lower(util::Extension(oldName)) != util::Lower(util::Extension(newName))) {
        if (!ui::Confirm(hwnd_, L"확장자를 바꿀까요?", L"확장자를 바꾸면 파일이 제대로 열리지 않을 수 있음.\n" + oldName + L" → " + newName, L"바꾸기", false, L"270F")) {
            reopen();
            return;
        }
    }
    ReleasePreviewOf({from});
    if (!MoveFileExW(util::LongPath(from).c_str(), util::LongPath(to).c_str(), 0)) {
        ui::Info(hwnd_, L"이름을 바꾸지 못함", util::ErrorText(GetLastError()), true);
        return;
    }
    if (p.ShowsPath(dir)) p.SelectNamesAfterReload({newName}, newName);
    if (Cfg().IsFavorite(from)) { ToggleFavorite(from); ToggleFavorite(to); }   // 즐겨찾기 폴더 이름도 따라감
    // 방금 만든 새 폴더의 이름을 정한 것이면 '새 폴더 만들기' 하나로 되돌림 (Ctrl+Z 한 번에 폴더째 없앰)
    if (!undo_.empty() && undo_.back().kind == UndoAction::Kind::NewFolder && util::PathEquals(undo_.back().items[0].first, from)) {
        undo_.back().items[0].first = to;
        return;
    }
    UndoAction a;
    a.kind = UndoAction::Kind::Rename;
    a.items.push_back({from, to});
    PushUndo(std::move(a));
    Toast(L"270F", L"이름을 '" + newName + L"'(으)로 바꿈", true);
}

void MainWindow::ListDrop(FileList* l, const std::vector<std::wstring>& files, const std::wstring& targetDir, DWORD effect) {
    PaneActivated(PaneOf(l));
    if (effect == DROPEFFECT_LINK) { MakeShortcuts(files, targetDir); return; }
    bool move = effect == DROPEFFECT_MOVE;
    if (move && Cfg().confirmMove) {
        std::wstring body = std::to_wstring(files.size()) + L"개 항목을\n" + targetDir + L"\n(으)로 옮김.";
        if (!ui::Confirm(hwnd_, L"옮길까요?", body, L"옮기기", false, L"1F69A")) return;
    }
    StartJob(move ? ops::Kind::Move : ops::Kind::Copy, files, targetDir);
}

// ── 명령 ──
void MainWindow::StartJob(ops::Kind kind, std::vector<std::wstring> sources, const std::wstring& dest, bool fromCut, bool recordUndo,
                          std::function<void()> after) {
    if (sources.empty()) return;
    ops::Request req;
    req.kind = kind;
    req.sources = std::move(sources);
    req.destDir = dest;
    std::wstring why = ops::Precheck(req);
    if (!why.empty()) { ui::Info(hwnd_, L"작업을 시작할 수 없음", why, true); return; }
    if (kind != ops::Kind::Copy) ReleasePreviewOf(req.sources);
    std::vector<std::wstring> pasted = fromCut ? req.sources : std::vector<std::wstring>{};
    ops_.Start(std::move(req), [this, fromCut, pasted, recordUndo, after](const ops::Result& r, const ops::Request& q) {
        if (after) after();
        // 되돌리기 기록 (새로 생긴 것·휴지통으로 간 것만)
        bool undoable = false;
        if (recordUndo && r.fatal.empty()) {
            UndoAction a;
            a.when = r.started;
            if ((q.kind == ops::Kind::Copy || q.kind == ops::Kind::Move) && !r.created.empty()) {
                a.kind = q.kind == ops::Kind::Copy ? UndoAction::Kind::Copy : UndoAction::Kind::Move;
                a.items = r.created;
            } else if (q.kind == ops::Kind::Recycle && r.itemsDone > 0) {
                a.kind = UndoAction::Kind::Recycle;
                for (auto& s : q.sources)
                    if (GetFileAttributesW(util::LongPath(s).c_str()) == INVALID_FILE_ATTRIBUTES) a.items.push_back({util::Normalize(s), L""});
            }
            if (!a.items.empty()) { PushUndo(std::move(a)); undoable = true; }
        }
        if ((q.kind == ops::Kind::Copy || q.kind == ops::Kind::Move) && !q.destDir.empty()) {
            std::vector<std::wstring> names;
            for (auto& tp : r.topLevelTargets) if (util::PathEquals(util::Parent(tp), q.destDir)) names.push_back(util::FileName(tp));
            for (auto& p : panes_) if (p->ShowsPath(q.destDir)) p->SelectNamesAfterReload(names, names.empty() ? L"" : names.front());
        }
        for (auto& p : panes_) if (q.destDir.empty() || !p->ShowsPath(q.destDir)) p->Refresh(true);
        if (fromCut && r.failures.empty() && !r.aborted && r.itemsDone > 0) shell::ClearClipboardIfCut(pasted);
        // 끝났다는 알림 (빠른 작업은 진행 창 없이 끝나므로 결과를 꼭 보여 줌)
        if (r.fatal.empty()) {
            std::wstring n = std::to_wstring(r.itemsDone) + L"개 항목을 ";
            std::wstring t;
            const wchar_t* e = L"2705";
            switch (q.kind) {
            case ops::Kind::Copy: t = n + L"복사함"; break;
            case ops::Kind::Move: t = n + L"옮김"; e = L"1F69A"; break;
            case ops::Kind::Recycle: t = n + L"휴지통으로 보냄"; e = L"1F5D1"; break;
            case ops::Kind::Delete: t = n + L"영구 삭제함"; e = L"1F5D1"; break;
            }
            if (r.aborted) { t = L"작업을 멈춤 · 처리한 " + std::to_wstring(r.itemsDone) + L"개는 그대로 둠"; e = L"26D4"; }
            if (r.skipped) t += L" · 건너뜀 " + std::to_wstring(r.skipped) + L"개";
            if (!r.failures.empty()) t += L" · 못 한 것 " + std::to_wstring(r.failures.size()) + L"개";
            Toast(e, t, undoable);
        }
        Invalidate();
    });
    Invalidate();
}

void MainWindow::CopyMoveToOther(bool move) {
    if (!Cfg().dual) { ui::Info(hwnd_, L"두 창 보기에서 쓸 수 있음", L"Alt+F2로 두 창 보기를 켠 뒤 다시 하면 됨.", false, L"1FA9F"); return; }
    Pane& src = Active();
    std::wstring dest = Other().Path();
    if (IsDrivesPath(dest) || IsDrivesPath(src.Path())) { MessageBeep(MB_ICONWARNING); return; }
    auto paths = SelectedPaths(src);
    if (paths.empty()) return;
    if (util::PathEquals(dest, src.Path())) {
        if (move) { ui::Info(hwnd_, L"두 창이 같은 폴더를 보고 있음", L"반대편 창에서 옮길 폴더를 연 뒤 다시 하면 됨.", false, L"1FA9F"); return; }
    }
    if (move) {
        std::wstring body = std::to_wstring(paths.size()) + L"개 항목을\n" + dest + L"\n(으)로 옮김.";
        if (!ui::Confirm(hwnd_, L"반대편 창으로 옮길까요?", body, L"옮기기", false, L"1F69A")) return;
    }
    StartJob(move ? ops::Kind::Move : ops::Kind::Copy, paths, dest);
}

void MainWindow::CopyMoveToFolder(bool move, std::vector<std::wstring> paths) {
    Pane& src = Active();
    if (paths.empty()) {
        if (IsDrivesPath(src.Path())) return;
        paths = SelectedPaths(src);
    }
    if (paths.empty()) return;
    std::wstring initial = Cfg().dual && !IsDrivesPath(Other().Path()) ? Other().Path() : util::Parent(paths[0]);
    std::wstring dest = shell::PickFolder(hwnd_, move ? L"옮길 폴더 고르기" : L"복사할 폴더 고르기", initial);
    if (dest.empty()) return;
    StartJob(move ? ops::Kind::Move : ops::Kind::Copy, paths, dest);
}

void MainWindow::DeleteSelected(bool permanent) {
    Pane& p = Active();
    TabState* t = p.Active();
    if (!t) return;
    // 내 PC: 드라이브·폴더는 지우지 않고, 즐겨찾기만 목록에서 뺌
    if (IsDrivesPath(t->path)) { RemoveFavorites(SelectedPaths(p)); return; }
    // 선택한 것이 없으면 아무것도 지우지 않음 (포커스만 있는 항목은 지우지 않음)
    // 지운 뒤에는 같은 자리(다음 항목)에 포커스가 남음
    DeletePaths(SelectedPaths(p), permanent);
}

void MainWindow::DeletePaths(const std::vector<std::wstring>& paths, bool permanent) {
    if (paths.empty()) return;
    bool important = false;
    for (auto& f : paths) {
        DWORD a = GetFileAttributesW(util::LongPath(f).c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_HIDDEN))) important = true;
    }
    std::wstring what = paths.size() == 1 ? (L"'" + util::FileName(paths[0]) + L"'") : (std::to_wstring(paths.size()) + L"개 항목");
    ops::Kind kind = ops::Kind::Recycle;
    if (permanent) {
        if (!ui::Confirm(hwnd_, L"영구 삭제할까요?", what + L"을(를) 휴지통을 거치지 않고 지움.\n지운 뒤에는 되살릴 수 없음.", L"영구 삭제", true, L"1F5D1")) return;
        kind = ops::Kind::Delete;
    } else {
        std::wstring warn = ops::RecycleWarning(paths);
        if (!warn.empty()) {
            if (!ui::Confirm(hwnd_, L"휴지통으로 보낼 수 없는 위치", warn + L"\n\n" + what + L"을(를) 영구 삭제할까요?", L"영구 삭제", true, L"1F5D1")) return;
            kind = ops::Kind::Delete;
        } else if (important) {
            if (!ui::Confirm(hwnd_, L"중요한 속성이 있는 항목",
                             what + L"에 읽기 전용·시스템·숨김 속성이 있는 항목이 들어 있음.\n중요한 파일일 수 있음. 휴지통으로 보낼까요?",
                             L"휴지통으로 보내기", true, L"1F5D1"))
                return;
        }
    }
    StartJob(kind, paths, L"");
}

void MainWindow::NewFolder() {
    Pane& p = Active();
    if (IsDrivesPath(p.Path())) return;
    std::wstring name = L"새 폴더";
    if (GetFileAttributesW(util::LongPath(util::Join(p.Path(), name)).c_str()) != INVALID_FILE_ATTRIBUTES)
        name = util::UniqueName(p.Path(), name, true);
    if (!CreateDirectoryW(util::LongPath(util::Join(p.Path(), name)).c_str(), nullptr)) {
        ui::Info(hwnd_, L"새 폴더를 만들지 못함", util::ErrorText(GetLastError()), true, L"1F4C1");
        return;
    }
    p.pendingRename = name;
    p.SelectNamesAfterReload({name}, name);
    UndoAction a;
    a.kind = UndoAction::Kind::NewFolder;
    a.items.push_back({util::Join(p.Path(), name), L""});
    PushUndo(std::move(a));
}

void MainWindow::ClipboardPut(bool cut, std::vector<std::wstring> paths) {
    Pane& p = Active();
    if (paths.empty()) {
        if (IsDrivesPath(p.Path())) return; // 드라이브 자체는 복사·잘라내기 대상이 아님
        paths = SelectedPaths(p);
    }
    if (paths.empty()) return;
    if (shell::SetClipboardFiles(hwnd_, paths, cut))
        Toast(cut ? L"2702" : L"1F4CB", std::to_wstring(paths.size()) + (cut ? L"개 항목을 잘라 둠 · Ctrl+V로 옮기기" : L"개 항목을 복사해 둠 · Ctrl+V로 붙여넣기"));
}

void MainWindow::Paste() {
    Pane& p = Active();
    if (IsDrivesPath(p.Path())) return;
    std::vector<std::wstring> files;
    bool move = false;
    if (shell::ClipboardFiles(files, move)) StartJob(move ? ops::Kind::Move : ops::Kind::Copy, files, p.Path(), move);
    else shell::InvokeFolderVerb(hwnd_, p.Path(), "paste"); // 파일이 아닌 내용은 윈도에 맡김
}

void MainWindow::CopyPaths() {
    std::vector<std::wstring> paths;
    for (int i : Active().List().TargetIndexes()) paths.push_back(Active().List().FullPath(i));
    if (paths.empty()) return;
    std::wstring s;
    for (size_t i = 0; i < paths.size(); ++i) { if (i) s += L"\r\n"; s += paths[i]; }
    if (SetClipboardText(hwnd_, s)) Toast(L"1F4CB", paths.size() == 1 ? L"경로를 복사함" : std::to_wstring(paths.size()) + L"개 경로를 복사함");
}

void MainWindow::ToggleHidden() {
    Cfg().showHidden = !Cfg().showHidden;
    for (auto& p : panes_) p->Refresh(true);
}

void MainWindow::SetView(int mode) {
    TabState* t = Active().Active();
    if (!t || t->viewMode == mode) return;
    t->viewMode = mode;
    t->top = 0;
    Active().List().OnItemsChanged();
    Invalidate();
}

void MainWindow::ToggleDual() {
    Cfg().dual = !Cfg().dual;
    LayoutChildren();
    SetActive(active_);
    SetFocus(Active().List().hwnd());
}

void MainWindow::SwitchPane() {
    if (!Cfg().dual) return;
    SetActive(1 - active_);
    SetFocus(Active().List().hwnd());
}

void MainWindow::MakeShortcuts(const std::vector<std::wstring>& files, const std::wstring& dir) {
    std::vector<ops::Failure> fails;
    for (auto& f : files) {
        Com<IShellLinkW> sl;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, sl.PutVoid()))) continue;
        sl->SetPath(f.c_str());
        sl->SetWorkingDirectory(util::Parent(f).c_str());
        Com<IPersistFile> pf;
        if (FAILED(sl.As(pf))) continue;
        std::wstring base = util::IsDriveRoot(f) ? DisplayName(f) : util::FileName(f);
        for (auto& ch : base) if (wcschr(L"\\/:*?\"<>|", ch)) ch = L' ';
        std::wstring name = util::Trim(base) + L" - 바로 가기.lnk";
        if (GetFileAttributesW(util::LongPath(util::Join(dir, name)).c_str()) != INVALID_FILE_ATTRIBUTES) name = util::UniqueName(dir, name, false);
        HRESULT hr = pf->Save(util::Join(dir, name).c_str(), TRUE);
        if (FAILED(hr)) fails.push_back({f, L"바로 가기를 만들지 못함 — " + util::ErrorText(HRESULT_CODE(hr))});
    }
    if (!fails.empty()) ui::ShowFailures(hwnd_, L"일부 바로 가기를 만들지 못함", fails);
    else if (!files.empty()) Toast(L"1F517", std::to_wstring(files.size()) + L"개 바로 가기를 만듦");
}

void MainWindow::Toast(const wchar_t* emoji, const std::wstring& text, bool undoable, UINT ms) {
    toastEmoji_ = emoji;
    toastText_ = undoable ? text + L" · 눌러서 되돌리기" : text;
    toastUndo_ = undoable;
    toastMs_ = ms;
    toastAt_ = GetTickCount64();
    SetTimer(hwnd_, 78, ms + 100, nullptr);
    Invalidate();
}

void MainWindow::ShowNewFeatureTip() {
    if (Cfg().tipVersion >= 4 || shotMode_) return;
    // 처음 설치: 미리보기 안내 / 업데이트: 새로 생긴 글자 크기·글꼴
    if (Cfg().fresh) Toast(L"2728", L"Space 미리보기 · Shift 퀵메뉴 · Ctrl+휠 글자 크기", false, 12000);
    else Toast(L"1F453", L"글자 크기·글꼴을 바꿀 수 있음 · Ctrl+휠 또는 보기 ▾", false, 12000);
    Cfg().tipVersion = 4;
    Cfg().Save();
}

D2D1_RECT_F MainWindow::StatusBtnRect(int i) const {
    float W = ClientW(), H = ClientH();
    float x = i < 4 ? 38 + i * 30.f : W - 8 - (6 - i) * 30.f;
    return D2D1::RectF(x, H - StatusH() + 3, x + 28, H - 3);
}

std::wstring MainWindow::StatusBtnHint(int i) {
    TabState* t = Active().Active();
    bool pc = !t || IsDrivesPath(t->path);
    switch (i) {
    case 0: return qv_ && qv_->IsOpen() ? L"미리보기 닫기 · Space" : L"미리보기 · Space (방향키로 다음 파일)";
    case 1: return L"퀵메뉴: PDF·그림·압축 바로 작업 · 미리보기 중 Shift";
    case 2: return undo_.empty() ? L"되돌릴 작업 없음 · Ctrl+Z" : L"되돌리기: " + undo_.back().Label() + L" · Ctrl+Z";
    case 3:
        if (pc) return L"즐겨찾기는 폴더를 연 뒤 추가 · 내 PC에서 Delete로 빼기";
        return Cfg().IsFavorite(t->path) ? L"즐겨찾기에서 빼기 · Ctrl+D" : L"이 폴더를 즐겨찾기에 추가 (내 PC 맨 위) · Ctrl+D";
    case 4: return L"자세히 · Ctrl+Shift+6";
    case 5: return L"여러 열 목록 · Ctrl+Shift+5";
    }
    return L"";
}

// ── 명령 줄 (탐색기형) ──
std::wstring MainWindow::CommandHint(int cmd) {
    switch (cmd) {
    case kCmdNewFolder: return L"새 폴더 만들기 · Ctrl+Shift+N";
    case kCmdCut: return L"잘라내기 · Ctrl+X";
    case kCmdCopy: return L"복사 · Ctrl+C";
    case kCmdPaste: return L"붙여넣기 · Ctrl+V";
    case kCmdRename: return L"이름 바꾸기 · F2";
    case kCmdDelete: return L"휴지통으로 · Delete (Shift+Delete는 영구 삭제)";
    case kCmdSort: return L"정렬 기준 바꾸기 (열 머리글을 눌러도 됨)";
    case kCmdView: return L"보기 방식 · 숨김 파일 · 두 창 보기 · 화면 배치";
    case kCmdUndo: return undo_.empty() ? L"되돌릴 작업 없음 · Ctrl+Z" : L"되돌리기: " + undo_.back().Label() + L" · Ctrl+Z";
    case kCmdQuick: return L"퀵메뉴: PDF·그림·압축 바로 작업 · 미리보기 중 Shift";
    case kCmdMore: return L"더 보기: 새 탭·폴더로 복사·즐겨찾기·설정";
    case kCmdPreview: return qv_ && qv_->IsOpen() ? L"미리보기 닫기 · Space" : L"미리보기 · Space (방향키로 다음 파일)";
    case kCmdSettings: return L"설정: Win+E 연결 · 화면 배치 · 테마 · Ctrl+,";
    }
    return L"";
}

void MainWindow::PaneCommandHint(Pane*, int cmd) {
    std::wstring h = cmd == kCmdNone ? L"" : CommandHint(cmd);
    if (h != cmdHint_) { cmdHint_ = h; Invalidate(); }
}

void MainWindow::PaneCommandState(Pane* p, int cmd, bool& enabled, bool& on) {
    TabState* t = p->Active();
    bool pc = !t || IsDrivesPath(t->path);
    enabled = true;
    on = false;
    switch (cmd) {
    case kCmdNewFolder: enabled = !pc; break;
    case kCmdCut: case kCmdCopy: case kCmdRename: case kCmdDelete: enabled = !pc && p->List().SelectedCount() > 0; break;
    case kCmdPaste: enabled = !pc && CountClipboardFormats() > 0; break;
    case kCmdSort: enabled = !pc; break;
    case kCmdUndo: enabled = !undo_.empty(); break;
    case kCmdQuick: enabled = !pc && !p->List().TargetIndexes().empty(); break;
    case kCmdPreview:
        on = qv_ && qv_->IsOpen() && p == &Active();
        enabled = on || (t && t->focus >= 0 && t->focus < (int)t->items.size());
        break;
    default: break;
    }
}

void MainWindow::PaneCommand(Pane* p, int cmd, POINT anchor) {
    PaneActivated(p);
    FileList& L = p->List();
    switch (cmd) {
    case kCmdNewFolder: NewFolder(); break;
    case kCmdCut: ClipboardPut(true); break;
    case kCmdCopy: ClipboardPut(false); break;
    case kCmdPaste: Paste(); break;
    case kCmdRename: { auto v = L.SelectedIndexes(); if (!v.empty()) L.BeginRename(v.front()); break; }
    case kCmdDelete: DeleteSelected(false); break;
    case kCmdSort: ShowSortMenu(anchor); break;
    case kCmdView: ShowViewMenu(anchor); break;
    case kCmdUndo: Undo(); break;
    case kCmdQuick: ShowQuickMenu(anchor, {}, false); break;
    case kCmdMore: ShowAppMenu(anchor, false); break;
    case kCmdPreview: ToggleQuickView(); break;
    case kCmdSettings: ShowSettings(); break;
    default: break;
    }
    if (!L.Renaming()) SetFocus(L.hwnd());
    BarsChanged();
}

void MainWindow::ShowSortMenu(POINT pt) {
    TabState* t = Active().Active();
    if (!t) return;
    std::vector<ui::MenuItem> v;
    auto radio = [&](int id, const wchar_t* text, bool on) {
        ui::MenuItem m; m.id = id; m.text = text; m.kind = ui::ItemKind::Radio; m.checked = on; v.push_back(m);
    };
    v.push_back(ui::MenuItem::Head(L"정렬 기준"));
    const wchar_t* keys[] = {L"이름", L"확장자", L"크기", L"수정한 날짜", L"속성"};
    for (int k = 0; k < 5; ++k) radio(1 + k, keys[k], t->sortKey == k);
    v.push_back(ui::MenuItem::Sep());
    radio(10, L"오름차순 (가 → 하, 작은 것부터)", !t->sortDesc);
    radio(11, L"내림차순 (하 → 가, 큰 것·새것부터)", t->sortDesc);
    v.push_back(ui::MenuItem::Sep());
    v.push_back(ui::MenuItem::Head(L"폴더·파일 순서"));
    radio(21, L"폴더 먼저", Cfg().folderOrder == 0);
    radio(22, L"파일 먼저", Cfg().folderOrder == 1);
    radio(23, L"섞어서 (정렬 기준만으로)", Cfg().folderOrder == 2);
    int cmd = ui::PopupMenu(hwnd_, pt, v);
    if (cmd >= 1 && cmd <= 5) Active().List().SetSort(cmd - 1, cmd - 1 == 2 || cmd - 1 == 3);   // 크기·날짜는 큰 것·새것부터
    else if (cmd == 10 || cmd == 11) Active().List().SetSort(t->sortKey, cmd == 11);
    else if (cmd >= 21 && cmd <= 23) SetFolderOrder(cmd - 21);
}

void MainWindow::SetFolderOrder(int order) {
    order = std::max(0, std::min(2, order));
    if (Cfg().folderOrder == order) return;
    Cfg().folderOrder = order;
    for (auto& p : panes_) {
        for (int i = 0; i < p->TabCount(); ++i) {
            TabState* t = p->TabAt(i);
            if (!t || IsDrivesPath(t->path) || i == p->ActiveIndex()) continue;
            // 안 보이는 탭은 줄만 다시 세움 (고른 항목은 이름으로 따라감)
            std::wstring focusName = t->focus >= 0 && t->focus < (int)t->items.size() ? t->items[t->focus].name : L"";
            SortEntries(t->items, t->sortKey, t->sortDesc, order);
            if (!t->filter.empty()) SortEntries(t->all, t->sortKey, t->sortDesc, order);
            for (int k = 0; k < (int)t->items.size(); ++k)
                if (t->items[k].name == focusName) { t->focus = k; break; }
        }
        if (TabState* a = p->Active()) p->List().SetSort(a->sortKey, a->sortDesc);   // 보이는 탭은 고른 항목을 따라감
    }
    SaveState();
    const wchar_t* names[] = {L"폴더 먼저", L"파일 먼저", L"폴더·파일 섞어서"};
    Toast(L"1F4C2", std::wstring(L"정렬: ") + names[order]);
}

void MainWindow::ShowViewMenu(POINT pt) {
    int cmd = ui::PopupMenu(hwnd_, pt, ViewMenuItems());
    if (cmd == 63) { ShowFontMenu(hwnd_, pt); return; }
    RunAppMenuCommand(cmd);
}

std::vector<ui::MenuItem> MainWindow::ViewMenuItems() {
    TabState* t = Active().Active();
    std::vector<ui::MenuItem> v;
    auto radio = [&](int id, const wchar_t* text, bool on, const wchar_t* hint = L"") {
        ui::MenuItem m; m.id = id; m.text = text; m.hint = hint; m.kind = ui::ItemKind::Radio; m.checked = on; v.push_back(m);
    };
    auto toggle = [&](int id, const wchar_t* emoji, const wchar_t* text, bool on, const wchar_t* hint = L"") {
        ui::MenuItem m; m.id = id; m.emoji = emoji; m.text = text; m.hint = hint; m.kind = ui::ItemKind::Toggle; m.checked = on; v.push_back(m);
    };
    v.push_back(ui::MenuItem::Head(L"보기"));
    radio(11, L"자세히", t && t->viewMode == 1, L"Ctrl+Shift+6");
    radio(10, L"여러 열 목록", t && t->viewMode == 0, L"Ctrl+Shift+5");
    v.push_back(ui::MenuItem::Sep());
    toggle(12, L"1F440", L"숨김 파일 보기", Cfg().showHidden, L"Ctrl+H");
    toggle(13, L"1FA9F", L"두 창 보기", Cfg().dual, L"Alt+F2");
    toggle(14, L"1F5C2", L"탐색 창", Explorer() && Cfg().showNav);
    v.push_back(ui::MenuItem::Sep());
    v.push_back(ui::MenuItem::Head(L"화면 배치"));
    radio(15, L"탐색기형 (탐색 창·검색·명령 줄)", Explorer());
    radio(16, L"간결형 (목록을 가장 넓게)", !Explorer());
    v.push_back(ui::MenuItem::Sep());
    v.push_back(ui::MenuItem::Head(L"글자 · 지금 " + std::to_wstring(Cfg().zoom) + L"%"));
    {
        ui::MenuItem m; m.id = 60; m.emoji = L"1F453"; m.text = L"글자 크게"; m.hint = L"Ctrl++ · Ctrl+휠"; m.disabled = Cfg().zoom >= kZoomLevels[kZoomLevelCount - 1]; v.push_back(m);
        m = {}; m.id = 61; m.text = L"글자 작게"; m.hint = L"Ctrl+−"; m.disabled = Cfg().zoom <= kZoomLevels[0]; v.push_back(m);
        if (Cfg().zoom != 100) { m = {}; m.id = 62; m.emoji = L"21A9"; m.text = L"보통 크기로 (100%)"; m.hint = L"Ctrl+0"; v.push_back(m); }
        m = {}; m.id = 63; m.emoji = L"1F58B"; m.text = L"글꼴 바꾸기 · " + gfx::FontLabel(Cfg().font); v.push_back(m);
    }
    return v;
}

// ── 탐색 창 ──
std::wstring MainWindow::NavCurrentPath() { return Active().Path(); }

void MainWindow::NavOpen(const std::wstring& path, int how) {
    if (how == 2 && Cfg().dual) {
        Other().Navigate(path);
        SetActive(Other().Id());
    } else if (how == 1) Active().NewTab(path);
    else Active().Navigate(path);
    SetFocus(Active().List().hwnd());
    BarsChanged();
}

void MainWindow::NavDrop(const std::vector<std::wstring>& files, const std::wstring& target, DWORD effect) {
    ListDrop(&Active().List(), files, target, effect);
}

void MainWindow::NavResized() { LayoutChildren(); }

void MainWindow::NavMenu(const std::wstring& path, bool favorite, POINT pt) {
    bool pc = IsDrivesPath(path), root = !pc && util::IsDriveRoot(path);
    std::vector<ui::MenuItem> v;
    auto item = [&](int id, const wchar_t* emoji, const std::wstring& text, const wchar_t* hint = L"") {
        ui::MenuItem m; m.id = id; m.emoji = emoji; m.text = text; m.hint = hint; v.push_back(m);
    };
    item(1, L"1F4C2", L"열기");
    item(2, L"1F5C2", L"새 탭에서 열기", L"가운데 단추");
    if (Cfg().dual) item(3, L"1FA9F", L"반대편 창에서 열기");
    if (!pc && !root) {
        v.push_back(ui::MenuItem::Sep());
        item(4, L"2B50", favorite || Cfg().IsFavorite(path) ? L"즐겨찾기에서 빼기" : L"즐겨찾기에 추가");
    }
    if (!pc) item(5, L"2139", L"속성", L"Alt+Enter");
    int cmd = ui::PopupMenu(hwnd_, pt, v);
    switch (cmd) {
    case 1: NavOpen(path, 0); break;
    case 2: NavOpen(path, 1); break;
    case 3: NavOpen(path, 2); break;
    case 4: ToggleFavorite(path); break;
    case 5: shell::ShowProperties(hwnd_, {path}); break;
    default: break;
    }
}

// ── 되돌리기 ──
std::wstring MainWindow::UndoAction::Label() const {
    switch (kind) {
    case Kind::Rename: return L"이름 바꾸기";
    case Kind::NewFolder: return L"새 폴더 만들기";
    case Kind::Copy: return std::to_wstring(items.size()) + L"개 복사";
    case Kind::Move: return std::to_wstring(items.size()) + L"개 옮기기";
    case Kind::Recycle: return std::to_wstring(items.size()) + L"개 휴지통으로 보내기";
    case Kind::Create: return L"새 파일 " + std::to_wstring(items.size()) + L"개 만들기";
    }
    return L"";
}

void MainWindow::PushUndo(UndoAction a) {
    // 알림을 눌러 되돌리는 대상이 바뀌므로 이전 '되돌리기' 알림은 거둠 (알림을 띄우는 곳은 이 뒤에 다시 띄움)
    if (toastUndo_) { toastText_.clear(); toastUndo_ = false; hoverToast_ = false; Invalidate(); }
    undo_.push_back(std::move(a));
    if (undo_.size() > 30) undo_.erase(undo_.begin());
    BarsChanged();
}

void MainWindow::SelectAfterReload(const std::vector<std::wstring>& paths) {
    std::map<std::wstring, std::pair<std::wstring, std::vector<std::wstring>>> byDir;
    for (auto& f : paths) { auto& g = byDir[util::Lower(util::Parent(f))]; g.first = util::Parent(f); g.second.push_back(util::FileName(f)); }
    for (auto& p : panes_)
        for (auto& [k, g] : byDir)
            if (p->ShowsPath(g.first)) { p->SelectNamesAfterReload(g.second, g.second.front()); break; }
}

void MainWindow::Undo() {
    if (undo_.empty()) { Toast(L"21A9", L"되돌릴 작업이 없음"); return; }
    UndoAction a = std::move(undo_.back());
    undo_.pop_back();
    BarsChanged();
    auto exists = [](const std::wstring& p) { return GetFileAttributesW(util::LongPath(p).c_str()) != INVALID_FILE_ATTRIBUTES; };
    switch (a.kind) {
    case UndoAction::Kind::Rename: {
        const std::wstring& from = a.items[0].first;
        const std::wstring& to = a.items[0].second;
        bool caseOnly = CompareStringOrdinal(from.c_str(), -1, to.c_str(), -1, TRUE) == CSTR_EQUAL;
        if (!exists(to)) { ui::Info(hwnd_, L"되돌릴 수 없음", L"'" + util::FileName(to) + L"'을(를) 찾을 수 없음. 그사이 옮기거나 지웠을 수 있음.", true, L"21A9"); return; }
        if (!caseOnly && exists(from)) { ui::Info(hwnd_, L"되돌릴 수 없음", L"'" + util::FileName(from) + L"'이(가) 이미 있어 원래 이름으로 바꿀 수 없음.", true, L"21A9"); return; }
        ReleasePreviewOf({to});
        if (!MoveFileExW(util::LongPath(to).c_str(), util::LongPath(from).c_str(), 0)) {
            ui::Info(hwnd_, L"되돌리지 못함", util::ErrorText(GetLastError()), true, L"21A9");
            return;
        }
        if (Cfg().IsFavorite(to)) { ToggleFavorite(to); ToggleFavorite(from); }
        SelectAfterReload({from});
        Toast(L"21A9", L"이름을 '" + util::FileName(from) + L"'(으)로 되돌림");
        return;
    }
    case UndoAction::Kind::NewFolder: {
        const std::wstring& dir = a.items[0].first;
        if (!exists(dir)) { Toast(L"21A9", L"새 폴더가 이미 없음"); return; }
        // 비어 있을 때만 지움 (그사이 넣은 파일이 사라지지 않도록)
        if (!RemoveDirectoryW(util::LongPath(dir).c_str())) {
            DWORD err = GetLastError();
            if (err == ERROR_DIR_NOT_EMPTY) ui::Info(hwnd_, L"새 폴더를 지우지 않음", L"'" + util::FileName(dir) + L"' 안에 항목이 생겨 그대로 둠.", false, L"21A9");
            else ui::Info(hwnd_, L"되돌리지 못함", util::ErrorText(err), true, L"21A9");
            return;
        }
        Toast(L"21A9", L"'" + util::FileName(dir) + L"' 만들기를 되돌림");
        return;
    }
    case UndoAction::Kind::Copy:
    case UndoAction::Kind::Create: {
        std::vector<std::wstring> targets;
        for (auto& it : a.items) if (exists(it.second)) targets.push_back(it.second);
        if (targets.empty()) { ui::Info(hwnd_, L"되돌릴 항목이 없음", L"복사한 항목이 이미 없음.", false, L"21A9"); return; }
        std::wstring what = targets.size() == 1 ? (L"'" + util::FileName(targets[0]) + L"'") : (std::to_wstring(targets.size()) + L"개 항목");
        bool made = a.kind == UndoAction::Kind::Create;
        std::wstring title = made ? L"새로 만든 것을 지울까요?" : L"복사를 되돌릴까요?";
        std::wstring verb = made ? L"만든 " : L"복사한 ";
        std::wstring warn = ops::RecycleWarning(targets);
        if (!warn.empty()) {
            if (!ui::Confirm(hwnd_, title, verb + what + L"을(를) 지움.\n" + warn + L"\n원본은 그대로 남음.", L"영구 삭제", true, L"21A9")) {
                undo_.push_back(std::move(a));
                return;
            }
            StartJob(ops::Kind::Delete, targets, L"", false, false);
        } else {
            if (!ui::Confirm(hwnd_, title, verb + what + L"을(를) 휴지통으로 보냄.\n원본은 그대로 남음.", L"휴지통으로 보내기", false, L"21A9")) {
                undo_.push_back(std::move(a));
                return;
            }
            StartJob(ops::Kind::Recycle, targets, L"", false, false);
        }
        return;
    }
    case UndoAction::Kind::Move: {
        // 원래 폴더별로 되돌려 옮김. 옮길 때 이름이 바뀌었던 것(같은 이름이 있어 '(2)')은 원래 이름으로 돌려놓음
        struct Group { std::wstring dir; std::vector<std::wstring> srcs; std::vector<std::pair<std::wstring, std::wstring>> renames; };
        std::map<std::wstring, Group> groups;
        for (auto& [orig, cur] : a.items) {
            if (!exists(cur)) continue;
            Group& g = groups[util::Lower(util::Parent(orig))];
            g.dir = util::Parent(orig);
            g.srcs.push_back(cur);
            if (util::FileName(orig) != util::FileName(cur)) g.renames.push_back({util::Join(g.dir, util::FileName(cur)), orig});
        }
        if (groups.empty()) { ui::Info(hwnd_, L"되돌릴 항목이 없음", L"옮긴 항목을 찾을 수 없음. 그사이 옮기거나 지웠을 수 있음.", false, L"21A9"); return; }
        for (auto& [k, g] : groups) {
            auto renames = g.renames;
            StartJob(ops::Kind::Move, g.srcs, g.dir, false, false, [renames]() {
                for (auto& r : renames)
                    if (GetFileAttributesW(util::LongPath(r.first).c_str()) != INVALID_FILE_ATTRIBUTES &&
                        GetFileAttributesW(util::LongPath(r.second).c_str()) == INVALID_FILE_ATTRIBUTES)
                        MoveFileExW(util::LongPath(r.first).c_str(), util::LongPath(r.second).c_str(), 0);
            });
        }
        return;
    }
    case UndoAction::Kind::Recycle: {
        std::vector<std::wstring> originals;
        for (auto& it : a.items) originals.push_back(it.first);
        ops::RestoreResult rr = ops::RestoreRecycled(originals, a.when);
        if (!rr.restoredPaths.empty()) SelectAfterReload(rr.restoredPaths);
        if (!rr.failures.empty()) ui::ShowFailures(hwnd_, rr.restored ? L"일부 항목을 되살리지 못함" : L"휴지통에서 되살리지 못함", rr.failures);
        if (rr.restored) Toast(L"21A9", std::to_wstring(rr.restored) + L"개 항목을 휴지통에서 되살림");
        return;
    }
    }
}

// ── 미리보기·퀵메뉴 ──
void MainWindow::ToggleQuickView() {
    if (qv_ && qv_->IsOpen()) { qv_->Close(); BarsChanged(); return; }
    Pane& p = Active();
    TabState* t = p.Active();
    if (!t || t->focus < 0 || t->focus >= (int)t->items.size()) { Toast(L"1F3DE", L"미리볼 파일을 먼저 고름"); return; }
    if (!qv_) qv_ = std::make_unique<qv::QuickView>(this);
    qv_->Show(hwnd_, p.List().FullPath(t->focus), t->items[t->focus].isDir());
    BarsChanged();
}

void MainWindow::UpdateQuickView() {
    if (!qv_ || !qv_->IsOpen()) return;
    Pane& p = Active();
    TabState* t = p.Active();
    if (!t || t->loading || t->focus < 0 || t->focus >= (int)t->items.size()) return;
    std::wstring path = p.List().FullPath(t->focus);
    if (!util::PathEquals(path, qv_->Path())) qv_->Show(hwnd_, path, t->items[t->focus].isDir());
}

void MainWindow::QuickViewClosed() { Invalidate(); BarsChanged(); }

bool MainWindow::QuickViewDockRect(RECT& r) {
    if (!IsWindowVisible(hwnd_) || IsIconic(hwnd_)) return false;
    RECT rc;
    GetClientRect(hwnd_, &rc);
    int top = PxI(TabH()), bottom = rc.bottom - PxI(StatusH());
    if (Cfg().dual) {
        D2D1_RECT_F sp = SplitterRect();
        int sx = PxI(sp.left), sw = PxI(5);
        r = active_ == 0 ? RECT{sx + sw, top, rc.right, bottom} : RECT{0, top, sx, bottom};
    } else {
        // 한 창 보기: 목록의 오른쪽 절반 (주소·검색·명령 줄·탐색 창은 계속 보이게)
        RECT lr;
        GetWindowRect(Active().List().hwnd(), &lr);
        MapWindowPoints(nullptr, hwnd_, reinterpret_cast<POINT*>(&lr), 2);
        int w = std::max(PxI(420), (int)((lr.right - lr.left) * 0.5));
        r = RECT{std::max(0, (int)lr.right - w), lr.top, lr.right, bottom};
    }
    if (r.right - r.left < PxI(320) || r.bottom - r.top < PxI(240)) return false;
    MapWindowPoints(hwnd_, nullptr, reinterpret_cast<POINT*>(&r), 2);
    return true;
}

void MainWindow::ReleasePreviewOf(const std::vector<std::wstring>& paths) {
    if (!qv_ || !qv_->IsOpen() || qv_->Path().empty()) return;
    for (auto& p : paths)
        if (util::IsSameOrInside(qv_->Path(), p)) { qv_->Close(true); return; }
}
void MainWindow::QuickViewMenu(POINT pt) { ShowQuickMenu(pt); }
void MainWindow::QuickViewOpen(const std::wstring& path) {
    DWORD a = GetFileAttributesW(util::LongPath(path).c_str());
    if (qv_) qv_->Close();
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) Active().Navigate(path);
    else shell::Open(hwnd_, path);
}

void MainWindow::ListShiftTap(FileList* l) {
    if (qv_ && qv_->IsOpen() && &Active().List() == l) ShowQuickMenu(qv_->MenuAnchor());
}

std::vector<ui::MenuItem> MainWindow::QuickMenuItems(const std::vector<std::wstring>& paths) {
    const bool hasZipApp = !qm::FeatherZipExe().empty();
    std::vector<std::wstring> pdfs, imgs, zips;
    for (auto& f : paths) {
        if (qm::IsPdf(f)) pdfs.push_back(f);
        else if (qm::IsImage(f)) imgs.push_back(f);
        else if (hasZipApp ? qm::IsArchive(f) : qm::IsZip(f)) zips.push_back(f);
    }
    bool hasPdfApp = !qm::FeatherPdfExe().empty();
    const wchar_t* needApp = hasPdfApp ? L"" : L"깃털 PDF 필요";
    std::vector<ui::MenuItem> v;
    auto add = [&](int id, const wchar_t* emoji, const std::wstring& text, const std::wstring& hint = L"", bool disabled = false) {
        ui::MenuItem m; m.id = id; m.emoji = emoji; m.text = text; m.hint = hint; m.disabled = disabled; v.push_back(m);
    };
    v.push_back(ui::MenuItem::Head(paths.size() == 1 ? L"⚡ " + util::FileName(paths[0]) : L"⚡ 고른 " + std::to_wstring(paths.size()) + L"개"));
    add(1, L"1F4C2", L"열기", L"Enter");
    if (!pdfs.empty()) {
        v.push_back(ui::MenuItem::Sep());
        v.push_back(ui::MenuItem::Head(L"PDF · 깃털 PDF"));
        add(10, L"1F4D5", L"깃털 PDF로 열어 고치기", needApp, !hasPdfApp);
        add(11, L"1F4D1", pdfs.size() >= 2 ? L"PDF " + std::to_wstring(pdfs.size()) + L"개 합치기" : std::wstring(L"PDF 합치기 (2개 이상 고르기)"), needApp,
            !hasPdfApp || pdfs.size() < 2);
        add(12, L"1F5BC", L"쪽마다 그림(PNG)으로 바꾸기", needApp, !hasPdfApp);
        add(13, L"1F5DC", L"PDF 용량 줄이기", needApp, !hasPdfApp);
    }
    if (!imgs.empty()) {
        v.push_back(ui::MenuItem::Sep());
        v.push_back(ui::MenuItem::Head(L"그림 · 원본은 그대로, 새 파일로 저장"));
        add(20, L"1F4D5", L"그림으로 PDF 만들기", needApp, !hasPdfApp);
        add(21, L"1F4CF", L"크기 줄이기 · 긴 쪽 1920px");
        add(22, L"1F4CF", L"크기 줄이기 · 절반");
        add(23, L"1F3A8", L"JPG로 바꾸기");
        add(24, L"1F3A8", L"PNG로 바꾸기");
        add(25, L"1F504", L"왼쪽으로 돌리기");
        add(26, L"1F504", L"오른쪽으로 돌리기");
    }
    if (hasZipApp) {
        // 깃털집이 있으면 압축 작업은 깃털집에 맡김 (EGG·ALZ·7Z·RAR까지, 코어 여러 개로 빠르게)
        v.push_back(ui::MenuItem::Sep());
        v.push_back(ui::MenuItem::Head(L"압축 · 깃털집"));
        if (!zips.empty()) {
            bool nonZip = false;
            for (auto& z : zips) if (!qm::IsZip(z)) nonZip = true;
            add(50, L"2728", L"알아서 풀기");
            add(51, L"1F4E6", L"여기에 풀기");
            add(52, L"1F4C2", zips.size() == 1 ? L"'" + util::StripExtension(util::FileName(zips[0])) + L"' 폴더에 풀기" : std::wstring(L"파일마다 새 폴더에 풀기"));
            if (nonZip) add(53, L"1F504", L"ZIP으로 바꾸기 (누구나 열림)");
            add(54, L"1F50D", L"백신 검사 (윈도 보안)");
        }
        add(55, L"1F5DC", paths.size() == 1 ? std::wstring(L"ZIP으로 압축") : L"고른 " + std::to_wstring(paths.size()) + L"개를 ZIP 하나로 압축");
    } else if (!zips.empty()) {
        v.push_back(ui::MenuItem::Sep());
        v.push_back(ui::MenuItem::Head(L"압축"));
        add(30, L"1F4E6", L"여기에 풀기");
        add(31, L"1F4C2", zips.size() == 1 ? L"'" + util::StripExtension(util::FileName(zips[0])) + L"' 폴더에 풀기" : std::wstring(L"파일마다 새 폴더에 풀기"));
    }
    v.push_back(ui::MenuItem::Sep());
    add(40, L"1F4CB", L"경로 복사", L"Ctrl+Shift+C");
    return v;
}

void MainWindow::ShowQuickMenu(POINT pt, std::vector<std::wstring> paths, bool above) {
    if (paths.empty()) {
        if (IsDrivesPath(Active().Path())) { Toast(L"26A1", L"퀵메뉴는 폴더 안의 파일을 고른 뒤 씀"); return; }
        for (int i : Active().List().TargetIndexes()) paths.push_back(Active().List().FullPath(i));
    }
    if (paths.empty()) { Toast(L"26A1", L"파일을 먼저 고르면 PDF·그림·압축 작업이 나옴"); return; }
    const bool hasZipApp = !qm::FeatherZipExe().empty();
    std::vector<std::wstring> pdfs, imgs, zips;
    for (auto& f : paths) {
        if (qm::IsPdf(f)) pdfs.push_back(f);
        else if (qm::IsImage(f)) imgs.push_back(f);
        else if (hasZipApp ? qm::IsArchive(f) : qm::IsZip(f)) zips.push_back(f);
    }
    std::vector<ui::MenuItem> v = QuickMenuItems(paths);
    int cmd = ui::PopupMenu(hwnd_, pt, v, above);
    switch (cmd) {
    case 1:
        if (qv_ && qv_->IsOpen()) qv_->Close();
        for (size_t i = 0; i < paths.size() && i < 20; ++i) {
            DWORD a = GetFileAttributesW(util::LongPath(paths[i]).c_str());
            if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) { if (paths.size() == 1) Active().Navigate(paths[i]); }
            else shell::Open(hwnd_, paths[i]);
        }
        break;
    case 10: qm::RunFeatherPdf(hwnd_, L"", pdfs); break;
    case 11: qm::RunFeatherPdf(hwnd_, L"merge", pdfs); break;
    case 12: qm::RunFeatherPdf(hwnd_, L"toimage", pdfs); Toast(L"1F4D5", L"깃털 PDF가 그림으로 바꾸는 중 · 'PDF이름_그림' 폴더에 저장됨"); break;
    case 13: qm::RunFeatherPdf(hwnd_, L"compress", pdfs); break;
    case 20: qm::RunFeatherPdf(hwnd_, L"topdf", imgs); break;
    case 21: qm::StartImageOp(hwnd_, qm::ImgOp::Shrink1920, imgs); Toast(L"1F4CF", L"그림 크기를 줄이는 중…"); break;
    case 22: qm::StartImageOp(hwnd_, qm::ImgOp::Half, imgs); Toast(L"1F4CF", L"그림 크기를 줄이는 중…"); break;
    case 23: qm::StartImageOp(hwnd_, qm::ImgOp::ToJpg, imgs); Toast(L"1F3A8", L"JPG로 바꾸는 중…"); break;
    case 24: qm::StartImageOp(hwnd_, qm::ImgOp::ToPng, imgs); Toast(L"1F3A8", L"PNG로 바꾸는 중…"); break;
    case 25: qm::StartImageOp(hwnd_, qm::ImgOp::RotateLeft, imgs); break;
    case 26: qm::StartImageOp(hwnd_, qm::ImgOp::RotateRight, imgs); break;
    case 30: qm::StartUnzip(hwnd_, zips, false); break;
    case 31: qm::StartUnzip(hwnd_, zips, true); break;
    case 50: qm::RunFeatherZip(hwnd_, L"smart", zips); break;
    case 51: qm::RunFeatherZip(hwnd_, L"here", zips); break;
    case 52: qm::RunFeatherZip(hwnd_, L"folder", zips); break;
    case 53: qm::RunFeatherZip(hwnd_, L"tozip", zips); break;
    case 54: qm::RunFeatherZip(hwnd_, L"scan", zips); break;
    case 55: qm::RunFeatherZip(hwnd_, L"zip", paths); break;
    case 40: {
        std::wstring s;
        for (size_t i = 0; i < paths.size(); ++i) { if (i) s += L"\r\n"; s += paths[i]; }
        if (SetClipboardText(hwnd_, s)) Toast(L"1F4CB", paths.size() == 1 ? L"경로를 복사함" : std::to_wstring(paths.size()) + L"개 경로를 복사함");
        break;
    }
    default: break;
    }
}

void MainWindow::OnQuickMenuDone(qm::OpResult* rp) {
    std::unique_ptr<qm::OpResult> r(rp);
    std::vector<std::wstring> made;
    for (auto& c : r->created) made.push_back(c.second);
    if (!made.empty()) {
        SelectAfterReload(made);
        UndoAction a;
        a.kind = UndoAction::Kind::Create;
        a.items = r->created;
        PushUndo(std::move(a));
    }
    if (!r->failures.empty()) ui::ShowFailures(hwnd_, L"일부 항목을 처리하지 못함", r->failures);
    if (r->aborted) Toast(L"26D4", L"작업을 멈춤");
    else if (!made.empty() || r->skipped || r->failures.empty()) Toast(L"2705", r->done, !made.empty());
    Invalidate();
}

// ── 즐겨찾기 ──
void MainWindow::ToggleFavorite(const std::wstring& path) {
    if (path.empty() || IsDrivesPath(path)) return;
    if (util::IsDriveRoot(path) && path.size() <= 3) { Toast(L"1F4BB", L"드라이브는 이미 내 PC에 있음"); return; }
    bool added = Cfg().ToggleFavorite(path);
    FavoritesChanged();
    std::wstring name = DisplayName(path);
    Toast(L"2B50", added ? L"'" + name + L"'을(를) 즐겨찾기에 추가함 · 내 PC 맨 위에 보임" : L"'" + name + L"'을(를) 즐겨찾기에서 뺌");
}

void MainWindow::RemoveFavorites(const std::vector<std::wstring>& paths) {
    if (paths.empty()) return;
    int n = 0;
    for (auto& f : paths) if (Cfg().IsFavorite(f)) { Cfg().ToggleFavorite(f); ++n; }
    if (!n) { MessageBeep(MB_ICONWARNING); Toast(L"1F4BB", L"내 PC의 드라이브·폴더는 여기서 지울 수 없음"); return; }
    FavoritesChanged();
    Toast(L"2B50", std::to_wstring(n) + L"개를 즐겨찾기에서 뺌");
}

void MainWindow::FavoritesChanged() {
    SetFavoriteFolders(Cfg().favorites);
    if (nav_) nav_->Reload();
    for (auto& p : panes_) if (IsDrivesPath(p->Path())) p->Refresh(true);
    SaveState();
    Invalidate();
}

void MainWindow::ToggleWinE() { SetWinE(!integration::IsWinEHookOn(), false); }

void MainWindow::SetWinE(bool on, bool quiet) {
    bool ok = integration::SetWinEHook(on);
    if (ok) Cfg().winEHook = on;
    Cfg().askedWinE = true;
    SaveState();
    if (!ok) {
        ui::Info(hwnd_, L"Win+E 연결을 바꾸지 못함", L"윈도 설정(레지스트리)에 쓰지 못함. 다시 해 보거나 PC를 다시 시작한 뒤 해 보면 됨.", true);
        return;
    }
    if (quiet) Toast(L"2328", on ? L"Win+E로 깃털 탐색기가 열림" : L"Win+E는 윈도 탐색기로 돌아감");
    else if (on)
        ui::Info(hwnd_, L"Win+E로 깃털 탐색기가 열림",
                 L"작업 표시줄의 탐색기 아이콘도 깃털 탐색기로 열림.\n윈도 탐색기가 필요하면 ⋯ → '윈도 탐색기로 열기'를 쓰면 됨.\n⋯ → 설정에서 언제든 원래대로 돌릴 수 있음.",
                 false, L"2328");
}

ui::DialogSpec MainWindow::DefaultQuestion() {
    ui::DialogSpec s;
    s.emoji = L"1FAB6";
    s.title = L"깃털 탐색기를 기본 탐색기로 쓸까요?";
    s.body = L"폴더를 열 때마다 깃털 탐색기로 열림. ⚙ 설정에서 언제든 원래대로 돌릴 수 있음.";
    s.options = {{1, L"1FAB6", L"기본 탐색기로 쓰기 (추천)", L"Win+E · 폴더 열기 · 내려받은 파일의 '폴더 열기'까지"}};
    if (!integration::IsWinEHookOn()) s.options.push_back({2, L"2328", L"Win+E만 깃털 탐색기로", L"Win+E와 작업 표시줄 탐색기 아이콘만"});
    s.options.push_back({3, L"1F9ED", L"윈도 탐색기 그대로 두기", L"필요하면 나중에 ⚙ 설정에서 켬"});
    s.defaultId = 1;
    s.cancelId = 3;
    return s;
}

void MainWindow::MaybeAskWinE() {
    // 다른 대화 상자가 떠 있으면(창이 잠겨 있으면) 이번에는 묻지 않고 다음에 창을 열 때 물음
    if (shotMode_ || Cfg().askedDefault || !IsWindowVisible(hwnd_) || !IsWindowEnabled(hwnd_)) return;
    Cfg().askedDefault = Cfg().askedWinE = true;   // 고르지 않고 닫아도 다시 묻지 않음
    SaveState();
    if (Cfg().defaultExplorer) return;
    ui::DialogSpec s = DefaultQuestion();
    int r = ui::ShowDialog(hwnd_, s);
    if (r == 1) SetDefaultExplorer(true, true);
    else if (r == 2) SetWinE(true, true);
    SetFocus(Active().List().hwnd());
}

void MainWindow::SetDefaultExplorer(bool on, bool quiet) {
    bool ok = integration::SetFolderHook(on);
    if (on) {
        if (integration::SetWinEHook(true)) Cfg().winEHook = true;
        else ok = false;
        integration::SetAutoStart(true);   // 미리 떠 있어야 다른 프로그램의 '폴더 열기'를 받음
    } else {
        integration::SetWinEHook(false);
        Cfg().winEHook = false;
    }
    if (on && !ok) integration::SetFolderHook(false);
    Cfg().defaultExplorer = on && ok;
    Cfg().askedDefault = Cfg().askedWinE = true;
    SaveState();
    UpdateWatcher();
    BarsChanged();
    if (on && !ok) {
        ui::Info(hwnd_, L"기본 탐색기로 바꾸지 못함", L"윈도 설정(레지스트리)에 쓰지 못함. 다시 해 보거나 PC를 다시 시작한 뒤 해 보면 됨.", true);
        return;
    }
    if (quiet) Toast(L"1FAB6", on ? L"기본 탐색기로 바꿈 · 폴더를 열면 깃털 탐색기로 열림" : L"윈도 탐색기를 다시 기본으로 씀");
    else if (on)
        ui::Info(hwnd_, L"깃털 탐색기가 기본 탐색기가 됨",
                 L"Win+E, 바탕 화면 폴더, 내려받은 파일의 '폴더 열기'가 모두 깃털 탐색기로 열림.\n윈도 탐색기가 필요하면 ⋯ → '윈도 탐색기로 열기'를 쓰면 됨.",
                 false, L"1FAB6");
}

void MainWindow::UpdateWatcher() {
    bool want = Cfg().defaultExplorer && !shotMode_;
    if (want && !watcher_) {
        watcher_ = std::make_unique<ExplorerWatcher>(hwnd_);
        watcher_->Start();
    } else if (!want && watcher_) {
        watcher_.reset();
    }
}

void MainWindow::OpenWindowsExplorer(const std::wstring& path) {
    if (watcher_) watcher_->Bypass(8000);   // 일부러 여는 윈도 탐색기는 가로채지 않음
    integration::OpenInWindowsExplorer(path);
}

void MainWindow::OpenFromOutside(const std::wstring& target) {
    std::wstring folder = target;
    if (!IsDrivesPath(target)) {
        DWORD a = GetFileAttributesW(util::LongPath(target).c_str());
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) folder = util::Parent(target);
    }
    Pane& p = Active();
    TabState* t = p.Active();
    bool same = t && (IsDrivesPath(folder) ? IsDrivesPath(t->path) : (!IsDrivesPath(t->path) && util::PathEquals(t->path, folder)));
    if (same) p.Navigate(target, false);   // 같은 폴더면 새 탭 없이 그 파일만 골라 줌
    else p.NewTab(target);
}

// ── 설정 창: 자주 바꾸는 것만, 바로 적용 ──
std::vector<ui::SettingRow> MainWindow::SettingRows() {
    using R = ui::SettingRow;
    std::vector<R> v;
    auto head = [&](const wchar_t* t) { R r; r.kind = R::Head; r.title = t; v.push_back(r); };
    auto toggle = [&](int id, const wchar_t* emoji, const wchar_t* title, const wchar_t* desc, bool on, bool disabled = false) {
        R r; r.kind = R::Toggle; r.id = id; r.emoji = emoji; r.title = title; r.desc = desc; r.on = on; r.disabled = disabled; v.push_back(r);
    };
    auto choice = [&](int id, const wchar_t* emoji, const wchar_t* title, const wchar_t* desc, std::vector<std::wstring> ch, int sel) {
        R r; r.kind = R::Choice; r.id = id; r.emoji = emoji; r.title = title; r.desc = desc; r.choices = std::move(ch); r.choice = sel; v.push_back(r);
    };
    auto button = [&](int id, const wchar_t* emoji, const wchar_t* title, const wchar_t* desc, const wchar_t* btn) {
        R r; r.kind = R::Button; r.id = id; r.emoji = emoji; r.title = title; r.desc = desc; r.button = btn; v.push_back(r);
    };
    head(L"기본 탐색기");
    bool def = Cfg().defaultExplorer && integration::IsFolderHookOn();
    toggle(24, L"1FAB6", L"깃털 탐색기를 기본 탐색기로", L"Win+E · 폴더 열기 · 내려받은 파일의 '폴더 열기'까지 깃털 탐색기로. 끄면 원래대로", def);
    toggle(20, L"2328", L"Win+E로 깃털 탐색기 열기",
           def ? L"기본 탐색기에 들어 있음" : L"Win+E · 작업 표시줄의 탐색기 아이콘만 깃털 탐색기로", integration::IsWinEHookOn(), def);
    toggle(23, L"1F680", L"윈도 시작할 때 미리 띄워 두기",
           def ? L"기본 탐색기는 미리 떠 있어야 다른 프로그램의 '폴더 열기'를 받음" : L"트레이에 숨어 있다가 Win+E·Ctrl+Alt+E에 바로 열림",
           integration::IsAutoStartOn(), def);
    {
        R r; r.kind = R::Note; r.emoji = L"26A1"; r.title = L"Ctrl+Alt+E";
        r.desc = L"어디서든 깃털 탐색기를 불러옴 (늘 켜져 있음)";
        v.push_back(r);
    }
    button(22, L"1F9ED", L"윈도 탐색기로 열기", L"지금 폴더를 윈도 기본 탐색기로 엶", L"열기");
    head(L"화면");
    {
        // 글자 크기: 목록·탭·주소·메뉴·미리보기의 글자와 줄 높이·아이콘이 함께 커짐
        std::vector<std::wstring> ch;
        int sel = 1;
        for (int i = 0; i < kZoomLevelCount; ++i) {
            ch.push_back(std::to_wstring(kZoomLevels[i]) + L"%");
            if (kZoomLevels[i] == Cfg().zoom) sel = i;
        }
        choice(42, L"1F453", L"글자 크기", L"Ctrl+휠 · Ctrl++/−로도 바꿈", ch, sel);
    }
    button(43, L"1F58B", L"글꼴", (gfx::FontLabel(Cfg().font) + L" · 목록·주소·메뉴에 쓰는 글꼴").c_str(), L"바꾸기");
    choice(15, L"1F5C2", L"화면 배치", L"탐색기형: 탐색 창·검색·명령 줄 / 간결형: 목록을 가장 넓게", {L"탐색기형", L"간결형"}, Explorer() ? 0 : 1);
    choice(40, L"1F3A8", L"화면 테마", L"", {L"윈도 설정", L"밝게", L"어둡게"}, Cfg().theme);
    choice(41, L"1F4C2", L"폴더·파일 순서", L"정렬할 때 폴더를 앞에 둘지, 파일을 앞에 둘지, 섞을지",
           {L"폴더 먼저", L"파일 먼저", L"섞어서"}, Cfg().folderOrder);
    toggle(14, L"1F4C2", L"탐색 창", L"왼쪽에 바탕 화면·다운로드·즐겨찾기·드라이브 (탐색기형)", Explorer() && Cfg().showNav, !Explorer());
    toggle(13, L"1FA9F", L"두 창 보기", L"두 폴더를 나란히 · Alt+F2", Cfg().dual);
    toggle(12, L"1F440", L"숨김 파일 보기", L"Ctrl+H", Cfg().showHidden);
    head(L"파일 작업");
    toggle(21, L"270B", L"끌어 놓아 옮길 때 확인", L"마우스로 끌어 옮기기 전에 한 번 물어봄 (실수로 옮기는 것 막기)", Cfg().confirmMove);
    head(L"정보");
    {
        R r; r.kind = R::Note; r.emoji = L"1FAB6";
        r.title = std::wstring(L"깃털 탐색기 v") + APP_VERSION;
        r.desc = L"설정은 이 PC의 내 계정에만 저장됨";
        v.push_back(r);
    }
    return v;
}

void MainWindow::SettingChanged(int id, int value) {
    switch (id) {
    case 24: SetDefaultExplorer(value != 0, true); return;
    case 20: SetWinE(value != 0, true); return;
    case 23: integration::SetAutoStart(value != 0); return;
    case 22: OpenWindowsExplorer(Active().Path()); return;
    case 15: SetLayout(value); break;
    case 40: SetThemeMode(value); return;
    case 41: SetFolderOrder(value); return;
    case 42: SetZoom(kZoomLevels[std::clamp(value, 0, kZoomLevelCount - 1)], false); return;
    case 43: {
        POINT pt{};
        HWND w = ui::SettingsAnchor(pt);
        if (!w) GetCursorPos(&pt);
        ShowFontMenu(w, pt);
        return;
    }
    case 14: if (Cfg().showNav != (value != 0)) ToggleNav(); break;
    case 13: if (Cfg().dual != (value != 0)) ToggleDual(); break;
    case 12: if (Cfg().showHidden != (value != 0)) ToggleHidden(); break;
    case 21: Cfg().confirmMove = value != 0; break;
    default: return;
    }
    SaveState();
}

void MainWindow::ShowSettings(const std::wstring& shotPng) {
    ui::ShowSettings(hwnd_, L"설정", [this]() { return SettingRows(); }, [this](int id, int v) { SettingChanged(id, v); }, shotPng);
    if (shotPng.empty()) SetFocus(Active().List().hwnd());
}

void MainWindow::ToggleAutoStart() {
    integration::SetAutoStart(!integration::IsAutoStartOn());
}

void MainWindow::SetThemeMode(int mode) {
    Cfg().theme = mode;
    ApplyTheme();
    SaveState();
}

// ── 글자 크기·글꼴 ──
void MainWindow::OnLookChanged() {
    fStatus_ = Format(12.f);
    fStatusB_ = Format(12.f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
}

// 모든 창(목록·탭·주소·명령 줄·탐색 창·미리보기·설정·진행 창)을 새 배율·글꼴로 다시 그리고 배치
void MainWindow::ApplyLook() {
    gfx::RefreshAllWindows();
    LayoutChildren();
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void MainWindow::SetZoom(int percent, bool toast) {
    percent = SnapZoom(percent);
    if (percent != Cfg().zoom) {
        Cfg().zoom = percent;
        UiZoom() = percent / 100.f;
        ApplyLook();
        SaveState();
    }
    if (toast) Toast(L"1F453", L"글자 크기 " + std::to_wstring(percent) + L"%" + (percent == 100 ? L" (보통)" : L" · Ctrl+0은 보통"));
}

void MainWindow::StepZoom(int dir) {
    if (dir == 0) { SetZoom(100, true); return; }
    int idx = 1;
    for (int i = 0; i < kZoomLevelCount; ++i) if (kZoomLevels[i] == Cfg().zoom) idx = i;
    int next = std::clamp(idx + (dir > 0 ? 1 : -1), 0, kZoomLevelCount - 1);
    if (next == idx) {
        int edge = kZoomLevels[idx];
        Toast(L"1F453", (dir > 0 ? L"글자 크기가 가장 큼 (" : L"글자 크기가 가장 작음 (") + std::to_wstring(edge) + L"%)");
        return;
    }
    SetZoom(kZoomLevels[next], true);
}

void MainWindow::SetBodyFontChoice(const std::wstring& family) {
    std::wstring f = family;
    if (!gfx::SetBodyFont(f) || gfx::IsDefaultBodyFont()) f.clear();   // 기본(프리텐다드)·없는 글꼴은 빈 값으로
    if (f == Cfg().font) return;
    Cfg().font = f;
    ApplyLook();
    SaveState();
}

// 글꼴 고르기: 추천(읽기 편한 한글 글꼴 중 이 PC에 있는 것) → 이 PC의 다른 한글 글꼴. 글자를 그 글꼴로 보여 줌
std::vector<ui::MenuItem> MainWindow::FontMenuItems() {
    HCURSOR prev = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    const auto& fonts = gfx::HangulFonts();
    SetCursor(prev);
    std::wstring cur = util::Lower(Cfg().font);
    std::vector<ui::MenuItem> v;
    auto radio = [&](int id, const std::wstring& text, const std::wstring& font, bool on, const wchar_t* hint = L"") {
        ui::MenuItem m; m.id = id; m.text = text; m.font = font; m.hint = hint; m.kind = ui::ItemKind::Radio; m.checked = on; v.push_back(m);
    };
    v.push_back(ui::MenuItem::Head(L"기본"));
    radio(1, L"프리텐다드", L"Pretendard", cur.empty(), L"기본");
    static const wchar_t* kPicks[] = {L"Malgun Gothic", L"NanumGothic", L"NanumBarunGothic", L"NanumSquare Neo", L"NanumSquare",
                                      L"Noto Sans KR", L"Spoqa Han Sans Neo", L"SUIT", L"Gothic A1", L"HCR Dotum"};
    std::vector<bool> used(fonts.size(), false);
    bool head = false;
    for (auto* want : kPicks)
        for (size_t i = 0; i < fonts.size(); ++i)
            if (!used[i] && util::Lower(fonts[i].family) == util::Lower(want)) {
                if (!head) { v.push_back(ui::MenuItem::Head(L"읽기 편한 글꼴")); head = true; }
                used[i] = true;
                radio(100 + (int)i, fonts[i].label, fonts[i].family, util::Lower(fonts[i].family) == cur);
            }
    bool other = false;
    for (size_t i = 0; i < fonts.size(); ++i) {
        if (used[i]) continue;
        if (!other) { v.push_back(ui::MenuItem::Sep()); v.push_back(ui::MenuItem::Head(L"이 PC의 다른 한글 글꼴")); other = true; }
        radio(100 + (int)i, fonts[i].label, fonts[i].family, util::Lower(fonts[i].family) == cur);
    }
    return v;
}

void MainWindow::ShowFontMenu(HWND owner, POINT pt) {
    int cmd = ui::PopupMenu(owner ? owner : hwnd_, pt, FontMenuItems(), false, 460.f);
    const auto& fonts = gfx::HangulFonts();
    if (cmd == 1) SetBodyFontChoice(L"");
    else if (cmd >= 100 && cmd - 100 < (int)fonts.size()) SetBodyFontChoice(fonts[cmd - 100].family);
}

void MainWindow::ShowAbout() {
    ui::DialogSpec s;
    s.emoji = L"1FAB6";
    s.title = std::wstring(L"깃털 탐색기 ") + APP_VERSION;
    s.body = L"탭·두 창으로 쓰는 빠른 파일 탐색기\n\n"
             L"불러오기 단축키: Ctrl+Alt+E (어디서든)\n\n"
             L"글꼴: 프리텐다드·페이퍼로지 (SIL Open Font License 1.1)\n"
             L"아이콘: 토스페이스 — 토스팀 제공 (toss.im/tossface/copyright)";
    s.buttons = {{1, L"확인", ui::BtnStyle::Primary}};
    s.defaultId = s.cancelId = 1;
    ui::ShowDialog(hwnd_, s);
}

// ── 앱 메뉴 (☰ / Alt) ──
std::vector<ui::MenuItem> MainWindow::AppMenuItems() {
    TabState* t = Active().Active();
    std::vector<ui::MenuItem> v;
    auto item = [&](int id, const wchar_t* emoji, const wchar_t* text, const wchar_t* hint = L"") {
        ui::MenuItem m; m.id = id; m.emoji = emoji; m.text = text; m.hint = hint; v.push_back(m);
    };
    auto toggle = [&](int id, const wchar_t* emoji, const wchar_t* text, bool on, const wchar_t* hint = L"") {
        ui::MenuItem m; m.id = id; m.emoji = emoji; m.text = text; m.hint = hint; m.kind = ui::ItemKind::Toggle; m.checked = on; v.push_back(m);
    };
    auto radio = [&](int id, const wchar_t* text, bool on, const wchar_t* hint = L"") {
        ui::MenuItem m; m.id = id; m.text = text; m.hint = hint; m.kind = ui::ItemKind::Radio; m.checked = on; v.push_back(m);
    };
    item(1, L"1F5C2", L"새 탭", L"Ctrl+T");
    item(2, L"1F4C1", L"새 폴더", L"Ctrl+Shift+N");
    item(3, L"1F4CB", L"폴더로 복사…", L"Ctrl+Shift+F7");
    item(4, L"1F69A", L"폴더로 이동…", L"Ctrl+Shift+F8");
    item(5, L"1F50D", L"이 폴더에서 거르기", L"Ctrl+F");
    {
        ui::MenuItem m; m.id = 6; m.emoji = L"21A9"; m.hint = L"Ctrl+Z";
        m.text = undo_.empty() ? L"되돌리기" : L"되돌리기 · " + undo_.back().Label();
        m.disabled = undo_.empty();
        v.push_back(m);
    }
    {
        bool pc = !t || IsDrivesPath(t->path);
        ui::MenuItem m; m.id = 7; m.emoji = L"2B50"; m.hint = L"Ctrl+D"; m.disabled = pc;
        m.text = (!pc && Cfg().IsFavorite(t->path)) ? L"이 폴더를 즐겨찾기에서 빼기" : L"이 폴더를 즐겨찾기에 추가";
        v.push_back(m);
    }
    if (!Explorer()) {
        // 간결형은 보기 ▾가 없으므로 여기에 (탐색기형은 명령 줄의 보기 ▾)
        v.push_back(ui::MenuItem::Sep());
        v.push_back(ui::MenuItem::Head(L"보기"));
        radio(10, L"여러 열 목록", t && t->viewMode == 0, L"Ctrl+Shift+5");
        radio(11, L"자세히", t && t->viewMode == 1, L"Ctrl+Shift+6");
        toggle(12, L"1F440", L"숨김 파일 보기", Cfg().showHidden, L"Ctrl+H");
        toggle(13, L"1FA9F", L"두 창 보기", Cfg().dual, L"Alt+F2");
    }
    v.push_back(ui::MenuItem::Sep());
    // 설정 창: Win+E 연결·화면 배치·테마 등 (메뉴가 길어지지 않게 한곳에)
    item(50, L"2699", L"설정 (Win+E·글자 크기·배치·테마)", L"Ctrl+,");
    item(22, L"1F9ED", L"현재 폴더를 윈도 탐색기로 열기");
    std::wstring ver = std::wstring(L"v") + APP_VERSION;
    ui::MenuItem about; about.id = 31; about.emoji = L"1FAB6"; about.text = L"깃털 탐색기 정보"; about.hint = ver; v.push_back(about);
    item(30, L"1F44B", L"끝내기");
    return v;
}

void MainWindow::RunAppMenuCommand(int cmd) {
    switch (cmd) {
    case 1: Active().NewTab(Active().Path()); break;
    case 2: NewFolder(); break;
    case 3: CopyMoveToFolder(false); break;
    case 4: CopyMoveToFolder(true); break;
    case 5: if (!IsDrivesPath(Active().Path())) Active().Address().BeginFilter(); break;
    case 6: Undo(); return;
    case 7: if (!IsDrivesPath(Active().Path())) ToggleFavorite(Active().Path()); return;
    case 10: SetView(0); break;
    case 11: SetView(1); break;
    case 12: ToggleHidden(); break;
    case 13: ToggleDual(); break;
    case 14: ToggleNav(); break;
    case 15: SetLayout(0); break;
    case 16: SetLayout(1); break;
    case 20: ToggleWinE(); break;
    case 21: Cfg().confirmMove = !Cfg().confirmMove; break;
    case 22: OpenWindowsExplorer(Active().Path()); break;
    case 23: ToggleAutoStart(); break;
    case 30: Quit(); return;
    case 31: ShowAbout(); break;
    case 40: case 41: case 42: SetThemeMode(cmd - 40); break;
    case 50: ShowSettings(); return;
    case 60: StepZoom(1); return;
    case 61: StepZoom(-1); return;
    case 62: StepZoom(0); return;
    default: return;
    }
    SaveState();
}

void MainWindow::ShowAppMenu(POINT pt, bool above) {
    int cmd = ui::PopupMenu(hwnd_, pt, AppMenuItems(), above);
    RunAppMenuCommand(cmd);
}

// ── 트레이·단축키 ──
void MainWindow::AddTray() {
    nid_ = {};
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid_.uCallbackMessage = WM_APP_TRAY;
    nid_.hIcon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wcscpy_s(nid_.szTip, APP_NAME L" (Ctrl+Alt+E)");
    trayAdded_ = Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
}

void MainWindow::RemoveTray() {
    if (trayAdded_) { Shell_NotifyIconW(NIM_DELETE, &nid_); trayAdded_ = false; }
}

void MainWindow::TrayMenu() {
    POINT pt;
    GetCursorPos(&pt);
    std::vector<ui::MenuItem> v;
    ui::MenuItem m;
    m.id = 1; m.emoji = L"1FAB6"; m.text = L"깃털 탐색기 열기"; m.hint = L"Ctrl+Alt+E"; v.push_back(m);
    m = {}; m.id = 2; m.emoji = L"2328"; m.text = L"Win+E로 깃털 탐색기 열기"; m.kind = ui::ItemKind::Toggle; m.checked = integration::IsWinEHookOn(); v.push_back(m);
    m = {}; m.id = 3; m.emoji = L"1F9ED"; m.text = L"윈도 탐색기 열기"; v.push_back(m);
    m = {}; m.id = 5; m.emoji = L"2699"; m.text = L"설정"; v.push_back(m);
    v.push_back(ui::MenuItem::Sep());
    m = {}; m.id = 4; m.emoji = L"1F44B"; m.text = L"끝내기"; v.push_back(m);
    SetForegroundWindow(hwnd_);
    int cmd = ui::PopupMenu(hwnd_, pt, v, true);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    if (cmd == 1) ShowMain();
    else if (cmd == 2) ToggleWinE();
    else if (cmd == 3) OpenWindowsExplorer(L"");
    else if (cmd == 4) Quit();
    else if (cmd == 5) { ShowMain(); ShowSettings(); }
}

void MainWindow::RegisterHotkey() {
    UnregisterHotKey(hwnd_, 1);
    RegisterHotKey(hwnd_, 1, Cfg().hotkeyMods | MOD_NOREPEAT, Cfg().hotkeyVk);
}

void MainWindow::ShowMain() {
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    else if (!IsWindowVisible(hwnd_)) ShowWindow(hwnd_, Cfg().maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
    if (GetForegroundWindow() != hwnd_) {
        // 다른 프로그램이 앞에 있을 때(가로챈 '폴더 열기' 등) 윈도가 앞으로 가져오기를 막으면 입력 스레드를 잠깐 붙여서 가져옴
        HWND fg = GetForegroundWindow();
        DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0, me = GetCurrentThreadId();
        if (fgThread && fgThread != me && AttachThreadInput(fgThread, me, TRUE)) {
            SetForegroundWindow(hwnd_);
            BringWindowToTop(hwnd_);
            AttachThreadInput(fgThread, me, FALSE);
        }
    }
    SetFocus(Active().List().hwnd());
    ShowNewFeatureTip();
    PostMessageW(hwnd_, WM_APP_ASK_WINE, 0, 0);
}

void MainWindow::ToggleMain() {
    if (IsWindowVisible(hwnd_) && !IsIconic(hwnd_) && GetForegroundWindow() == hwnd_) {
        if (qv_) qv_->Close();
        SaveState();
        ShowWindow(hwnd_, SW_HIDE);
    }
    else ShowMain();
}

void MainWindow::HandleCommandLine(const std::wstring& cmdline, bool fromOther) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(cmdline.c_str(), &argc);
    bool wine = false;
    std::wstring path;
    for (int i = 1; argv && i < argc; ++i) {
        std::wstring a = argv[i];
        std::wstring la = util::Lower(a);
        if (la == L"/wine") wine = true;
        else if (la == L"/quit") { if (fromOther) { LocalFree(argv); Quit(true); return; } }
        else if (!a.empty() && a[0] == L'/') {}
        else if (!a.empty()) {
            // 드라이브를 열 때 "C:\"처럼 따옴표 앞 역슬래시가 따옴표로 읽히는 것 바로잡기
            while (!a.empty() && a.back() == L'"') a.pop_back();
            if (a.size() == 2 && a[1] == L':') a += L'\\';
            if (!a.empty()) path = a;
        }
    }
    if (argv) LocalFree(argv);
    if (!fromOther) {
        if (!path.empty()) OpenFromOutside(path);
        return;
    }
    bool wasVisible = IsWindowVisible(hwnd_) && !IsIconic(hwnd_);
    if (!path.empty()) OpenFromOutside(path);
    else if (wine && wasVisible) Active().NewTab(kDrivesPath);
    ShowMain();
}

void MainWindow::SaveState() {
    if (shotMode_) return;
    Settings& s = Cfg();
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (GetWindowPlacement(hwnd_, &wp)) {
        // 숨기거나 최소화한 상태에서도 '최대화였는지'를 정확히 기억
        s.maximized = IsIconic(hwnd_) ? (wp.flags & WPF_RESTORETOMAXIMIZED) != 0 : IsZoomed(hwnd_) != FALSE;
        RECT r = wp.rcNormalPosition;
        if (r.right - r.left > 200 && r.bottom - r.top > 150) { s.x = r.left; s.y = r.top; s.w = r.right - r.left; s.h = r.bottom - r.top; }
    }
    s.activePane = active_;
    for (int i = 0; i < 2; ++i) panes_[i]->SaveTo(s.pane[i]);
    s.Save();
}

void MainWindow::Quit(bool force) {
    if (quitting_) return;
    if (ops_.Busy()) {
        if (!force && !ui::Confirm(hwnd_, L"아직 끝나지 않은 작업이 있음",
                                   L"작업을 멈추고 깃털 탐색기를 끝낼까요?\n이미 처리한 파일은 그대로 남고, 복사 중이던 파일은 정리됨.",
                                   L"멈추고 끝내기", true))
            return;
        ops_.CancelAll();
        ULONGLONG until = GetTickCount64() + 15000;
        while (ops_.Busy() && GetTickCount64() < until) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
            Sleep(20);
        }
    }
    quitting_ = true;
    SaveState();
    qv_.reset();
    RemoveTray();
    UnregisterHotKey(hwnd_, 1);
    DestroyWindow(hwnd_);
}

// ── 제목 표시줄 없는 창 틀 ──
LRESULT MainWindow::HitTest(LPARAM lp) {
    POINT cp{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    ScreenToClient(hwnd_, &cp);
    float x = Dip(cp.x), y = Dip(cp.y);
    if (!IsZoomed(hwnd_)) {
        UINT dpi = GetDpiForWindow(hwnd_);
        int border = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        if (cp.y < border) {
            if (x < 16) return HTTOPLEFT;
            if (x > ClientW() - 16) return HTTOPRIGHT;
            return HTTOP;
        }
    }
    for (int i = 0; i < 3; ++i) {
        D2D1_RECT_F r = CapBtn(i);
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) return i == 0 ? HTMINBUTTON : i == 1 ? HTMAXBUTTON : HTCLOSE;
    }
    if (y < TabH()) return HTCAPTION;
    return HTCLIENT;
}

LRESULT MainWindow::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == taskbarCreated_ && taskbarCreated_) {
        trayAdded_ = false;
        AddTray();
        // 윈도 탐색기(작업 표시줄)가 다시 시작되면 창 가로채기도 새로 연결
        if (watcher_) { watcher_.reset(); UpdateWatcher(); }
        return 0;
    }
    switch (msg) {
    case WM_NCCALCSIZE:
        if (wp) {
            // 제목 표시줄만 없애고 나머지 테두리(크기 조절·그림자)는 윈도에 맡김
            auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
            LONG top = p->rgrc[0].top;
            LRESULT r = DefWindowProcW(hwnd_, msg, wp, lp);
            p->rgrc[0].top = top;
            if (IsZoomed(hwnd_)) {
                UINT dpi = GetDpiForWindow(hwnd_);
                p->rgrc[0].top += GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            }
            return r;
        }
        break;
    case WM_NCHITTEST: {
        LRESULT hit = DefWindowProcW(hwnd_, msg, wp, lp);
        if (hit != HTCLIENT) return hit; // 왼쪽·오른쪽·아래 테두리
        return HitTest(lp);
    }
    case WM_NCMOUSEMOVE: {
        int h = wp == HTMINBUTTON ? 0 : wp == HTMAXBUTTON ? 1 : wp == HTCLOSE ? 2 : -1;
        if (h != capHover_) { capHover_ = h; Invalidate(); }
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE | TME_NONCLIENT, hwnd_, 0};
        TrackMouseEvent(&tme);
        if (h >= 0) return 0;
        break;
    }
    case WM_NCMOUSELEAVE:
        if (capHover_ != -1 || capPress_ != -1) { capHover_ = capPress_ = -1; Invalidate(); }
        break;
    case WM_NCLBUTTONDOWN:
        if (wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE) {
            capPress_ = wp == HTMINBUTTON ? 0 : wp == HTMAXBUTTON ? 1 : 2;
            Invalidate();
            return 0;
        }
        break;
    case WM_NCLBUTTONDBLCLK:
        if (wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE) return 0;
        break;
    case WM_NCLBUTTONUP:
        if (wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE) {
            int h = wp == HTMINBUTTON ? 0 : wp == HTMAXBUTTON ? 1 : 2;
            bool hit = capPress_ == h;
            capPress_ = -1;
            Invalidate();
            if (hit) {
                if (h == 0) ShowWindow(hwnd_, SW_MINIMIZE);
                else if (h == 1) ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
                else PostMessageW(hwnd_, WM_CLOSE, 0, 0);
            }
            return 0;
        }
        break;
    case WM_NCACTIVATE:
        Invalidate();
        break;
    case WM_SIZE:
        D2DWindow::OnMessage(msg, wp, lp);
        LayoutChildren();
        return 0;
    case WM_MOVE:
        if (qv_) qv_->Redock();
        break;
    case WM_CLIPBOARDUPDATE:
        BarsChanged();
        return 0;
    case WM_APP_ASK_WINE:
        MaybeAskWinE();
        return 0;
    case WM_APP_EXPLORER_OPEN: {
        std::unique_ptr<std::wstring> path(reinterpret_cast<std::wstring*>(lp));
        if (path && !path->empty()) {
            OpenFromOutside(*path);
            ShowMain();
        }
        return 0;
    }
    case WM_DEVICECHANGE:
        // USB 등을 꽂거나 뺐으면 탐색 창·내 PC 드라이브 목록을 다시 읽음
        if (wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE) {
            if (nav_) nav_->Reload();
            for (auto& p : panes_) if (IsDrivesPath(p->Path())) p->Refresh(true);
        }
        return TRUE;
    case WM_GETMINMAXINFO: {
        auto* mi = reinterpret_cast<MINMAXINFO*>(lp);
        // 글자를 크게 해도 작은 화면에 창이 들어가도록 실제 DPI로만 셈
        float dpi = GetDpiForWindow(hwnd_) / 96.f;
        mi->ptMinTrackSize = {(int)(560 * dpi), (int)(340 * dpi)};
        return 0;
    }
    case WM_DPICHANGED: {
        RECT* r = reinterpret_cast<RECT*>(lp);
        SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        D2DWindow::OnMessage(msg, wp, lp);
        LayoutChildren();
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (lp && wcscmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0 && Cfg().theme == 0) ApplyTheme();
        break;
    case WM_SETFOCUS: SetFocus(Active().List().hwnd()); return 0;
    case WM_ACTIVATE:
        Invalidate();
        if (LOWORD(wp) != WA_INACTIVE && !Active().Address().Editing()) SetFocus(Active().List().hwnd());
        return 0;
    case WM_MOUSEMOVE: {
        float x = Dip(GET_X_LPARAM(lp)), y = Dip(GET_Y_LPARAM(lp));
        if (capHover_ != -1) { capHover_ = -1; Invalidate(); }
        if (draggingSplit_) {
            Cfg().split = std::clamp(x / ClientW(), 0.15f, 0.85f);
            LayoutChildren();
            return 0;
        }
        D2D1_RECT_F mb = MenuBtnRect();
        bool hm = x >= mb.left && x <= mb.right && y >= mb.top && y <= mb.bottom;
        int hs = -1;
        for (int i = 0; i < 6; ++i) {
            if (!StatusBtnVisible(i)) continue;
            D2D1_RECT_F r = StatusBtnRect(i);
            if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) hs = i;
        }
        bool ht = toastUndo_ && toastRect_.right > toastRect_.left && x >= toastRect_.left && x < toastRect_.right && y >= toastRect_.top && y < toastRect_.bottom;
        if (hm != hoverMenu_ || hs != hoverStatus_ || ht != hoverToast_) { hoverMenu_ = hm; hoverStatus_ = hs; hoverToast_ = ht; Invalidate(); }
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (hoverMenu_ || hoverStatus_ >= 0 || hoverToast_) { hoverMenu_ = false; hoverStatus_ = -1; hoverToast_ = false; Invalidate(); }
        return 0;
    case WM_LBUTTONDOWN: {
        float x = Dip(GET_X_LPARAM(lp)), y = Dip(GET_Y_LPARAM(lp));
        D2D1_RECT_F mb = MenuBtnRect();
        if (x >= mb.left && x <= mb.right && y >= mb.top && y <= mb.bottom) {
            POINT pt{PxI(mb.left), PxI(mb.top) - PxI(2)};
            ClientToScreen(hwnd_, &pt);
            ShowAppMenu(pt);
            return 0;
        }
        for (int i = 0; i < 6; ++i) {
            if (!StatusBtnVisible(i)) continue;
            D2D1_RECT_F r = StatusBtnRect(i);
            if (x < r.left || x >= r.right || y < r.top || y >= r.bottom) continue;
            TabState* at = Active().Active();
            if (i == 4 || i == 5) SetView(i == 4 ? 1 : 0);
            else if (i == 0) ToggleQuickView();
            else if (i == 1) {
                POINT pt{PxI(r.left), PxI(r.top) - PxI(2)};
                ClientToScreen(hwnd_, &pt);
                ShowQuickMenu(pt, {}, true);
            } else if (i == 2) Undo();
            else if (i == 3 && at && !IsDrivesPath(at->path)) ToggleFavorite(at->path);
            SetFocus(Active().List().hwnd());
            Invalidate();
            return 0;
        }
        if (toastUndo_ && toastRect_.right > toastRect_.left && x >= toastRect_.left && x < toastRect_.right && y >= toastRect_.top &&
            y < toastRect_.bottom) {
            toastText_.clear();
            toastUndo_ = false;
            Undo();
            SetFocus(Active().List().hwnd());
            return 0;
        }
        if (Cfg().dual) {
            D2D1_RECT_F sp = SplitterRect();
            if (x >= sp.left - 2 && x <= sp.right + 2 && y >= TabH() && y < sp.bottom) { draggingSplit_ = true; SetCapture(hwnd_); }
        }
        return 0;
    }
    case WM_LBUTTONUP: if (draggingSplit_) { draggingSplit_ = false; ReleaseCapture(); } return 0;
    case WM_LBUTTONDBLCLK: {
        float x = Dip(GET_X_LPARAM(lp)), y = Dip(GET_Y_LPARAM(lp));
        D2D1_RECT_F sp = SplitterRect();
        if (Cfg().dual && x >= sp.left - 2 && x <= sp.right + 2 && y >= TabH()) { Cfg().split = 0.5f; LayoutChildren(); }
        return 0;
    }
    case WM_SETCURSOR:
        if ((HWND)wp == hwnd_ && LOWORD(lp) == HTCLIENT && (hoverToast_ || hoverStatus_ >= 0 || hoverMenu_)) {
            SetCursor(LoadCursor(nullptr, IDC_HAND));
            return TRUE;
        }
        if (LOWORD(lp) == HTCLIENT && Cfg().dual) {
            POINT pt; GetCursorPos(&pt); ScreenToClient(hwnd_, &pt);
            D2D1_RECT_F sp = SplitterRect();
            float x = Dip(pt.x), y = Dip(pt.y);
            if (x >= sp.left - 2 && x <= sp.right + 2 && y >= TabH() && y < sp.bottom) { SetCursor(LoadCursor(nullptr, IDC_SIZEWE)); return TRUE; }
        }
        break;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_KEYMENU && lp == 0) {
            D2D1_RECT_F mb = MenuBtnRect();
            POINT pt{PxI(mb.left), PxI(mb.top) - PxI(2)};
            ClientToScreen(hwnd_, &pt);
            ShowAppMenu(pt);
            return 0;
        }
        break;
    case WM_HOTKEY: if (wp == 1) ToggleMain(); return 0;
    case WM_APP_TRAY:
        if (LOWORD(lp) == WM_LBUTTONUP || LOWORD(lp) == WM_LBUTTONDBLCLK) ShowMain();
        else if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) TrayMenu();
        return 0;
    case WM_APP_DIRLOADED: {
        auto* L = reinterpret_cast<Listing*>(lp);
        if (wp < 2) panes_[wp]->OnLoaded(L); else delete L;
        return 0;
    }
    case WM_APP_DIRCHANGED:
        if (wp < 2) SetTimer(hwnd_, 100 + wp, 180, nullptr); // 짧은 시간에 여러 번 와도 한 번만 다시 읽음
        return 0;
    case WM_TIMER:
        if (wp == 100 || wp == 101) { KillTimer(hwnd_, wp); panes_[wp - 100]->OnDirChanged(); }
        else if (wp == 77) { ops_.Tick(); Invalidate(); }
        else if (wp == 78) { KillTimer(hwnd_, 78); toastText_.clear(); toastUndo_ = false; hoverToast_ = false; Invalidate(); }
        return 0;
    case WM_APP_OPS_CALL: ops_.OnCall(lp); return 0;
    case WM_APP_OPS_DONE: ops_.OnDone(lp); Invalidate(); return 0;
    case WM_APP_QM_DONE: OnQuickMenuDone(reinterpret_cast<qm::OpResult*>(lp)); return 0;
    case WM_CLOSE:
        if (quitting_) break;
        if (!trayAdded_) { Quit(); return 0; } // 트레이가 없으면 숨기지 않고 끝냄 (다시 열 방법이 없으므로)
        if (qv_) qv_->Close();
        SaveState();
        ShowWindow(hwnd_, SW_HIDE);
        if (!Cfg().trayTipShown) {
            nid_.uFlags = NIF_INFO;
            wcscpy_s(nid_.szInfoTitle, L"깃털 탐색기는 계속 실행 중");
            wcscpy_s(nid_.szInfo, L"Ctrl+Alt+E로 바로 다시 열 수 있음. 끝내려면 트레이 아이콘을 오른쪽 클릭.");
            nid_.dwInfoFlags = NIIF_INFO;
            Shell_NotifyIconW(NIM_MODIFY, &nid_);
            nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
            Cfg().trayTipShown = true;
            Cfg().Save();
        }
        return 0;
    case WM_QUERYENDSESSION: SaveState(); return TRUE;
    case WM_ENDSESSION:
        // 윈도 종료·설치 프로그램(재시작 관리자)이 닫기를 요청함
        if (wp) Quit(true);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return D2DWindow::OnMessage(msg, wp, lp);
}

// ── 화면 확인용 그림 (CI에서 실행) ──
static void WriteSample(const std::wstring& path, size_t size) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    std::string data(size, 'x');
    DWORD w = 0;
    WriteFile(h, data.data(), (DWORD)data.size(), &w, nullptr);
    CloseHandle(h);
}

// 화면 확인용 견본 그림 (하늘·해·산) — 24비트 BMP를 직접 씀
static void WriteSampleBmp(const std::wstring& path, int W, int H) {
    int stride = (W * 3 + 3) & ~3;
    std::vector<BYTE> px((size_t)stride * H);
    for (int y = 0; y < H; ++y) {
        int fy = H - 1 - y;   // 아래부터 저장
        for (int x = 0; x < W; ++x) {
            double t = (double)y / H;
            int r = (int)(120 + 110 * t), g = (int)(170 + 60 * t), b = (int)(240 - 20 * t);
            double dx = x - W * 0.72, dy = y - H * 0.30;
            if (dx * dx + dy * dy < (H * 0.11) * (H * 0.11)) { r = 255; g = 214; b = 102; }
            double m1 = H * (0.62 + 0.10 * std::sin(x * 0.006)), m2 = H * (0.74 + 0.06 * std::sin(x * 0.011 + 1.3));
            if (y > m1) { r = 74; g = 140; b = 110; }
            if (y > m2) { r = 49; g = 110; b = 84; }
            BYTE* p = &px[(size_t)fy * stride + x * 3];
            p[0] = (BYTE)b; p[1] = (BYTE)g; p[2] = (BYTE)r;
        }
    }
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{};
    ih.biSize = sizeof(ih); ih.biWidth = W; ih.biHeight = H; ih.biPlanes = 1; ih.biBitCount = 24; ih.biSizeImage = (DWORD)px.size();
    fh.bfType = 0x4D42; fh.bfOffBits = sizeof(fh) + sizeof(ih); fh.bfSize = fh.bfOffBits + (DWORD)px.size();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(h, &fh, sizeof(fh), &w, nullptr);
    WriteFile(h, &ih, sizeof(ih), &w, nullptr);
    WriteFile(h, px.data(), (DWORD)px.size(), &w, nullptr);
    CloseHandle(h);
}

static void WriteUtf8(const std::wstring& path, const std::wstring& text) {
    int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), s.data(), n, nullptr, nullptr);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(h, s.data(), (DWORD)s.size(), &w, nullptr);
    CloseHandle(h);
}

// 견본 PDF (2쪽, 글자·색 상자) — 오프셋 표를 계산해 바르게 씀
static void WriteSamplePdf(const std::wstring& path) {
    std::string c1 = "0.19 0.51 0.96 rg 50 690 495 100 re f BT /F1 30 Tf 1 1 1 rg 72 728 Td (Feather Explorer) Tj ET "
                     "BT /F1 15 Tf 0.2 0.22 0.25 rg 50 640 Td (Quick View: PDF pages rendered by the built-in Windows engine) Tj ET "
                     "0.93 0.95 0.98 rg 50 300 495 300 re f 0.98 0.84 0.4 rg 120 380 140 140 re f 0.29 0.55 0.43 rg 320 380 160 90 re f "
                     "BT /F1 12 Tf 0.45 0.48 0.52 rg 50 260 Td (Page 1 of 2) Tj ET";
    std::string c2 = "0.29 0.55 0.43 rg 50 690 495 100 re f BT /F1 28 Tf 1 1 1 rg 72 728 Td (Page 2) Tj ET "
                     "BT /F1 14 Tf 0.2 0.22 0.25 rg 50 640 Td (Scroll with the mouse wheel to move between pages.) Tj ET";
    std::vector<std::string> objs = {
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R 5 0 R] /Count 2 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Contents 4 0 R /Resources << /Font << /F1 7 0 R >> >> >>",
        "<< /Length " + std::to_string(c1.size()) + " >>\nstream\n" + c1 + "\nendstream",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Contents 6 0 R /Resources << /Font << /F1 7 0 R >> >> >>",
        "<< /Length " + std::to_string(c2.size()) + " >>\nstream\n" + c2 + "\nendstream",
        "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"};
    std::string out = "%PDF-1.4\n";
    std::vector<size_t> off;
    for (size_t i = 0; i < objs.size(); ++i) {
        off.push_back(out.size());
        out += std::to_string(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n";
    }
    size_t xref = out.size();
    out += "xref\n0 " + std::to_string(objs.size() + 1) + "\n0000000000 65535 f \n";
    for (size_t o : off) { char b[32]; snprintf(b, sizeof(b), "%010zu 00000 n \n", o); out += b; }
    out += "trailer\n<< /Size " + std::to_string(objs.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(h, out.data(), (DWORD)out.size(), &w, nullptr);
    CloseHandle(h);
}

// 견본 ZIP (압축하지 않은 형식, 이름은 UTF-8 표시)
static void WriteSampleZip(const std::wstring& path, const std::vector<std::pair<std::wstring, std::string>>& entries) {
    auto p16 = [](std::string& b, uint16_t v) { b.push_back((char)(v & 0xFF)); b.push_back((char)(v >> 8)); };
    auto p32 = [&](std::string& b, uint32_t v) { p16(b, (uint16_t)(v & 0xFFFF)); p16(b, (uint16_t)(v >> 16)); };
    std::string out, cd;
    for (auto& [wname, data] : entries) {
        int n = WideCharToMultiByte(CP_UTF8, 0, wname.c_str(), (int)wname.size(), nullptr, 0, nullptr, nullptr);
        std::string name(n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, wname.c_str(), (int)wname.size(), name.data(), n, nullptr, nullptr);
        uint32_t o = (uint32_t)out.size();
        p32(out, 0x04034b50); p16(out, 20); p16(out, 0x800); p16(out, 0); p16(out, 0x6000); p16(out, 0x5D87);
        p32(out, 0); p32(out, (uint32_t)data.size()); p32(out, (uint32_t)data.size()); p16(out, (uint16_t)name.size()); p16(out, 0);
        out += name; out += data;
        p32(cd, 0x02014b50); p16(cd, 20); p16(cd, 20); p16(cd, 0x800); p16(cd, 0); p16(cd, 0x6000); p16(cd, 0x5D87);
        p32(cd, 0); p32(cd, (uint32_t)data.size()); p32(cd, (uint32_t)data.size()); p16(cd, (uint16_t)name.size());
        p16(cd, 0); p16(cd, 0); p16(cd, 0); p16(cd, 0); p32(cd, 0); p32(cd, o);
        cd += name;
    }
    uint32_t co = (uint32_t)out.size();
    out += cd;
    p32(out, 0x06054b50); p16(out, 0); p16(out, 0); p16(out, (uint16_t)entries.size()); p16(out, (uint16_t)entries.size());
    p32(out, (uint32_t)cd.size()); p32(out, co); p16(out, 0);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(h, out.data(), (DWORD)out.size(), &w, nullptr);
    CloseHandle(h);
}

// 견본 음악 (1.5초 라 음, WAV)
static void WriteSampleWav(const std::wstring& path) {
    const int rate = 44100, n = rate * 3 / 2;
    std::string pcm(n * 2, '\0');
    for (int i = 0; i < n; ++i) {
        double env = std::min(1.0, std::min(i, n - i) / 2000.0);
        int16_t v = (int16_t)(std::sin(2 * 3.14159265358979 * 440.0 * i / rate) * 9000 * env);
        pcm[i * 2] = (char)(v & 0xFF);
        pcm[i * 2 + 1] = (char)((v >> 8) & 0xFF);
    }
    std::string h = "RIFF";
    auto p32 = [&](uint32_t v) { for (int k = 0; k < 4; ++k) h.push_back((char)((v >> (k * 8)) & 0xFF)); };
    auto p16 = [&](uint16_t v) { h.push_back((char)(v & 0xFF)); h.push_back((char)(v >> 8)); };
    p32(36 + (uint32_t)pcm.size()); h += "WAVEfmt "; p32(16); p16(1); p16(1); p32(rate); p32(rate * 2); p16(2); p16(16);
    h += "data"; p32((uint32_t)pcm.size());
    h += pcm;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(f, h.data(), (DWORD)h.size(), &w, nullptr);
    CloseHandle(f);
}

void MainWindow::RunShots(const std::wstring& dir) {
    shotMode_ = true;
    CreateDirectoryW(dir.c_str(), nullptr);
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring root = util::Join(tmp, L"깃털 탐색기 견본");
    CreateDirectoryW(root.c_str(), nullptr);
    for (auto n : {L"2026 사업계획", L"보고서", L"사진", L"공유 문서"}) CreateDirectoryW(util::Join(root, n).c_str(), nullptr);
    struct F { const wchar_t* n; size_t s; } files[] = {
        {L"사업계획서_최종.hwpx", 482113}, {L"회의록 12월.docx", 38212}, {L"예산표.xlsx", 21877}, {L"발표자료.pptx", 2412033},
        {L"깃털이.png", 182230}, {L"읽어 보기.txt", 1290}, {L"설치 파일.msi", 4120331}, {L"계약서 스캔.pdf", 902331}};
    for (auto& f : files) WriteSample(util::Join(root, f.n), f.s);
    WriteSampleBmp(util::Join(root, L"깃털이 풍경.bmp"), 1200, 760);
    WriteUtf8(util::Join(root, L"설정.json"),
              L"{\n  \"이름\": \"깃털 탐색기\",\n  \"버전\": \"0.3\",\n  \"미리보기\": {\n    \"단축키\": \"Space\",\n"
              L"    \"퀵메뉴\": \"Shift\",\n    \"지원\": [\"그림\", \"PDF\", \"한글\", \"동영상\", \"ZIP\"]\n  },\n"
              L"  \"가볍게\": true,\n  \"빠르게\": true\n}\n");
    WriteSamplePdf(util::Join(root, L"안내서.pdf"));
    WriteSampleZip(util::Join(root, L"자료 묶음.zip"), {{L"보고서/", ""}, {L"보고서/1분기 실적.hwpx", std::string(48213, 'x')},
                                                       {L"보고서/2분기 실적.hwpx", std::string(51102, 'x')}, {L"사진/", ""},
                                                       {L"사진/깃털이.png", std::string(182230, 'x')}, {L"읽어 보기.txt", "hello"}});
    WriteSampleWav(util::Join(root, L"알림음.wav"));
    std::wstring pics = util::Join(root, L"사진");
    for (int i = 1; i <= 14; ++i) WriteSample(util::Join(pics, L"IMG_20261" + std::to_wstring(100 + i) + L".jpg"), 1800000 + i * 33331);

    // 기본 배치(탐색기형 · 한 창)로 찍음. 간결형·두 창은 뒤에서 따로
    Cfg().dual = false;
    Cfg().layout = 0;
    Cfg().showNav = true;
    Cfg().split = 0.5f;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTOPRIMARY), &mi);
    int ww = std::min(PxI(1180), (int)(mi.rcWork.right - mi.rcWork.left) - 20);
    int wh = std::min(PxI(700), (int)(mi.rcWork.bottom - mi.rcWork.top) - 20);
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetWindowPos(hwnd_, HWND_TOP, mi.rcWork.left + 10, mi.rcWork.top + 10, ww, wh, SWP_SHOWWINDOW);
    SetForegroundWindow(hwnd_);
    LayoutChildren();
    panes_[0]->Navigate(root);
    panes_[1]->Navigate(pics);
    if (TabState* t = panes_[0]->Active()) t->viewMode = 1;
    if (TabState* t = panes_[1]->Active()) t->viewMode = 0;
    panes_[0]->NewTab(kDrivesPath, false);
    Pump(1500);
    if (TabState* t = panes_[0]->Active()) {
        for (size_t i = 0; i < t->items.size(); ++i) if (i == 5 || i == 6) t->items[i].selected = true;
        t->focus = 6;
        panes_[0]->List().OnItemsChanged();
    }
    SetActive(0);
    SetFocus(Active().List().hwnd());
    Pump(600);
    CaptureWindowPng(hwnd_, util::Join(dir, L"1-main-light.png"));

    Cfg().theme = 2;
    ApplyTheme();
    Pump(700);
    CaptureWindowPng(hwnd_, util::Join(dir, L"2-main-dark.png"));

    // 명령 줄의 ⋯ (더 보기) 메뉴
    POINT pt = Active().Commands().AnchorOf(kCmdMore);
    ui::ShotMenu(hwnd_, pt, AppMenuItems(), false, util::Join(dir, L"3-menu-dark.png"));

    Cfg().theme = 1;
    ApplyTheme();
    Pump(500);
    ui::ShotMenu(hwnd_, pt, AppMenuItems(), false, util::Join(dir, L"4-menu-light.png"));

    ops::ConflictInfo ci;
    ci.src = util::Join(pics, L"IMG_202611101.jpg");
    ci.dst = util::Join(root, L"사업계획서_최종.hwpx");
    ci.srcSize = 482991; ci.dstSize = 482113;
    GetSystemTimeAsFileTime(&ci.srcTime);
    ci.dstTime = ci.srcTime; ci.dstTime.dwHighDateTime -= 20;
    ui::DialogSpec cs = ui::ConflictSpec(ci, ops::Kind::Copy);
    ui::ShotDialog(hwnd_, cs, util::Join(dir, L"5-conflict.png"));

    ui::DialogSpec ds;
    ds.emoji = L"1F5D1";
    ds.title = L"영구 삭제할까요?";
    ds.body = L"'계약서 스캔.pdf'을(를) 휴지통을 거치지 않고 지움.\n지운 뒤에는 되살릴 수 없음.";
    ds.buttons = {{2, L"아니요"}, {1, L"영구 삭제", ui::BtnStyle::Danger}};
    ds.defaultId = 2; ds.cancelId = 2;
    ui::ShotDialog(hwnd_, ds, util::Join(dir, L"6-confirm.png"));

    Cfg().theme = 2;
    ApplyTheme();
    ui::DialogSpec fs;
    fs.emoji = L"26A0";
    fs.title = L"일부 항목을 복사하지 못함";
    fs.body = L"2개 항목을 처리하지 못함. 처리하지 못한 원본은 그대로 남아 있음.";
    fs.detail = root + L"\\발표자료.pptx\n  → 다른 프로세스가 파일을 사용 중이기 때문에 프로세스가 액세스할 수 없습니다. (32)\n" + root +
                L"\\설치 파일.msi\n  → 디스크 공간이 부족합니다. (112)";
    fs.buttons = {{2, L"목록 복사"}, {1, L"닫기", ui::BtnStyle::Primary}};
    fs.defaultId = fs.cancelId = 1;
    ui::ShotDialog(hwnd_, fs, util::Join(dir, L"7-failures-dark.png"));

    // 빠른 거르기 (초성) + 끝난 일 알림
    Cfg().theme = 1;
    ApplyTheme();
    SetActive(0);
    panes_[0]->ActivateTab(0);
    Pump(300);
    panes_[0]->Address().BeginFilter();
    if (HWND e = FindWindowExW(panes_[0]->Address().hwnd(), nullptr, L"EDIT", nullptr)) SetWindowTextW(e, L"ㅅㅇ");
    Pump(300);
    SetFocus(panes_[0]->List().hwnd());
    Toast(L"2705", L"3개 항목을 복사함");
    Pump(600);
    CaptureWindowPng(hwnd_, util::Join(dir, L"8-filter-light.png"));
    panes_[0]->SetFilter(L"");

    // 내 PC 첫 화면: 즐겨찾기 → 자주 쓰는 폴더 → 드라이브
    ToggleFavorite(root);
    panes_[0]->ActivateTab(1);
    Pump(900);
    SetFocus(panes_[0]->List().hwnd());
    Pump(300);
    CaptureWindowPng(hwnd_, util::Join(dir, L"9-mypc-light.png"));

    // 미리보기 (Space): 그림 → 코드(어두운 테마) → 퀵메뉴
    auto focusName = [&](const wchar_t* n) {
        TabState* t = panes_[0]->Active();
        if (!t) return;
        for (auto& e : t->items) e.selected = false;
        for (int i = 0; i < (int)t->items.size(); ++i)
            if (t->items[i].name == n) { t->focus = t->anchor = i; t->items[i].selected = true; }
        panes_[0]->List().OnItemsChanged();
    };
    panes_[0]->ActivateTab(0);
    SetActive(0);
    Pump(600);
    focusName(L"깃털이 풍경.bmp");
    ToggleQuickView();
    Pump(1500);
    if (qv_ && qv_->hwnd()) CaptureWindowPng(qv_->hwnd(), util::Join(dir, L"10-quickview-image.png"));
    Cfg().theme = 2;
    ApplyTheme();
    focusName(L"설정.json");
    UpdateQuickView();
    Pump(1000);
    if (qv_ && qv_->hwnd()) CaptureWindowPng(qv_->hwnd(), util::Join(dir, L"11-quickview-code-dark.png"));
    Cfg().theme = 1;
    ApplyTheme();
    focusName(L"깃털이 풍경.bmp");
    UpdateQuickView();
    Pump(800);
    if (qv_ && qv_->hwnd())
        ui::ShotMenu(hwnd_, qv_->MenuAnchor(), QuickMenuItems({util::Join(root, L"깃털이 풍경.bmp")}), false, util::Join(dir, L"12-quickmenu.png"));
    // PDF·ZIP·음악 미리보기
    focusName(L"안내서.pdf");
    UpdateQuickView();
    Pump(2500);
    if (qv_ && qv_->hwnd()) CaptureWindowPng(qv_->hwnd(), util::Join(dir, L"13-quickview-pdf.png"));
    focusName(L"자료 묶음.zip");
    UpdateQuickView();
    Pump(900);
    if (qv_ && qv_->hwnd()) CaptureWindowPng(qv_->hwnd(), util::Join(dir, L"14-quickview-zip.png"));
    focusName(L"알림음.wav");
    UpdateQuickView();
    Pump(1200);
    if (qv_ && qv_->hwnd()) CaptureWindowPng(qv_->hwnd(), util::Join(dir, L"15-quickview-music.png"));
    // 전체 화면: 미리보기가 반대편 창 자리에 붙고, 상태 줄 단추 설명이 보이는 모습
    focusName(L"깃털이 풍경.bmp");
    UpdateQuickView();
    SetForegroundWindow(hwnd_);
    cmdHint_ = CommandHint(kCmdPreview);
    Invalidate();
    Pump(1200);
    CaptureWindowPng(hwnd_, util::Join(dir, L"16-preview-docked.png"), true);
    cmdHint_.clear();
    if (qv_) qv_->Close();
    // 설정 창 · 처음 한 번 묻는 Win+E 질문
    ShowSettings(util::Join(dir, L"19-settings.png"));
    {
        ui::DialogSpec q = DefaultQuestion();
        ui::ShotDialog(hwnd_, q, util::Join(dir, L"20-ask-default.png"));
    }
    // 화면 배치 비교: 간결형 두 창 · 탐색기형 두 창
    Cfg().dual = true;
    Cfg().layout = 1;
    for (auto& p : panes_) p->Address().Invalidate();
    LayoutChildren();
    SetActive(0);
    SetFocus(Active().List().hwnd());
    Pump(800);
    CaptureWindowPng(hwnd_, util::Join(dir, L"17-compact-dual.png"));
    Cfg().layout = 0;
    for (auto& p : panes_) p->Address().Invalidate();
    LayoutChildren();
    Pump(800);
    CaptureWindowPng(hwnd_, util::Join(dir, L"18-explorer-dual.png"));
    // 눈이 편하게: 글자 150% · 맑은 고딕 (한 창) → 보기 ▾ 메뉴 · 글꼴 고르기 · 설정 창
    Cfg().dual = false;
    LayoutChildren();
    SetZoom(150, false);
    SetBodyFontChoice(L"Malgun Gothic");
    SetActive(0);
    panes_[0]->ActivateTab(0);
    SetFocus(Active().List().hwnd());
    Toast(L"1F453", L"글자 크기 150% · Ctrl+0은 보통");
    Pump(900);
    CaptureWindowPng(hwnd_, util::Join(dir, L"21-text-150.png"));
    pt = Active().Commands().AnchorOf(kCmdView);
    ui::ShotMenu(hwnd_, pt, ViewMenuItems(), false, util::Join(dir, L"22-view-menu-150.png"));
    ui::ShotMenu(hwnd_, pt, FontMenuItems(), false, util::Join(dir, L"23-font-menu.png"), 460.f);
    ShowSettings(util::Join(dir, L"24-settings-150.png"));
    SetZoom(100, false);
    SetBodyFontChoice(L"");
    Cfg().theme = 0;
}
