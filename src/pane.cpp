#include "pane.h"
#include "util.h"
#include "settings.h"
#include <thread>

using namespace gfx;

static std::atomic<uint64_t> g_gen{1};

// ════════════════ TabBar ════════════════
bool TabBar::Create(HWND parent) {
    if (!CreateChild(parent)) return false;
    f_ = Format(12.f);
    return true;
}

std::vector<TabBar::Slot> TabBar::Layout() const {
    std::vector<Slot> v;
    int n = pane_->TabCount();
    if (n == 0) return v;
    float avail = ClientW() - 44;
    float w = std::clamp(avail / n, 72.f, 210.f);
    float x = 6;
    for (int i = 0; i < n; ++i) { v.push_back({x, w}); x += w + 2; }
    return v;
}

float TabBar::PlusX() const {
    auto v = Layout();
    return v.empty() ? 6 : v.back().x + v.back().w + 6;
}

int TabBar::HitTab(float x, bool* onClose) const {
    auto v = Layout();
    for (int i = 0; i < (int)v.size(); ++i) {
        if (x >= v[i].x && x < v[i].x + v[i].w) {
            if (onClose) *onClose = x >= v[i].x + v[i].w - 22;
            return i;
        }
    }
    return -1;
}

void TabBar::OnPaint(ID2D1DeviceContext*) {
    const auto& c = C();
    float W = ClientW(), H = ClientH();
    Fill(D2D1::RectF(0, 0, W, H), c.bgBar);
    bool paneActive = pane_->Host()->ListIsActive(&pane_->List());
    auto v = Layout();
    for (int i = 0; i < (int)v.size(); ++i) {
        bool act = i == pane_->ActiveIndex();
        D2D1_RECT_F r = D2D1::RectF(v[i].x, 5, v[i].x + v[i].w, H + 4);
        if (act) FillRound(r, 7, c.bg);
        else if (i == hover_) FillRound(r, 7, 0xE8EBEE);
        if (act && paneActive) FillRound(D2D1::RectF(r.left + 10, 5, r.right - 10, 7.5f), 1.2f, c.accent);
        std::wstring title = DisplayName(pane_->TabAt(i)->path);
        if (title.empty()) title = L"(빈 탭)";
        bool showClose = act || i == hover_;
        float tr = r.right - (showClose ? 24 : 10);
        Text(title, f_.Get(), D2D1::RectF(r.left + 12, 5, tr, H - 1), act ? c.text : c.text2);
        if (showClose && pane_->TabCount() > 1) {
            float cx = r.right - 14, cy = (5 + H) / 2;
            if (i == hover_ && hoverClose_) FillRound(D2D1::RectF(cx - 8, cy - 8, cx + 8, cy + 8), 4, 0xDDE1E6);
            Cross(cx, cy, 7, c.text3, 1.3f);
        }
    }
    float px = PlusX(), cy = (5 + H) / 2;
    if (hoverPlus_) FillRound(D2D1::RectF(px, cy - 11, px + 24, cy + 11), 6, 0xE3E7EB);
    LineH(px + 7, px + 17, cy, c.text2, 1.4f);
    LineV(px + 12, cy - 5, cy + 5, c.text2, 1.4f);
}

