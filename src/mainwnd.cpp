#include "mainwnd.h"
#include "util.h"
#include "settings.h"
#include "integration.h"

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

MainWindow::MainWindow() {
    panes_[0] = std::make_unique<Pane>(0, this);
    panes_[1] = std::make_unique<Pane>(1, this);
    g_main = this;
}

MainWindow::~MainWindow() {
    RemoveTray();
    if (ipc_) DestroyWindow(ipc_);
    g_main = nullptr;
}

bool MainWindow::Create(bool startHidden) {
    Settings& s = Cfg();
    if (!CreateTop(APP_NAME, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, 0, nullptr, s.x, s.y, s.w, s.h)) return false;
    fStatus_ = Format(12.f);
    fStatusB_ = Format(12.f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    ops_.Init(hwnd_);
    for (auto& p : panes_) if (!p->Create(hwnd_)) return false;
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
    // Win+E 연결 상태를 설정과 맞춤 (프로그램 위치가 바뀌었을 수 있음)
    if (s.winEHook) integration::SetWinEHook(true);

    LayoutChildren();
    SetActive(active_);
    if (!startHidden) {
        ShowWindow(hwnd_, s.maximized ? SW_SHOWMAXIMIZED : SW_SHOW);
        SetFocus(Active().List().hwnd());
    }
    return true;
}

// ── 배치 ──
D2D1_RECT_F MainWindow::SplitterRect() const {
    float W = ClientW(), H = ClientH() - StatusH();
    float x = (W - 5) * Cfg().split;
    return D2D1::RectF(x, 0, x + 5, H);
}

D2D1_RECT_F MainWindow::MenuBtnRect() const {
    float H = ClientH();
    return D2D1::RectF(4, H - StatusH() + 3, 34, H - 3);
}

void MainWindow::LayoutChildren() {
    if (!hwnd_) return;
    RECT rc;
    GetClientRect(hwnd_, &rc);
    int W = rc.right, H = rc.bottom - PxI(StatusH());
    if (Cfg().dual) {
        D2D1_RECT_F sp = SplitterRect();
        int sx = PxI(sp.left), sw = PxI(5);
        panes_[0]->Layout(0, 0, sx, H);
        panes_[1]->Layout(sx + sw, 0, W - sx - sw, H);
        panes_[0]->Show(true);
        panes_[1]->Show(true);
    } else {
        Pane& a = *panes_[active_];
        Pane& b = *panes_[1 - active_];
        a.Layout(0, 0, W, H);
        a.Show(true);
        b.Show(false);
    }
    Invalidate();
}

void MainWindow::OnPaint(ID2D1DeviceContext*) {
    const auto& c = C();
    float W = ClientW(), H = ClientH();
    if (Cfg().dual) {
        D2D1_RECT_F sp = SplitterRect();
        Fill(sp, c.bgBar);
        LineV(sp.left + 2.5f, 0, sp.bottom, c.line);
    }
    // 상태 줄
    float top = H - StatusH();
    Fill(D2D1::RectF(0, top, W, H), c.bgBar);
    LineH(0, W, top + 0.5f, c.line);
    D2D1_RECT_F mb = MenuBtnRect();
    if (hoverMenu_) FillRound(mb, 6, 0xE3E7EB);
    for (int i = 0; i < 3; ++i) LineH(mb.left + 9, mb.right - 9, (mb.top + mb.bottom) / 2 - 5 + i * 5, c.text2, 1.4f);

    Pane& p = Active();
    TabState* t = p.Active();
    std::wstring left, right;
    if (t) {
        int dirs = 0, files = 0;
        uint64_t bytes = 0;
        for (auto& e : t->items) { if (e.isDir()) ++dirs; else { ++files; bytes += e.size; } }
        if (IsDrivesPath(t->path)) left = L"드라이브 " + std::to_wstring(t->items.size()) + L"개";
        else left = L"폴더 " + std::to_wstring(dirs) + L" · 파일 " + std::to_wstring(files) + L" (" + util::FormatSize(bytes) + L")";
        int sel = p.List().SelectedCount();
        if (sel > 0) {
            left += L"    선택 " + std::to_wstring(sel) + L"개";
            uint64_t sb = p.List().SelectedBytes();
            if (sb) left += L" (" + util::FormatSize(sb) + L")";
        }
        if (!IsDrivesPath(t->path)) {
            // 남은 공간은 몇 초에 한 번만 다시 읽음 (네트워크 드라이브에서 화면이 멈추지 않도록)
            static std::wstring cachePath, cacheText;
            static ULONGLONG cacheTick = 0;
            if (cachePath != t->path || GetTickCount64() - cacheTick > 5000) {
                cachePath = t->path;
                cacheTick = GetTickCount64();
                cacheText.clear();
                if (GetDriveTypeW(util::VolumeRoot(t->path).c_str()) != DRIVE_REMOTE) {
                    ULARGE_INTEGER fr{}, tot{};
                    std::wstring root = util::VolumeRoot(t->path);
                    if (GetDiskFreeSpaceExW(root.c_str(), &fr, &tot, nullptr))
                        cacheText = root.substr(0, 2) + L" " + util::FormatSize(fr.QuadPart) + L" 남음 (총 " + util::FormatSize(tot.QuadPart) + L")";
                }
            }
            right = cacheText;
        }
    }
    if (ops_.Busy()) right = L"작업 진행 중    " + right;
    Text(left, fStatus_.Get(), D2D1::RectF(44, top, W * 0.65f, H), c.text2);
    Text(right, fStatus_.Get(), D2D1::RectF(W * 0.5f, top, W - 12, H), c.text3, DWRITE_TEXT_ALIGNMENT_TRAILING);
}

void MainWindow::SetActive(int i) {
    if (!Cfg().dual) i = active_;
    active_ = i;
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
void MainWindow::PaneActivated(Pane* p) { if (p->Id() != active_) SetActive(p->Id()); }
void MainWindow::PaneChanged(Pane* p) { if (p->Id() == active_) UpdateTitle(); Invalidate(); }
void MainWindow::ListActivated(FileList* l) { PaneActivated(PaneOf(l)); }
bool MainWindow::ListIsActive(FileList* l) { return &Active().List() == l; }
void MainWindow::ListSelectionChanged(FileList*) { Invalidate(); }

std::vector<std::wstring> MainWindow::SelectedPaths(Pane& p) {
    std::vector<std::wstring> v;
    for (int i : p.List().SelectedIndexes()) v.push_back(p.List().FullPath(i));
    return v;
}

void MainWindow::OpenEntry(Pane& p, int index, bool newTab) {
    TabState* t = p.Active();
    if (!t || index < 0 || index >= (int)t->items.size()) return;
    const Entry& e = t->items[index];
    std::wstring full = p.List().FullPath(index);
    std::wstring target;
    if (e.isDir()) target = full;
    else if (util::Lower(util::Extension(e.name)) == L"lnk") target = shell::ResolveLinkToFolder(full);
    if (target.empty()) { shell::Open(hwnd_, full); return; }
    if (newTab) p.NewTab(target, false);
    else p.Navigate(target);
}

void MainWindow::ListOpen(FileList* l, int index) { OpenEntry(*PaneOf(l), index, false); }
void MainWindow::ListOpenNewTab(FileList* l, int index) {
    Pane& p = *PaneOf(l);
    TabState* t = p.Active();
    if (t && index >= 0 && index < (int)t->items.size() && t->items[index].isDir()) OpenEntry(p, index, true);
}

bool MainWindow::ListKey(FileList* l, UINT vk, bool ctrl, bool shift, bool alt) {
    Pane& p = *PaneOf(l);
    FileList& L = p.List();
    TabState* t = p.Active();
    if (!t) return false;
    bool none = !ctrl && !shift && !alt;
    // 탭
    if (ctrl && !alt && vk == 'T') { p.NewTab(p.Path()); return true; }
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
    if (ctrl && vk == VK_RETURN) { for (int i : L.SelectedIndexes()) ListOpenNewTab(l, i); return true; }
    // 파일 작업
    if (none && vk == VK_F2) { L.BeginRename(t->focus); return true; }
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
    if (alt && vk == VK_RETURN) { auto v = SelectedPaths(p); if (!v.empty()) shell::ShowProperties(hwnd_, v); return true; }
    // 보기
    if (ctrl && !shift && vk == 'H') { ToggleHidden(); return true; }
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
    shell::Ctx r = shell::Ctx::None;
    if (onItem) {
        auto idx = l->SelectedIndexes();
        std::vector<std::wstring> paths;
        for (int i : idx) paths.push_back(l->FullPath(i));
        bool singleFolder = idx.size() == 1 && t->items[idx[0]].isDir();
        r = shell::ItemMenu(l->hwnd(), paths, pt, extended, singleFolder);
        switch (r) {
        case shell::Ctx::Open: OpenEntry(p, idx[0], false); break;
        case shell::Ctx::OpenNewTab: OpenEntry(p, idx[0], true); break;
        case shell::Ctx::Rename: l->BeginRename(t->focus); break;
        case shell::Ctx::Delete: DeleteSelected(GetKeyState(VK_SHIFT) < 0); break;
        case shell::Ctx::Cut: ClipboardPut(true); break;
        case shell::Ctx::Copy: ClipboardPut(false); break;
        case shell::Ctx::CopyTo: CopyMoveToFolder(false); break;
        case shell::Ctx::MoveTo: CopyMoveToFolder(true); break;
        default: break;
        }
    } else if (!IsDrivesPath(t->path)) {
        r = shell::BackgroundMenu(l->hwnd(), t->path, pt, extended);
        if (r == shell::Ctx::Paste) Paste();
        else if (r == shell::Ctx::NewFolder) NewFolder();
    }
}

void MainWindow::ListRename(FileList* l, int index, const std::wstring& newNameRaw) {
    Pane& p = *PaneOf(l);
    TabState* t = p.Active();
    if (!t || index < 0 || index >= (int)t->items.size()) return;
    std::wstring newName = util::Trim(newNameRaw);
    std::wstring why = util::ValidateName(newName);
    if (!why.empty()) { ui::Info(hwnd_, L"이름을 바꿀 수 없습니다", why, true); l->BeginRename(index); return; }
    std::wstring from = l->FullPath(index), to = util::Join(t->path, newName);
    bool caseOnly = CompareStringOrdinal(from.c_str(), -1, to.c_str(), -1, TRUE) == CSTR_EQUAL;
    if (!caseOnly && GetFileAttributesW(util::LongPath(to).c_str()) != INVALID_FILE_ATTRIBUTES) {
        ui::Info(hwnd_, L"같은 이름이 이미 있습니다", L"'" + newName + L"'은(는) 이 폴더에 이미 있습니다. 다른 이름을 입력해 주세요.", true);
        l->BeginRename(index);
        return;
    }
    // 확장자를 바꾸면 알림 (파일이 열리지 않을 수 있음)
    const Entry& e = t->items[index];
    if (!e.isDir() && util::Lower(util::Extension(e.name)) != util::Lower(util::Extension(newName)) && !util::Extension(e.name).empty()) {
        if (!ui::Confirm(hwnd_, L"확장자를 바꿀까요?", L"확장자를 바꾸면 파일이 제대로 열리지 않을 수 있습니다.\n" + e.name + L" → " + newName, L"바꾸기", false)) {
            l->BeginRename(index);
            return;
        }
    }
    if (!MoveFileExW(util::LongPath(from).c_str(), util::LongPath(to).c_str(), 0)) {
        ui::Info(hwnd_, L"이름을 바꾸지 못했습니다", util::ErrorText(GetLastError()), true);
        return;
    }
    p.SelectNamesAfterReload({newName}, newName);
}

void MainWindow::ListDrop(FileList* l, const std::vector<std::wstring>& files, const std::wstring& targetDir, DWORD effect) {
    PaneActivated(PaneOf(l));
    if (effect == DROPEFFECT_LINK) { MakeShortcuts(files, targetDir); return; }
    bool move = effect == DROPEFFECT_MOVE;
    if (move && Cfg().confirmMove) {
        std::wstring body = std::to_wstring(files.size()) + L"개 항목을\n" + targetDir + L"\n(으)로 옮깁니다.";
        if (!ui::Confirm(hwnd_, L"옮길까요?", body, L"옮기기", false)) return;
    }
    StartJob(move ? ops::Kind::Move : ops::Kind::Copy, files, targetDir);
}

// ── 명령 ──
void MainWindow::StartJob(ops::Kind kind, std::vector<std::wstring> sources, const std::wstring& dest, bool fromCut) {
    if (sources.empty()) return;
    ops::Request req;
    req.kind = kind;
    req.sources = std::move(sources);
    req.destDir = dest;
    std::wstring why = ops::Precheck(req);
    if (!why.empty()) { ui::Info(hwnd_, L"작업을 시작할 수 없습니다", why, true); return; }
    ops_.Start(std::move(req), [this, fromCut](const ops::Result& r, const ops::Request& q) {
        if ((q.kind == ops::Kind::Copy || q.kind == ops::Kind::Move) && !q.destDir.empty()) {
            std::vector<std::wstring> names;
            for (auto& tp : r.topLevelTargets) if (util::PathEquals(util::Parent(tp), q.destDir)) names.push_back(util::FileName(tp));
            for (auto& p : panes_) if (p->ShowsPath(q.destDir)) p->SelectNamesAfterReload(names, names.empty() ? L"" : names.front());
        }
        for (auto& p : panes_) if (!p->ShowsPath(q.destDir)) p->Refresh(true);
        if (fromCut && r.failures.empty() && !r.aborted) shell::ClearClipboardIfCut();
        Invalidate();
    });
    Invalidate();
}

void MainWindow::CopyMoveToOther(bool move) {
    if (!Cfg().dual) { ui::Info(hwnd_, L"두 창 보기에서 쓸 수 있습니다", L"Alt+F2로 두 창 보기를 켠 뒤 다시 시도해 주세요."); return; }
    Pane& src = Active();
    std::wstring dest = Other().Path();
    if (IsDrivesPath(dest) || IsDrivesPath(src.Path())) { MessageBeep(MB_ICONWARNING); return; }
    auto paths = SelectedPaths(src);
    if (paths.empty()) return;
    if (move) {
        std::wstring body = std::to_wstring(paths.size()) + L"개 항목을\n" + dest + L"\n(으)로 옮깁니다.";
        if (!ui::Confirm(hwnd_, L"반대편 창으로 옮길까요?", body, L"옮기기", false)) return;
    }
    StartJob(move ? ops::Kind::Move : ops::Kind::Copy, paths, dest);
}

void MainWindow::CopyMoveToFolder(bool move) {
    Pane& src = Active();
    if (IsDrivesPath(src.Path())) return;
    auto paths = SelectedPaths(src);
    if (paths.empty()) return;
    std::wstring initial = Cfg().dual && !IsDrivesPath(Other().Path()) ? Other().Path() : src.Path();
    std::wstring dest = shell::PickFolder(hwnd_, move ? L"옮길 폴더 고르기" : L"복사할 폴더 고르기", initial);
    if (dest.empty()) return;
    StartJob(move ? ops::Kind::Move : ops::Kind::Copy, paths, dest);
}

void MainWindow::DeleteSelected(bool permanent) {
    Pane& p = Active();
    TabState* t = p.Active();
    if (!t || IsDrivesPath(t->path)) return;
    auto idx = p.List().SelectedIndexes();
    if (idx.empty()) return;
    std::vector<std::wstring> paths;
    bool important = false;
    for (int i : idx) {
        paths.push_back(p.List().FullPath(i));
        if (t->items[i].attrs & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_HIDDEN)) important = true;
    }
    std::wstring what = paths.size() == 1 ? (L"'" + util::FileName(paths[0]) + L"'") : (std::to_wstring(paths.size()) + L"개 항목");
    ops::Kind kind = ops::Kind::Recycle;
    if (permanent) {
        if (!ui::Confirm(hwnd_, L"영구 삭제할까요?", what + L"을(를) 휴지통을 거치지 않고 지웁니다.\n복원할 수 없습니다.", L"영구 삭제", true)) return;
        kind = ops::Kind::Delete;
    } else {
        std::wstring warn = ops::RecycleWarning(paths);
        if (!warn.empty()) {
            if (!ui::Confirm(hwnd_, L"휴지통으로 보낼 수 없는 위치입니다", warn + L"\n\n" + what + L"을(를) 영구 삭제할까요?", L"영구 삭제", true)) return;
            kind = ops::Kind::Delete;
        } else if (important) {
            if (!ui::Confirm(hwnd_, L"중요한 속성이 있는 항목입니다",
                             what + L"에 읽기 전용·시스템·숨김 속성이 있는 항목이 들어 있습니다.\n중요한 파일일 수 있습니다. 휴지통으로 보낼까요?",
                             L"휴지통으로 보내기", true))
                return;
        }
    }
    // 지운 뒤 포커스를 둘 이름 (다음 항목)
    int last = idx.back();
    std::wstring next;
    for (int i = last + 1; i < (int)t->items.size(); ++i) if (!t->items[i].selected) { next = t->items[i].name; break; }
    if (next.empty()) for (int i = idx.front() - 1; i >= 0; --i) if (!t->items[i].selected) { next = t->items[i].name; break; }
    t->restoreFocus = next;
    StartJob(kind, paths, L"");
}

void MainWindow::NewFolder() {
    Pane& p = Active();
    if (IsDrivesPath(p.Path())) return;
    std::wstring name = L"새 폴더";
    if (GetFileAttributesW(util::LongPath(util::Join(p.Path(), name)).c_str()) != INVALID_FILE_ATTRIBUTES)
        name = util::UniqueName(p.Path(), name, true);
    if (!CreateDirectoryW(util::LongPath(util::Join(p.Path(), name)).c_str(), nullptr)) {
        ui::Info(hwnd_, L"새 폴더를 만들지 못했습니다", util::ErrorText(GetLastError()), true);
        return;
    }
    p.pendingRename = name;
    p.SelectNamesAfterReload({name}, name);
}

void MainWindow::ClipboardPut(bool cut) {
    Pane& p = Active();
    if (IsDrivesPath(p.Path()) && cut) return;
    auto paths = SelectedPaths(p);
    if (paths.empty()) return;
    shell::SetClipboardFiles(hwnd_, paths, cut);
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
    auto paths = SelectedPaths(Active());
    if (paths.empty()) return;
    std::wstring s;
    for (size_t i = 0; i < paths.size(); ++i) { if (i) s += L"\r\n"; s += paths[i]; }
    if (!OpenClipboard(hwnd_)) return;
    EmptyClipboard();
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
    memcpy(GlobalLock(g), s.c_str(), (s.size() + 1) * sizeof(wchar_t));
    GlobalUnlock(g);
    SetClipboardData(CF_UNICODETEXT, g);
    CloseClipboard();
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
    for (auto& f : files) {
        Com<IShellLinkW> sl;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, sl.PutVoid()))) continue;
        sl->SetPath(f.c_str());
        sl->SetWorkingDirectory(util::Parent(f).c_str());
        Com<IPersistFile> pf;
        if (FAILED(sl.As(pf))) continue;
        std::wstring name = util::FileName(f) + L" - 바로 가기.lnk";
        if (GetFileAttributesW(util::Join(dir, name).c_str()) != INVALID_FILE_ATTRIBUTES) name = util::UniqueName(dir, name, false);
        pf->Save(util::Join(dir, name).c_str(), TRUE);
    }
}

