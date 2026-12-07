#include "pane.h"
#include "util.h"
#include "settings.h"
#include "ui.h"
#include <thread>

using namespace gfx;

static std::atomic<uint64_t> g_gen{1};

// 탭 제목 앞 아이콘 (토스페이스)
static const wchar_t* TabEmoji(const std::wstring& path) {
    if (IsDrivesPath(path)) return L"1F4BB";
    if (util::IsDriveRoot(path)) return L"1F4BE";
    return L"1F4C1";
}

// ════════════════ TabBar ════════════════
bool TabBar::Create(HWND parent) {
    if (!CreateChild(parent)) return false;
    f_ = Format(12.5f);
    return true;
}

std::vector<TabBar::Slot> TabBar::Layout() const {
    std::vector<Slot> v;
    int n = pane_->TabCount();
    if (n == 0) return v;
    float avail = ClientW() - reserve_ - 44 - 8;
    float w = std::clamp(avail / n - 2, 56.f, 220.f);
    float x = 8;
    for (int i = 0; i < n; ++i) { v.push_back({x, w}); x += w + 2; }
    return v;
}

float TabBar::PlusX() const {
    auto v = Layout();
    return v.empty() ? 8 : v.back().x + v.back().w + 6;
}

int TabBar::HitTab(float x, bool* onClose) const {
    auto v = Layout();
    for (int i = 0; i < (int)v.size(); ++i) {
        if (x >= v[i].x && x < v[i].x + v[i].w) {
            if (onClose) *onClose = x >= v[i].x + v[i].w - 24;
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
        D2D1_RECT_F r = D2D1::RectF(v[i].x, 6, v[i].x + v[i].w, H + 8);
        if (act) FillRound(r, 8, c.bg);
        else if (i == hover_) FillRound(D2D1::RectF(r.left, r.top, r.right, H - 3), 8, c.hoverStrong);
        else if (i + 1 != pane_->ActiveIndex() && i + 1 < (int)v.size()) LineV(r.right + 1, 13, H - 9, c.line);
        if (act && paneActive) FillRound(D2D1::RectF(r.left + 12, 6, r.right - 12, 8.5f), 1.2f, c.accent);
        const std::wstring& path = pane_->TabAt(i)->path;
        std::wstring title = DisplayName(path);
        if (title.empty()) title = L"(빈 탭)";
        bool showClose = (act || i == hover_) && pane_->TabCount() > 1;
        float cy = (6 + H) / 2;
        float ex = r.left + 10;
        bool roomy = v[i].w >= 84;
        if (roomy) { Emoji(TabEmoji(path), D2D1::RectF(ex, cy - 8, ex + 16, cy + 8), act ? 1.f : 0.85f); ex += 22; }
        float tr = r.right - (showClose ? 26 : 10);
        Text(title, f_.Get(), D2D1::RectF(ex, 6, tr, H - 2), act ? c.text : c.text2);
        if (showClose) {
            float cx = r.right - 15;
            if (i == hover_ && hoverClose_) FillRound(D2D1::RectF(cx - 9, cy - 9, cx + 9, cy + 9), 5, c.hoverStrong);
            Cross(cx, cy, 7.5f, c.text3, 1.4f);
        }
    }
    float px = PlusX(), cy = (6 + H) / 2;
    if (hoverPlus_) FillRound(D2D1::RectF(px, cy - 12, px + 26, cy + 12), 7, c.hoverStrong);
    LineH(px + 8, px + 18, cy, c.text2, 1.5f);
    LineV(px + 13, cy - 5, cy + 5, c.text2, 1.5f);
}

LRESULT TabBar::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_NCHITTEST: {
        // 탭·+ 단추가 아닌 빈 곳은 창 제목 표시줄처럼 (끌어서 창 옮기기, 두 번 눌러 최대화)
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd_, &p);
        float x = Dip(p.x), y = Dip(p.y);
        float px = PlusX();
        if (y >= 6 && (HitTab(x, nullptr) >= 0 || (x >= px && x < px + 26))) return HTCLIENT;
        return HTTRANSPARENT;
    }
    case WM_MOUSEMOVE: {
        float x = Dip(GET_X_LPARAM(lp));
        bool oc = false;
        int h = HitTab(x, &oc);
        float px = PlusX();
        bool hp = x >= px && x < px + 26;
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
            if (x >= px && x < px + 26) pane_->NewTab(pane_->Path());
        }
        SetFocus(pane_->List().hwnd());
        return 0;
    }
    case WM_MBUTTONUP: {
        int h = HitTab(Dip(GET_X_LPARAM(lp)), nullptr);
        if (h >= 0 && pane_->TabCount() > 1) pane_->CloseTab(h);
        return 0;
    }
    case WM_RBUTTONUP: {
        int h = HitTab(Dip(GET_X_LPARAM(lp)), nullptr);
        std::vector<ui::MenuItem> items;
        ui::MenuItem m;
        m.id = 1; m.emoji = L"1F5C2"; m.text = L"새 탭"; m.hint = L"Ctrl+T"; items.push_back(m);
        if (h >= 0) {
            m = {}; m.id = 2; m.emoji = L"274C"; m.text = L"탭 닫기"; m.hint = L"Ctrl+W"; m.disabled = pane_->TabCount() <= 1; items.push_back(m);
            m = {}; m.id = 3; m.text = L"다른 탭 모두 닫기"; m.disabled = pane_->TabCount() <= 1; items.push_back(m);
        }
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ClientToScreen(hwnd_, &pt);
        int cmd = ui::PopupMenu(hwnd_, pt, items);
        if (cmd == 1) pane_->NewTab(h >= 0 ? pane_->TabAt(h)->path : pane_->Path());
        else if (cmd == 2) pane_->CloseTab(h);
        else if (cmd == 3) pane_->CloseOtherTabs(h);
        return 0;
    }
    }
    return D2DWindow::OnMessage(msg, wp, lp);
}