LRESULT TabBar::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_MOUSEMOVE: {
        float x = Dip(GET_X_LPARAM(lp));
        bool oc = false;
        int h = HitTab(x, &oc);
        float px = PlusX();
        bool hp = x >= px && x < px + 24;
        if (h != hover_ || oc != hoverClose_ || hp != hoverPlus_) { hover_ = h; hoverClose_ = oc; hoverPlus_ = hp; Invalidate(); }
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE: hover_ = -1; hoverClose_ = hoverPlus_ = false; Invalidate(); return 0;
    case WM_LBUTTONDOWN: {
        float x = Dip(GET_X_LPARAM(lp));
        pane_->Host()->PaneActivated(pane_);
        bool oc = false;
        int h = HitTab(x, &oc);
        if (h >= 0) {
            if (oc && pane_->TabCount() > 1) pane_->CloseTab(h);
            else pane_->ActivateTab(h);
        } else {
            float px = PlusX();
            if (x >= px && x < px + 24) pane_->NewTab(pane_->Path());
        }
        SetFocus(pane_->List().hwnd());
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        if (HitTab(Dip(GET_X_LPARAM(lp)), nullptr) < 0) pane_->NewTab(pane_->Path());
        return 0;
    }
    case WM_MBUTTONUP: {
        int h = HitTab(Dip(GET_X_LPARAM(lp)), nullptr);
        if (h >= 0 && pane_->TabCount() > 1) pane_->CloseTab(h);
        return 0;
    }
    case WM_RBUTTONUP: {
        int h = HitTab(Dip(GET_X_LPARAM(lp)), nullptr);
        HMENU m = CreatePopupMenu();
        AppendMenuW(m, MF_STRING, 1, L"새 탭\tCtrl+T");
        if (h >= 0) {
            AppendMenuW(m, MF_STRING | (pane_->TabCount() > 1 ? 0 : MF_GRAYED), 2, L"탭 닫기\tCtrl+W");
            AppendMenuW(m, MF_STRING | (pane_->TabCount() > 1 ? 0 : MF_GRAYED), 3, L"다른 탭 모두 닫기");
        }
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ClientToScreen(hwnd_, &pt);
        UINT cmd = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, hwnd_, nullptr);
        DestroyMenu(m);
        if (cmd == 1) pane_->NewTab(h >= 0 ? pane_->TabAt(h)->path : pane_->Path());
        else if (cmd == 2) pane_->CloseTab(h);
        else if (cmd == 3) pane_->CloseOtherTabs(h);
        return 0;
    }
    }
    return D2DWindow::OnMessage(msg, wp, lp);
}

// ════════════════ AddressBar ════════════════
AddressBar::~AddressBar() { if (font_) DeleteObject(font_); }

bool AddressBar::Create(HWND parent) {
    if (!CreateChild(parent)) return false;
    f_ = Format(12.5f);
    return true;
}

void AddressBar::BuildCrumbs() {
    std::wstring path = pane_->Path();
    if (path == crumbsFor_ && !crumbs_.empty()) return;
    crumbsFor_ = path;
    crumbs_.clear();
    crumbs_.push_back({kDrivesPath, L"내 PC", 0, 0, 0});
    if (!IsDrivesPath(path) && !path.empty()) {
        for (auto& p : util::SplitPath(path)) {
            std::wstring label = util::IsDriveRoot(p) ? DisplayName(p) : util::FileName(p);
            crumbs_.push_back({p, label, 0, 0, 0});
        }
    }
}

void AddressBar::OnPaint(ID2D1DeviceContext*) {
    const auto& c = C();
    float W = ClientW(), H = ClientH();
    Fill(D2D1::RectF(0, 0, W, H), c.bg);
    TabState* t = pane_->Active();
    // 뒤로·앞으로·위로
    bool can[3] = {t && !t->back.empty(), t && !t->fwd.empty(), t && !IsDrivesPath(t->path)};
    for (int i = 0; i < 3; ++i) {
        float x = 6 + i * 28.f, cy = H / 2;
        if (hoverBtn_ == i && can[i]) FillRound(D2D1::RectF(x, cy - 12, x + 26, cy + 12), 6, c.hover);
        UINT32 col = can[i] ? c.text2 : 0xC9CED4;
        Chevron(x + 13, cy, 10, i == 0 ? 2 : i == 1 ? 0 : 3, col, 1.6f);
    }
    startX_ = 6 + 3 * 28.f + 6;
    D2D1_RECT_F box = D2D1::RectF(startX_, 4, W - 6, H - 4);
    FillRound(box, 7, c.bgSub);
    StrokeRound(box, 7, c.line, 1);
    if (edit_) return;
    BuildCrumbs();
    // 너비 계산, 넘치면 앞쪽부터 감춤
    float avail = box.right - box.left - 16;
    std::vector<float> widths;
    float total = 0;
    for (auto& cr : crumbs_) { float w = MeasureText(f_.Get(), cr.label) + 12 + 18; widths.push_back(w); total += w; }
    size_t first = 0;
    while (total > avail && first + 1 < crumbs_.size()) { total -= widths[first]; ++first; }
    float x = box.left + 6;
    for (size_t i = 0; i < crumbs_.size(); ++i) {
        Crumb& cr = crumbs_[i];
        if (i < first) { cr.w = 0; continue; }
        float tw = widths[i] - 18;
        cr.x = x; cr.w = tw; cr.sepX = x + tw;
        bool last = i + 1 == crumbs_.size();
        if ((int)i == hoverCrumb_) FillRound(D2D1::RectF(x, 7, x + tw, H - 7), 5, 0xE5E8EB);
        Text(cr.label, f_.Get(), D2D1::RectF(x + 6, 4, x + tw - 4, H - 4), last ? c.text : c.text2);
        if ((int)i == hoverSep_) FillRound(D2D1::RectF(cr.sepX, 7, cr.sepX + 18, H - 7), 5, 0xE5E8EB);
        Chevron(cr.sepX + 9, H / 2, 8, 0, c.text3, 1.3f);
        x += tw + 18;
    }
}