// ── 앱 메뉴 (☰ / Alt) ──
void MainWindow::ShowAppMenu(POINT pt) {
    TabState* t = Active().Active();
    HMENU m = CreatePopupMenu();
    auto chk = [](bool b) { return (UINT)(b ? MF_CHECKED : 0); };
    AppendMenuW(m, MF_STRING, 1, L"새 탭\tCtrl+T");
    AppendMenuW(m, MF_STRING, 2, L"새 폴더\tCtrl+Shift+N");
    AppendMenuW(m, MF_STRING, 3, L"폴더로 복사…\tCtrl+Shift+F7");
    AppendMenuW(m, MF_STRING, 4, L"폴더로 이동…\tCtrl+Shift+F8");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | chk(t && t->viewMode == 0), 10, L"여러 열 목록\tCtrl+Shift+5");
    AppendMenuW(m, MF_STRING | chk(t && t->viewMode == 1), 11, L"자세히\tCtrl+Shift+6");
    AppendMenuW(m, MF_STRING | chk(Cfg().showHidden), 12, L"숨김 파일 보기\tCtrl+H");
    AppendMenuW(m, MF_STRING | chk(Cfg().dual), 13, L"두 창 보기\tAlt+F2");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | chk(integration::IsWinEHookOn()), 20, L"Win+E로 깃털 탐색기 열기");
    AppendMenuW(m, MF_STRING | chk(Cfg().confirmMove), 21, L"끌어 놓아 옮길 때 확인");
    AppendMenuW(m, MF_STRING, 22, L"현재 폴더를 윈도 탐색기로 열기");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    std::wstring hk = L"불러오기 단축키: Ctrl+Alt+E";
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, hk.c_str());
    std::wstring about = std::wstring(L"깃털 탐색기 ") + APP_VERSION;
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, about.c_str());
    AppendMenuW(m, MF_STRING, 30, L"끝내기");
    UINT cmd = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_BOTTOMALIGN, pt.x, pt.y, hwnd_, nullptr);
    DestroyMenu(m);
    switch (cmd) {
    case 1: Active().NewTab(Active().Path()); break;
    case 2: NewFolder(); break;
    case 3: CopyMoveToFolder(false); break;
    case 4: CopyMoveToFolder(true); break;
    case 10: SetView(0); break;
    case 11: SetView(1); break;
    case 12: ToggleHidden(); break;
    case 13: ToggleDual(); break;
    case 20: {
        bool on = !integration::IsWinEHookOn();
        if (integration::SetWinEHook(on)) Cfg().winEHook = on;
        if (on) ui::Info(hwnd_, L"Win+E로 깃털 탐색기가 열립니다",
                         L"작업 표시줄의 탐색기 아이콘도 깃털 탐색기로 열립니다.\n기본 탐색기가 필요하면 이 메뉴의 '윈도 탐색기로 열기'를 쓰세요.\n다시 이 메뉴를 누르면 원래대로 돌아갑니다.");
        break;
    }
    case 21: Cfg().confirmMove = !Cfg().confirmMove; break;
    case 22: integration::OpenInWindowsExplorer(Active().Path()); break;
    case 30: Quit(); break;
    }
    SaveState();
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
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | MF_DEFAULT, 1, L"깃털 탐색기 열기\tCtrl+Alt+E");
    AppendMenuW(m, MF_STRING | (integration::IsWinEHookOn() ? MF_CHECKED : 0), 2, L"Win+E로 깃털 탐색기 열기");
    AppendMenuW(m, MF_STRING, 3, L"윈도 탐색기 열기");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 4, L"끝내기");
    SetForegroundWindow(hwnd_);
    UINT cmd = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, hwnd_, nullptr);
    DestroyMenu(m);
    if (cmd == 1) ShowMain();
    else if (cmd == 2) { bool on = !integration::IsWinEHookOn(); if (integration::SetWinEHook(on)) Cfg().winEHook = on; SaveState(); }
    else if (cmd == 3) integration::OpenInWindowsExplorer(L"");
    else if (cmd == 4) Quit();
}