// ════════════════ AddressBar ════════════════
AddressBar::~AddressBar() {
    if (font_) DeleteObject(font_);
    if (editBrush_) DeleteObject(editBrush_);
}

bool AddressBar::Create(HWND parent) {
    if (!CreateChild(parent)) return false;
    f_ = Format(13.f);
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
        float x = 6 + i * 30.f, cy = H / 2;
        if (hoverBtn_ == i && can[i]) FillRound(D2D1::RectF(x, cy - 13, x + 28, cy + 13), 7, c.hover);
        UINT32 col = can[i] ? c.text2 : c.disabled;
        Chevron(x + 14, cy, 10, i == 0 ? 2 : i == 1 ? 0 : 3, col, 1.7f);
    }
    startX_ = 6 + 3 * 30.f + 6;
    D2D1_RECT_F box = D2D1::RectF(startX_, 4, W - 8, H - 4);
    FillRound(box, 8, c.bgSub);
    StrokeRound(D2D1::RectF(box.left + 0.5f, box.top + 0.5f, box.right - 0.5f, box.bottom - 0.5f), 8, edit_ ? c.accent : c.line,
                edit_ ? 1.5f : 1.f);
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
        if ((int)i == hoverCrumb_) FillRound(D2D1::RectF(x, 7, x + tw, H - 7), 6, c.hoverStrong);
        Text(cr.label, f_.Get(), D2D1::RectF(x + 6, 4, x + tw - 4, H - 4), last ? c.text : c.text2);
        if ((int)i == hoverSep_) FillRound(D2D1::RectF(cr.sepX, 7, cr.sepX + 18, H - 7), 6, c.hoverStrong);
        Chevron(cr.sepX + 9, H / 2, 8, 0, c.text3, 1.4f);
        x += tw + 18;
    }
}