void AddressBar::ShowChildrenMenu(const std::wstring& path, float x) {
    HMENU m = CreatePopupMenu();
    std::vector<std::wstring> targets;
    if (IsDrivesPath(path)) {
        Listing L = ReadFolder(kDrivesPath, false);
        for (auto& e : L.items) { targets.push_back(e.drivePath); AppendMenuW(m, MF_STRING, targets.size(), e.name.c_str()); }
    } else {
        Listing L = ReadFolder(path, Cfg().showHidden);
        SortEntries(L.items, 0, false);
        for (auto& e : L.items) {
            if (!e.isDir()) continue;
            targets.push_back(util::Join(path, e.name));
            AppendMenuW(m, MF_STRING | (targets.size() % 30 == 0 ? MF_MENUBARBREAK : 0), targets.size(), e.name.c_str());
            if (targets.size() >= 600) break;
        }
        if (targets.empty()) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"(하위 폴더 없음)");
    }
    POINT pt{PxI(x), PxI(ClientH() - 4)};
    ClientToScreen(hwnd_, &pt);
    UINT cmd = TrackPopupMenuEx(m, TPM_RETURNCMD, pt.x, pt.y, hwnd_, nullptr);
    DestroyMenu(m);
    if (cmd > 0 && cmd <= targets.size()) pane_->Navigate(targets[cmd - 1]);
}

void AddressBar::BeginEdit() {
    if (edit_) { SetFocus(edit_); return; }
    float W = ClientW(), H = ClientH();
    if (!font_) {
        LOGFONTW lf{};
        lf.lfHeight = -PxI(12.5f);
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfQuality = CLEARTYPE_QUALITY;
        wcscpy_s(lf.lfFaceName, gfx::BodyFont());
        font_ = CreateFontIndirectW(&lf);
    }
    int ex = PxI(startX_ + 8), ey = PxI(H / 2 - 9);
    edit_ = CreateWindowExW(0, L"EDIT", IsDrivesPath(pane_->Path()) ? L"" : pane_->Path().c_str(),
                            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, ex, ey, PxI(W - 6 - 8) - ex, PxI(18), hwnd_, nullptr,
                            GetModuleHandleW(nullptr), nullptr);
    SendMessageW(edit_, WM_SETFONT, (WPARAM)font_, TRUE);
    SHAutoComplete(edit_, SHACF_FILESYS_DIRS | SHACF_AUTOSUGGEST_FORCE_ON | SHACF_AUTOAPPEND_FORCE_OFF);
    SetWindowSubclass(edit_, &AddressBar::EditProc, 1, (DWORD_PTR)this);
    SendMessageW(edit_, EM_SETSEL, 0, -1);
    SetFocus(edit_);
    Invalidate();
}

static std::wstring CleanTypedPath(std::wstring s) {
    s = util::Trim(s);
    if (s.size() >= 2 && s.front() == L'"' && s.back() == L'"') s = s.substr(1, s.size() - 2);
    if (util::StartsWithNoCase(s, L"file:")) {
        wchar_t buf[MAX_PATH * 4]; DWORD n = MAX_PATH * 4;
        if (SUCCEEDED(PathCreateFromUrlW(s.c_str(), buf, &n, 0))) s = buf;
    }
    s = util::ExpandEnv(s);
    return util::Trim(s);
}