void MainWindow::RegisterHotkey() {
    UnregisterHotKey(hwnd_, 1);
    RegisterHotKey(hwnd_, 1, Cfg().hotkeyMods | MOD_NOREPEAT, Cfg().hotkeyVk);
}

void MainWindow::ShowMain() {
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    else if (!IsWindowVisible(hwnd_)) ShowWindow(hwnd_, Cfg().maximized ? SW_SHOWMAXIMIZED : SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(Active().List().hwnd());
}

void MainWindow::ToggleMain() {
    if (IsWindowVisible(hwnd_) && !IsIconic(hwnd_) && GetForegroundWindow() == hwnd_) ShowWindow(hwnd_, SW_HIDE);
    else ShowMain();
}

void MainWindow::HandleCommandLine(const std::wstring& cmdline, bool fromOther) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(cmdline.c_str(), &argc);
    bool wine = false;
    std::wstring path;
    for (int i = 1; argv && i < argc; ++i) {
        std::wstring a = argv[i];
        if (util::Lower(a) == L"/wine") wine = true;
        else if (util::Lower(a) == L"/quit") { if (fromOther) { if (argv) LocalFree(argv); Quit(true); return; } }
        else if (util::Lower(a) == L"/tray" || util::Lower(a) == L"/show") {}
        else if (!a.empty() && a[0] != L'/') path = a;
    }
    if (argv) LocalFree(argv);
    if (!fromOther) {
        if (!path.empty()) Active().NewTab(path);
        return;
    }
    bool wasVisible = IsWindowVisible(hwnd_) && !IsIconic(hwnd_);
    if (!path.empty()) Active().NewTab(path);
    else if (wine && wasVisible) Active().NewTab(kDrivesPath);
    ShowMain();
}