void AddressBar::ShowChildrenMenu(const std::wstring& path, float x) {
    std::vector<std::wstring> targets;
    std::vector<ui::MenuItem> items;
    if (IsDrivesPath(path)) {
        // 네트워크·이동식 드라이브는 이름만 (응답 없는 드라이브 때문에 화면이 멈추지 않도록)
        DWORD mask = GetLogicalDrives();
        for (int i = 0; i < 26; ++i) {
            if (!(mask & (1u << i))) continue;
            std::wstring root = std::wstring(1, (wchar_t)(L'A' + i)) + L":\\";
            UINT type = GetDriveTypeW(root.c_str());
            targets.push_back(root);
            ui::MenuItem m; m.id = (int)targets.size(); m.emoji = L"1F4BE";
            m.text = type == DRIVE_FIXED ? DisplayName(root) : root.substr(0, 2);
            items.push_back(m);
        }
    } else {
        Listing L = ReadFolder(path, Cfg().showHidden);
        SortEntries(L.items, 0, false);
        for (auto& e : L.items) {
            if (!e.isDir()) continue;
            targets.push_back(util::Join(path, e.name));
            ui::MenuItem m; m.id = (int)targets.size(); m.emoji = L"1F4C1"; m.text = e.name;
            items.push_back(m);
            if (targets.size() >= 2000) break;
        }
        if (targets.empty()) { ui::MenuItem m; m.text = L"하위 폴더 없음"; m.disabled = true; items.push_back(m); }
    }
    POINT pt{PxI(x), PxI(ClientH() - 4)};
    ClientToScreen(hwnd_, &pt);
    int cmd = ui::PopupMenu(hwnd_, pt, items);
    if (cmd > 0 && cmd <= (int)targets.size()) pane_->Navigate(targets[cmd - 1]);
}