void AddressBar::EndEdit(bool go) {
    if (!edit_) return;
    HWND e = edit_;
    int len = GetWindowTextLengthW(e);
    std::wstring s(len, L'\0');
    GetWindowTextW(e, s.data(), len + 1);
    edit_ = nullptr;
    RemoveWindowSubclass(e, &AddressBar::EditProc, 1);
    DestroyWindow(e);
    Invalidate();
    SetFocus(pane_->List().hwnd());
    if (!go) return;
    s = CleanTypedPath(s);
    if (s.empty()) return;
    std::wstring full = util::Normalize(s);
    if (GetFileAttributesW(util::LongPath(full).c_str()) == INVALID_FILE_ATTRIBUTES) {
        MessageBeep(MB_ICONWARNING);
        std::wstring msg = L"경로를 찾을 수 없습니다.\n" + s;
        MessageBoxW(pane_->Host()->MainHwnd(), msg.c_str(), APP_NAME, MB_ICONWARNING);
        return;
    }
    pane_->Navigate(full);
}

LRESULT CALLBACK AddressBar::EditProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR ref) {
    auto* self = reinterpret_cast<AddressBar*>(ref);
    switch (m) {
    case WM_GETDLGCODE: return DLGC_WANTALLKEYS | DefSubclassProc(h, m, w, l);
    case WM_KEYDOWN:
        if (w == VK_RETURN) { self->EndEdit(true); return 0; }
        if (w == VK_ESCAPE) { self->EndEdit(false); return 0; }
        break;
    case WM_CHAR:
        if (w == VK_RETURN || w == VK_ESCAPE) return 0;
        break;
    case WM_KILLFOCUS: {
        // 자동 완성 목록으로 포커스가 가는 경우는 유지
        HWND to = (HWND)w;
        wchar_t cls[64] = {};
        if (to) GetClassNameW(to, cls, 64);
        if (self->edit_ == h && wcscmp(cls, L"Auto-Suggest Dropdown") != 0) self->EndEdit(false);
        break;
    }
    }
    return DefSubclassProc(h, m, w, l);
}

LRESULT AddressBar::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_MOUSEMOVE: {
        float x = Dip(GET_X_LPARAM(lp));
        int hb = -1, hc = -1, hs = -1;
        if (x < startX_) hb = std::min(2, (int)((x - 6) / 28.f));
        else for (int i = 0; i < (int)crumbs_.size(); ++i) {
            auto& cr = crumbs_[i];
            if (cr.w <= 0) continue;
            if (x >= cr.x && x < cr.x + cr.w) hc = i;
            else if (x >= cr.sepX && x < cr.sepX + 18) hs = i;
        }
        if (hb != hoverBtn_ || hc != hoverCrumb_ || hs != hoverSep_) { hoverBtn_ = hb; hoverCrumb_ = hc; hoverSep_ = hs; Invalidate(); }
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE: hoverBtn_ = hoverCrumb_ = hoverSep_ = -1; Invalidate(); return 0;
    case WM_LBUTTONDOWN: {
        pane_->Host()->PaneActivated(pane_);
        float x = Dip(GET_X_LPARAM(lp));
        if (x < startX_) {
            int b = (int)((x - 6) / 28.f);
            if (b == 0) pane_->Back(); else if (b == 1) pane_->Forward(); else if (b == 2) pane_->Up();
            SetFocus(pane_->List().hwnd());
            return 0;
        }
        for (int i = 0; i < (int)crumbs_.size(); ++i) {
            auto& cr = crumbs_[i];
            if (cr.w <= 0) continue;
            if (x >= cr.x && x < cr.x + cr.w) { pane_->Navigate(cr.path); SetFocus(pane_->List().hwnd()); return 0; }
            if (x >= cr.sepX && x < cr.sepX + 18) { ShowChildrenMenu(cr.path, cr.sepX); SetFocus(pane_->List().hwnd()); return 0; }
        }
        BeginEdit();
        return 0;
    }
    case WM_RBUTTONUP: {
        HMENU m = CreatePopupMenu();
        AppendMenuW(m, MF_STRING, 1, L"주소 복사");
        AppendMenuW(m, MF_STRING, 2, L"주소 편집\tCtrl+L");
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ClientToScreen(hwnd_, &pt);
        UINT cmd = TrackPopupMenuEx(m, TPM_RETURNCMD, pt.x, pt.y, hwnd_, nullptr);
        DestroyMenu(m);
        if (cmd == 1 && !IsDrivesPath(pane_->Path())) {
            std::wstring p = pane_->Path();
            if (OpenClipboard(hwnd_)) {
                EmptyClipboard();
                HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (p.size() + 1) * sizeof(wchar_t));
                memcpy(GlobalLock(g), p.c_str(), (p.size() + 1) * sizeof(wchar_t));
                GlobalUnlock(g);
                SetClipboardData(CF_UNICODETEXT, g);
                CloseClipboard();
            }
        } else if (cmd == 2) BeginEdit();
        return 0;
    }
    case WM_SIZE:
        if (edit_) EndEdit(false);
        break;
    }
    return D2DWindow::OnMessage(msg, wp, lp);
}