void MainWindow::SaveState() {
    Settings& s = Cfg();
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (GetWindowPlacement(hwnd_, &wp)) {
        s.maximized = wp.showCmd == SW_SHOWMAXIMIZED || (IsWindowVisible(hwnd_) && IsZoomed(hwnd_));
        RECT r = wp.rcNormalPosition;
        s.x = r.left; s.y = r.top; s.w = r.right - r.left; s.h = r.bottom - r.top;
    }
    s.activePane = active_;
    for (int i = 0; i < 2; ++i) panes_[i]->SaveTo(s.pane[i]);
    s.Save();
}

void MainWindow::Quit(bool force) {
    if (ops_.Busy()) {
        if (!force && !ui::Confirm(hwnd_, L"아직 끝나지 않은 작업이 있습니다", L"작업을 멈추고 깃털 탐색기를 끝낼까요?\n이미 처리한 파일은 그대로 남고, 복사 중이던 파일은 정리됩니다.",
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
    RemoveTray();
    UnregisterHotKey(hwnd_, 1);
    DestroyWindow(hwnd_);
}

LRESULT MainWindow::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == taskbarCreated_ && taskbarCreated_) { trayAdded_ = false; AddTray(); return 0; }
    switch (msg) {
    case WM_SIZE:
        D2DWindow::OnMessage(msg, wp, lp);
        LayoutChildren();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mi = reinterpret_cast<MINMAXINFO*>(lp);
        mi->ptMinTrackSize = {PxI(520), PxI(320)};
        return 0;
    }
    case WM_DPICHANGED: {
        RECT* r = reinterpret_cast<RECT*>(lp);
        SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        D2DWindow::OnMessage(msg, wp, lp);
        LayoutChildren();
        return 0;
    }
    case WM_SETFOCUS: SetFocus(Active().List().hwnd()); return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE) SetFocus(Active().List().hwnd());
        return 0;
    case WM_MOUSEMOVE: {
        float x = Dip(GET_X_LPARAM(lp)), y = Dip(GET_Y_LPARAM(lp));
        if (draggingSplit_) {
            Cfg().split = std::clamp(x / ClientW(), 0.15f, 0.85f);
            LayoutChildren();
            return 0;
        }
        D2D1_RECT_F mb = MenuBtnRect();
        bool hm = x >= mb.left && x <= mb.right && y >= mb.top && y <= mb.bottom;
        if (hm != hoverMenu_) { hoverMenu_ = hm; Invalidate(); }
        if (Cfg().dual) {
            D2D1_RECT_F sp = SplitterRect();
            if (x >= sp.left - 2 && x <= sp.right + 2 && y < sp.bottom) SetCursor(LoadCursor(nullptr, IDC_SIZEWE));
        }
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE: if (hoverMenu_) { hoverMenu_ = false; Invalidate(); } return 0;
    case WM_LBUTTONDOWN: {
        float x = Dip(GET_X_LPARAM(lp)), y = Dip(GET_Y_LPARAM(lp));
        D2D1_RECT_F mb = MenuBtnRect();
        if (x >= mb.left && x <= mb.right && y >= mb.top && y <= mb.bottom) {
            POINT pt{PxI(mb.left), PxI(mb.top)};
            ClientToScreen(hwnd_, &pt);
            ShowAppMenu(pt);
            return 0;
        }
        if (Cfg().dual) {
            D2D1_RECT_F sp = SplitterRect();
            if (x >= sp.left - 2 && x <= sp.right + 2 && y < sp.bottom) { draggingSplit_ = true; SetCapture(hwnd_); }
        }
        return 0;
    }
    case WM_LBUTTONUP: if (draggingSplit_) { draggingSplit_ = false; ReleaseCapture(); } return 0;
    case WM_LBUTTONDBLCLK: {
        float x = Dip(GET_X_LPARAM(lp));
        D2D1_RECT_F sp = SplitterRect();
        if (Cfg().dual && x >= sp.left - 2 && x <= sp.right + 2) { Cfg().split = 0.5f; LayoutChildren(); }
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && Cfg().dual) {
            POINT pt; GetCursorPos(&pt); ScreenToClient(hwnd_, &pt);
            D2D1_RECT_F sp = SplitterRect();
            float x = Dip(pt.x), y = Dip(pt.y);
            if (x >= sp.left - 2 && x <= sp.right + 2 && y < sp.bottom) { SetCursor(LoadCursor(nullptr, IDC_SIZEWE)); return TRUE; }
        }
        break;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_KEYMENU && lp == 0) {
            D2D1_RECT_F mb = MenuBtnRect();
            POINT pt{PxI(mb.left), PxI(mb.top)};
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
        return 0;
    case WM_APP_OPS_CALL: ops_.OnCall(lp); return 0;
    case WM_APP_OPS_DONE: ops_.OnDone(lp); Invalidate(); return 0;
    case WM_CLOSE:
        if (quitting_) break;
        SaveState();
        ShowWindow(hwnd_, SW_HIDE);
        if (!Cfg().trayTipShown && trayAdded_) {
            nid_.uFlags = NIF_INFO;
            wcscpy_s(nid_.szInfoTitle, L"깃털 탐색기는 계속 실행 중입니다");
            wcscpy_s(nid_.szInfo, L"Ctrl+Alt+E로 바로 다시 열 수 있습니다. 끝내려면 트레이 아이콘을 오른쪽 클릭하세요.");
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