void AddressBar::BeginEdit() {
    if (edit_) { SetFocus(edit_); return; }
    float W = ClientW(), H = ClientH();
    if (!font_) {
        LOGFONTW lf{};
        lf.lfHeight = -PxI(13.f);
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfQuality = CLEARTYPE_QUALITY;
        wcscpy_s(lf.lfFaceName, gfx::BodyFont());
        font_ = CreateFontIndirectW(&lf);
    }
    int ex = PxI(startX_ + 10), ey = PxI(H / 2 - 9.5f);
    edit_ = CreateWindowExW(0, L"EDIT", IsDrivesPath(pane_->Path()) ? L"" : pane_->Path().c_str(),
                            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, ex, ey, PxI(W - 8 - 10) - ex, PxI(19), hwnd_, nullptr,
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

// shell:downloads 같은 특수 폴더 주소 → 실제 경로
static std::wstring ResolveShellPath(const std::wstring& s) {
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (FAILED(SHParseDisplayName(s.c_str(), nullptr, &pidl, 0, nullptr)) || !pidl) return L"";
    wchar_t buf[MAX_PATH * 4] = {};
    std::wstring out;
    if (SHGetPathFromIDListEx(pidl, buf, MAX_PATH * 4, GPFIDL_DEFAULT)) out = buf;
    CoTaskMemFree(pidl);
    return out;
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
    if (GetFocus() == nullptr || GetFocus() == e) SetFocus(pane_->List().hwnd());
    if (!go) return;
    s = CleanTypedPath(s);
    if (s.empty()) return;
    std::wstring full;
    if (util::StartsWithNoCase(s, L"shell:")) full = ResolveShellPath(s);
    else if (s == L"내 PC" || util::Lower(s) == L"this pc") full = kDrivesPath;
    else {
        // 상대 경로(하위 폴더 이름, ..)는 지금 폴더 기준
        std::wstring base = pane_->Path();
        if (PathIsRelativeW(s.c_str()) && !IsDrivesPath(base) && !(s.size() >= 2 && s[1] == L':')) s = util::Join(base, s);
        full = util::Normalize(s);
    }
    if (full.empty() || (!IsDrivesPath(full) && GetFileAttributesW(util::LongPath(full).c_str()) == INVALID_FILE_ATTRIBUTES)) {
        MessageBeep(MB_ICONWARNING);
        ui::Info(pane_->Host()->MainHwnd(), L"경로를 찾을 수 없음", s, true, L"1F50D");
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
        // 자동 완성 목록으로 초점이 가는 경우는 유지. 그 밖에는 늦춰서 닫음 (입력 상자 처리 중에 없애지 않도록)
        HWND to = (HWND)w;
        wchar_t cls[64] = {};
        if (to) GetClassNameW(to, cls, 64);
        if (self->edit_ == h && wcscmp(cls, L"Auto-Suggest Dropdown") != 0) PostMessageW(self->hwnd_, WM_APP_ENDEDIT, 0, (LPARAM)h);
        break;
    }
    }
    return DefSubclassProc(h, m, w, l);
}

LRESULT AddressBar::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_APP_ENDEDIT:
        if (edit_ && (HWND)lp == edit_ && GetFocus() != edit_) EndEdit(false);
        return 0;
    case WM_CTLCOLOREDIT: {
        const auto& c = C();
        if (!editBrush_) editBrush_ = CreateSolidBrush(RGB((c.bgSub >> 16) & 0xFF, (c.bgSub >> 8) & 0xFF, c.bgSub & 0xFF));
        HDC dc = (HDC)wp;
        SetTextColor(dc, RGB((c.text >> 16) & 0xFF, (c.text >> 8) & 0xFF, c.text & 0xFF));
        SetBkColor(dc, RGB((c.bgSub >> 16) & 0xFF, (c.bgSub >> 8) & 0xFF, c.bgSub & 0xFF));
        return (LRESULT)editBrush_;
    }
    case WM_MOUSEMOVE: {
        float x = Dip(GET_X_LPARAM(lp));
        int hb = -1, hc = -1, hs = -1;
        if (x < startX_) hb = std::min(2, (int)((x - 6) / 30.f));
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
            int b = (int)((x - 6) / 30.f);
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
        std::vector<ui::MenuItem> items;
        ui::MenuItem m;
        m.id = 1; m.emoji = L"1F4CB"; m.text = L"주소 복사"; m.disabled = IsDrivesPath(pane_->Path()); items.push_back(m);
        m = {}; m.id = 2; m.emoji = L"270F"; m.text = L"주소 편집"; m.hint = L"Ctrl+L"; items.push_back(m);
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ClientToScreen(hwnd_, &pt);
        int cmd = ui::PopupMenu(hwnd_, pt, items);
        if (cmd == 1 && !IsDrivesPath(pane_->Path())) {
            std::wstring p = pane_->Path();
            if (OpenClipboard(hwnd_)) {
                EmptyClipboard();
                HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (p.size() + 1) * sizeof(wchar_t));
                if (g) {
                    if (void* d = GlobalLock(g)) { memcpy(d, p.c_str(), (p.size() + 1) * sizeof(wchar_t)); GlobalUnlock(g); }
                    if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
                }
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

void Pane::Layout(int x, int y, int w, int h, int tabReserveRight) {
    float s = DpiScale(tabs_bar_.hwnd());
    int th = (int)(38 * s), ah = (int)(38 * s);
    tabs_bar_.Move(x, y, std::max(0, w - tabReserveRight), th);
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
    t->reloadAgain = false;
    t->loadStart = GetTickCount64();
    uint64_t gen = t->generation;
    std::wstring path = t->path.empty() ? std::wstring(kDrivesPath) : t->path;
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
    t->error = 0;
    t->focus = t->top = t->anchor = 0;
    t->restoreFocus = focusName;
    t->restoreSelect.clear();
    t->restoreKeepView = false;
    t->restoreFromCurrent = false;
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
    if (IsDrivesPath(to) && util::IsDriveRoot(cur)) focus = DisplayName(cur);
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
        Navigate(kDrivesPath, true, DisplayName(t->path));
        return;
    }
    Navigate(par, true, util::FileName(t->path));
}

void Pane::Refresh(bool keepView) {
    TabState* t = Active();
    if (!t) return;
    t->restoreKeepView = keepView;
    // 선택·포커스는 다시 읽기가 끝나는 순간의 상태를 이어감 (읽는 동안 사용자가 바꾼 선택이 되돌아가지 않도록)
    t->restoreFromCurrent = true;
    t->restoreSelect.clear();
    t->restoreFocus.clear();
    StartLoad(t);
}

void Pane::SelectNamesAfterReload(const std::vector<std::wstring>& names, const std::wstring& focus) {
    TabState* t = Active();
    if (!t) return;
    t->restoreKeepView = true;
    t->restoreFromCurrent = false;
    t->restoreSelect.clear();
    for (auto& n : names) t->restoreSelect.insert(util::Lower(n));
    t->restoreFocus = focus;
    StartLoad(t);
}

void Pane::OnDirChanged() {
    TabState* t = Active();
    if (!t) return;
    // 읽는 중이면 끝난 뒤 한 번만 더 읽음 (파일이 많이 바뀌는 동안 읽기가 쌓이지 않도록)
    if (t->loading) { t->reloadAgain = true; return; }
    Refresh(true);
}

void Pane::OnLoaded(Listing* L) {
    TabState* t = nullptr;
    for (auto& tp : tabs_) if (tp->generation == L->generation) { t = tp.get(); break; }
    if (!t) { delete L; return; }
    // 보고 있던 폴더가 지워졌으면 남아 있는 가장 가까운 상위 폴더로
    if ((L->error == ERROR_PATH_NOT_FOUND || L->error == ERROR_FILE_NOT_FOUND) && t == Active() && !IsDrivesPath(t->path) &&
        t->restoreFromCurrent) {
        std::wstring p = util::Parent(t->path);
        while (!p.empty() && GetFileAttributesW(util::LongPath(p).c_str()) == INVALID_FILE_ATTRIBUTES) p = util::Parent(p);
        delete L;
        Navigate(p.empty() ? std::wstring(kDrivesPath) : p, false);
        return;
    }
    if (t->restoreFromCurrent) {
        t->restoreSelect.clear();
        for (auto& e : t->items) if (e.selected) t->restoreSelect.insert(util::Lower(e.name));
        t->restoreFocus = (t->focus >= 0 && t->focus < (int)t->items.size()) ? t->items[t->focus].name : L"";
    }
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
    t->restoreFromCurrent = false;
    bool again = t->reloadAgain;
    t->reloadAgain = false;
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
            list_.BeginRenameName(pendingRename);
            pendingRename.clear();
        }
        if (again) Refresh(true);
    }
    tabs_bar_.Invalidate();
    host_->PaneChanged(this);
}