// ════════════════ Pane ════════════════
bool Pane::Create(HWND parent) {
    return tabs_bar_.Create(parent) && addr_.Create(parent) && list_.Create(parent);
}

void Pane::Layout(int x, int y, int w, int h) {
    float s = DpiScale(tabs_bar_.hwnd());
    int th = (int)(34 * s), ah = (int)(36 * s);
    tabs_bar_.Move(x, y, w, th);
    addr_.Move(x, y + th, w, ah);
    list_.Move(x, y + th + ah, w, std::max(0, h - th - ah));
}

void Pane::Show(bool on) {
    int cmd = on ? SW_SHOW : SW_HIDE;
    ShowWindow(tabs_bar_.hwnd(), cmd);
    ShowWindow(addr_.hwnd(), cmd);
    ShowWindow(list_.hwnd(), cmd);
}

bool Pane::ShowsPath(const std::wstring& p) const {
    return !tabs_.empty() && !IsDrivesPath(tabs_[active_]->path) && util::PathEquals(tabs_[active_]->path, p);
}

void Pane::StartLoad(TabState* t) {
    t->generation = g_gen.fetch_add(1);
    t->loading = true;
    t->loadStart = GetTickCount64();
    t->error = 0;
    uint64_t gen = t->generation;
    std::wstring path = t->path;
    bool hidden = Cfg().showHidden;
    HWND main = host_->MainHwnd();
    int id = id_;
    std::thread([=]() {
        Listing* L = new Listing(ReadFolder(path, hidden));
        L->generation = gen;
        if (!PostMessageW(main, WM_APP_DIRLOADED, (WPARAM)id, (LPARAM)L)) delete L;
    }).detach();
    SetTimer(list_.hwnd(), 3, 260, nullptr);
}

void Pane::Navigate(const std::wstring& rawPath, bool addHistory, const std::wstring& focusNameIn) {
    TabState* t = Active();
    if (!t || rawPath.empty()) return;
    std::wstring path = rawPath, focusName = focusNameIn;
    if (!IsDrivesPath(path)) {
        path = util::Normalize(path);
        DWORD a = GetFileAttributesW(util::LongPath(path).c_str());
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) {
            focusName = util::FileName(path);
            path = util::Parent(path);
        }
    }
    if (addHistory && !t->path.empty() && t->path != path) {
        t->back.push_back(t->path);
        if (t->back.size() > 100) t->back.erase(t->back.begin());
        t->fwd.clear();
    }
    t->path = path;
    t->items.clear();
    t->focus = t->top = t->anchor = 0;
    t->restoreFocus = focusName;
    t->restoreSelect.clear();
    t->restoreKeepView = false;
    StartLoad(t);
    watcher_.Watch(path, host_->MainHwnd(), WM_APP_DIRCHANGED, (WPARAM)id_);
    list_.SetTab(t);
    list_.OnItemsChanged();
    addr_.Refresh();
    tabs_bar_.Invalidate();
    host_->PaneChanged(this);
}

void Pane::Back() {
    TabState* t = Active();
    if (!t || t->back.empty()) return;
    std::wstring cur = t->path, to = t->back.back();
    t->back.pop_back();
    t->fwd.push_back(cur);
    std::wstring focus = (!IsDrivesPath(cur) && util::PathEquals(util::Parent(cur), to)) ? util::FileName(cur) : L"";
    if (IsDrivesPath(to) && util::IsDriveRoot(cur)) focus = L"";
    Navigate(to, false, focus);
}

void Pane::Forward() {
    TabState* t = Active();
    if (!t || t->fwd.empty()) return;
    std::wstring to = t->fwd.back();
    t->fwd.pop_back();
    t->back.push_back(t->path);
    Navigate(to, false);
}

void Pane::Up() {
    TabState* t = Active();
    if (!t || IsDrivesPath(t->path)) return;
    std::wstring par = util::Parent(t->path);
    if (par.empty()) {
        // 드라이브 루트 → 내 PC, 해당 드라이브에 포커스
        std::wstring cur = t->path;
        Navigate(kDrivesPath);
        Active()->restoreFocus = DisplayName(cur);
        return;
    }
    Navigate(par, true, util::FileName(t->path));
}

void Pane::Refresh(bool keepView) {
    TabState* t = Active();
    if (!t) return;
    t->restoreKeepView = keepView;
    t->restoreSelect.clear();
    for (auto& e : t->items) if (e.selected) t->restoreSelect.insert(util::Lower(e.name));
    t->restoreFocus = (t->focus >= 0 && t->focus < (int)t->items.size()) ? t->items[t->focus].name : L"";
    StartLoad(t);
}

void Pane::SelectNamesAfterReload(const std::vector<std::wstring>& names, const std::wstring& focus) {
    TabState* t = Active();
    if (!t) return;
    t->restoreKeepView = true;
    t->restoreSelect.clear();
    for (auto& n : names) t->restoreSelect.insert(util::Lower(n));
    t->restoreFocus = focus;
    StartLoad(t);
}

void Pane::OnDirChanged() { Refresh(true); }

void Pane::OnLoaded(Listing* L) {
    TabState* t = nullptr;
    for (auto& tp : tabs_) if (tp->generation == L->generation) { t = tp.get(); break; }
    if (!t) { delete L; return; }
    t->loading = false;
    t->error = L->error;
    int oldTop = t->top, oldFocus = t->focus;
    t->items = std::move(L->items);
    delete L;
    SortEntries(t->items, t->sortKey, t->sortDesc);
    int focus = -1;
    for (int i = 0; i < (int)t->items.size(); ++i) {
        Entry& e = t->items[i];
        if (!t->restoreSelect.empty() && t->restoreSelect.count(util::Lower(e.name))) e.selected = true;
        if (focus < 0 && !t->restoreFocus.empty() && CompareStringOrdinal(e.name.c_str(), -1, t->restoreFocus.c_str(), -1, TRUE) == CSTR_EQUAL)
            focus = i;
    }
    if (focus < 0) focus = t->restoreKeepView ? std::min(oldFocus, (int)t->items.size() - 1) : 0;
    t->focus = t->anchor = std::max(0, focus);
    t->top = t->restoreKeepView ? oldTop : 0;
    t->restoreSelect.clear();
    t->restoreFocus.clear();
    t->restoreKeepView = false;
    if (t == Active()) {
        list_.OnItemsChanged();
        // 실제 아이콘이 필요한 항목 (실행 파일·바로 가기·드라이브)
        std::vector<std::pair<size_t, std::wstring>> req;
        for (size_t i = 0; i < t->items.size(); ++i) {
            const Entry& e = t->items[i];
            if (shell::NeedsExactIcon(e.name, e.isDir(), e.isDrive)) req.push_back({i, list_.FullPath((int)i)});
        }
        icons_.Cancel();
        icons_.Request(list_.hwnd(), t->generation, std::move(req));
        addr_.Refresh();
        if (!pendingRename.empty()) {
            for (int i = 0; i < (int)t->items.size(); ++i)
                if (t->items[i].name == pendingRename) { list_.SetFocusIndex(i, true, false, false); list_.BeginRename(i); break; }
            pendingRename.clear();
        }
    }
    tabs_bar_.Invalidate();
    host_->PaneChanged(this);
}