void Pane::NewTab(const std::wstring& pathIn, bool activate) {
    std::wstring path = pathIn.empty() ? std::wstring(kDrivesPath) : pathIn;
    auto t = std::make_unique<TabState>();
    if (TabState* cur = Active()) { t->viewMode = cur->viewMode; t->sortKey = cur->sortKey; t->sortDesc = cur->sortDesc; }
    else { t->viewMode = Cfg().pane[id_].viewMode; t->sortKey = Cfg().pane[id_].sortKey; t->sortDesc = Cfg().pane[id_].sortDesc; }
    int idx = active_ + 1;
    if (tabs_.empty()) idx = 0;
    tabs_.insert(tabs_.begin() + idx, std::move(t));
    if (activate || tabs_.size() == 1) {
        active_ = idx;
        list_.SetTab(Active());
        Navigate(path, false);
    } else {
        TabState* nt = tabs_[idx].get();
        nt->path = IsDrivesPath(path) ? path : util::Normalize(path);
        StartLoad(nt);
        tabs_bar_.Invalidate();
    }
}

void Pane::CloseTab(int i) {
    if (tabs_.size() <= 1 || i < 0 || i >= (int)tabs_.size()) return;
    TabState* before = Active();
    tabs_.erase(tabs_.begin() + i);
    if (active_ >= (int)tabs_.size()) active_ = (int)tabs_.size() - 1;
    else if (i < active_) active_--;
    if (Active() != before) AfterSwitch();
    else { tabs_bar_.Invalidate(); host_->PaneChanged(this); }
}

void Pane::CloseOtherTabs(int keep) {
    if (keep < 0 || keep >= (int)tabs_.size()) return;
    TabState* before = Active();
    auto k = std::move(tabs_[keep]);
    tabs_.clear();
    tabs_.push_back(std::move(k));
    active_ = 0;
    if (Active() != before) AfterSwitch();
    else { tabs_bar_.Invalidate(); host_->PaneChanged(this); }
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

// 네트워크 경로는 시작할 때 확인하지 않음 (응답 없는 서버 때문에 늦게 열리지 않도록)
static bool IsSlowPath(const std::wstring& p) {
    if (p.size() >= 2 && (p[0] == L'\\' || p[0] == L'/') && (p[1] == L'\\' || p[1] == L'/')) return true;
    if (p.size() >= 2 && p[1] == L':') {
        wchar_t root[4] = {p[0], L':', L'\\', 0};
        return GetDriveTypeW(root) == DRIVE_REMOTE;
    }
    return false;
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
        if (!IsDrivesPath(path) && !IsSlowPath(path) && GetFileAttributesW(util::LongPath(path).c_str()) == INVALID_FILE_ATTRIBUTES)
            path = kDrivesPath;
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