void Pane::NewTab(const std::wstring& path, bool activate) {
    auto t = std::make_unique<TabState>();
    if (TabState* cur = Active()) { t->viewMode = cur->viewMode; t->sortKey = cur->sortKey; t->sortDesc = cur->sortDesc; }
    else { t->viewMode = Cfg().pane[id_].viewMode; t->sortKey = Cfg().pane[id_].sortKey; t->sortDesc = Cfg().pane[id_].sortDesc; }
    int idx = active_ + 1;
    if (tabs_.empty()) idx = 0;
    tabs_.insert(tabs_.begin() + idx, std::move(t));
    if (activate || tabs_.size() == 1) {
        active_ = idx;
        list_.SetTab(Active());
        Navigate(path.empty() ? std::wstring(kDrivesPath) : path, false);
    } else {
        TabState* nt = tabs_[idx].get();
        nt->path = path;
        StartLoad(nt);
        tabs_bar_.Invalidate();
    }
}

void Pane::CloseTab(int i) {
    if (tabs_.size() <= 1 || i < 0 || i >= (int)tabs_.size()) return;
    tabs_.erase(tabs_.begin() + i);
    if (active_ >= (int)tabs_.size()) active_ = (int)tabs_.size() - 1;
    else if (i < active_) active_--;
    AfterSwitch();
}

void Pane::CloseOtherTabs(int keep) {
    if (keep < 0 || keep >= (int)tabs_.size()) return;
    auto k = std::move(tabs_[keep]);
    tabs_.clear();
    tabs_.push_back(std::move(k));
    active_ = 0;
    AfterSwitch();
}

void Pane::ActivateTab(int i) {
    if (i < 0 || i >= (int)tabs_.size() || i == active_) return;
    active_ = i;
    AfterSwitch();
}

void Pane::AfterSwitch() {
    TabState* t = Active();
    list_.SetTab(t);
    list_.OnItemsChanged();
    watcher_.Watch(t->path, host_->MainHwnd(), WM_APP_DIRCHANGED, (WPARAM)id_);
    addr_.Refresh();
    tabs_bar_.Invalidate();
    host_->PaneChanged(this);
    if (!t->loading) Refresh(true); // 비활성 동안의 변경 반영
}

void Pane::SaveTo(PaneSettings& ps) const {
    ps.tabs.clear();
    for (auto& t : tabs_) ps.tabs.push_back(t->path);
    ps.activeTab = active_;
    if (!tabs_.empty()) {
        ps.viewMode = tabs_[active_]->viewMode;
        ps.sortKey = tabs_[active_]->sortKey;
        ps.sortDesc = tabs_[active_]->sortDesc;
    }
}

void Pane::LoadFrom(const PaneSettings& ps) {
    tabs_.clear();
    std::vector<std::wstring> paths = ps.tabs;
    if (paths.empty()) paths.push_back(id_ == 0 ? std::wstring(kDrivesPath) : L"");
    for (auto& p : paths) {
        auto t = std::make_unique<TabState>();
        t->viewMode = ps.viewMode;
        t->sortKey = ps.sortKey;
        t->sortDesc = ps.sortDesc;
        std::wstring path = p;
        if (path.empty()) {
            PWSTR docs = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs))) { path = docs; CoTaskMemFree(docs); }
            else path = kDrivesPath;
        }
        if (!IsDrivesPath(path) && GetFileAttributesW(util::LongPath(path).c_str()) == INVALID_FILE_ATTRIBUTES) path = kDrivesPath;
        t->path = path;
        tabs_.push_back(std::move(t));
    }
    active_ = std::clamp(ps.activeTab, 0, (int)tabs_.size() - 1);
    for (auto& t : tabs_) StartLoad(t.get());
    list_.SetTab(Active());
    watcher_.Watch(Active()->path, host_->MainHwnd(), WM_APP_DIRCHANGED, (WPARAM)id_);
    addr_.Refresh();
    tabs_bar_.Invalidate();
}
