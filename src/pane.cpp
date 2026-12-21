#include "pane.h"
#include "util.h"
#include "settings.h"
#include "ui.h"
#include <thread>
#include <cmath>
#include <unordered_map>

using namespace gfx;

static std::atomic<uint64_t> g_gen{1};

// 탭 제목 앞 아이콘 (토스페이스)
static const wchar_t* TabEmoji(const std::wstring& path) {
    if (IsDrivesPath(path)) return L"1F4BB";
    if (util::IsDriveRoot(path)) return L"1F4BE";
    return L"1F4C1";
}

// ════════════════ TabBar ════════════════
TabBar::~TabBar() {
    if (hwnd_) RevokeDragDrop(hwnd_);
    if (drop_) drop_->Release();
}

bool TabBar::Create(HWND parent) {
    if (!CreateChild(parent)) return false;
    f_ = Format(12.5f);
    // 파일을 탭 위에 놓으면 그 탭의 폴더로. 잠시 머물면 그 탭을 열어 줌
    shell::DropTarget::Callbacks cb;
    cb.targetAt = [this](POINT pt) -> std::wstring {
        ScreenToClient(hwnd_, &pt);
        int h = HitTab(Dip(pt.x), nullptr);
        if (h != dropTab_) { dropTab_ = h; dropSince_ = GetTickCount64(); Invalidate(); }
        else if (h >= 0 && h != pane_->ActiveIndex() && GetTickCount64() - dropSince_ > 700) pane_->ActivateTab(h);
        if (h < 0 || IsDrivesPath(pane_->TabAt(h)->path)) return L"";
        return pane_->TabAt(h)->path;
    };
    cb.hover = [this](POINT, bool on) { if (!on && dropTab_ != -1) { dropTab_ = -1; Invalidate(); } };
    cb.drop = [this](const std::vector<std::wstring>& files, const std::wstring& target, DWORD eff) {
        pane_->Host()->ListDrop(&pane_->List(), files, target, eff);
    };
    drop_ = new shell::DropTarget(hwnd_, cb);
    RegisterDragDrop(hwnd_, drop_);
    return true;
}

std::vector<TabBar::Slot> TabBar::Layout() const {
    std::vector<Slot> v;
    int n = pane_->TabCount();
    if (n == 0) return v;
    float avail = ClientW() - 44 - 8;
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
        else if (i == hover_ || i == dropTab_) FillRound(D2D1::RectF(r.left, r.top, r.right, H - 3), 8, c.hoverStrong);
        if (i == dropTab_) StrokeRound(D2D1::RectF(r.left + 1, r.top + 1, r.right - 1, H - 4), 7, c.accent, 1.5f);
        else if (i + 1 != pane_->ActiveIndex() && i + 1 < (int)v.size()) LineV(r.right + 1, 13, H - 9, c.line);
        if (act && paneActive) FillRound(D2D1::RectF(r.left + 12, 6, r.right - 12, 8.5f), 1.2f, c.accent);
        const std::wstring& path = pane_->TabAt(i)->path;
        bool filtered = !pane_->TabAt(i)->filter.empty();
        std::wstring title = DisplayName(path);
        if (title.empty()) title = L"(빈 탭)";
        bool showClose = (act || i == hover_) && pane_->TabCount() > 1;
        float cy = (6 + H) / 2;
        float ex = r.left + 10;
        bool roomy = v[i].w >= 84;
        if (roomy) { Emoji(filtered ? L"1F50D" : TabEmoji(path), D2D1::RectF(ex, cy - 8, ex + 16, cy + 8), act ? 1.f : 0.85f); ex += 22; }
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
        // 탭을 끌어 순서 바꾸기
        if (pressTab_ >= 0 && (wp & MK_LBUTTON)) {
            if (!draggingTab_ && std::fabs(x - pressX_) > 6) { draggingTab_ = true; SetCapture(hwnd_); }
            if (draggingTab_) {
                auto v = Layout();
                int to = pressTab_;
                for (int i = 0; i < (int)v.size(); ++i) if (x >= v[i].x && x < v[i].x + v[i].w + 2) to = i;
                if (x < (v.empty() ? 0 : v.front().x)) to = 0;
                if (!v.empty() && x >= v.back().x + v.back().w) to = (int)v.size() - 1;
                if (to != pressTab_) { pane_->MoveTab(pressTab_, to); pressTab_ = to; }
                hover_ = pressTab_;
                Invalidate();
                return 0;
            }
        }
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
            else { pane_->ActivateTab(h); pressTab_ = h; pressX_ = x; }
        } else {
            float px = PlusX();
            if (x >= px && x < px + 26) pane_->NewTab(pane_->Path());
        }
        SetFocus(pane_->List().hwnd());
        return 0;
    }
    case WM_LBUTTONUP:
        if (draggingTab_) ReleaseCapture();
        draggingTab_ = false;
        pressTab_ = -1;
        return 0;
    case WM_CAPTURECHANGED:
        if ((HWND)lp != hwnd_) { draggingTab_ = false; pressTab_ = -1; }
        return 0;
    case WM_DESTROY:
        RevokeDragDrop(hwnd_);
        break;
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
        m = {}; m.id = 4; m.emoji = L"21A9"; m.text = L"닫은 탭 다시 열기"; m.hint = L"Ctrl+Shift+T"; m.disabled = !pane_->HasClosedTabs();
        items.push_back(m);
        if (h >= 0) {
            items.push_back(ui::MenuItem::Sep());
            m = {}; m.id = 2; m.emoji = L"274C"; m.text = L"탭 닫기"; m.hint = L"Ctrl+W"; m.disabled = pane_->TabCount() <= 1; items.push_back(m);
            m = {}; m.id = 3; m.text = L"다른 탭 모두 닫기"; m.disabled = pane_->TabCount() <= 1; items.push_back(m);
        }
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ClientToScreen(hwnd_, &pt);
        int cmd = ui::PopupMenu(hwnd_, pt, items);
        if (cmd == 1) pane_->NewTab(h >= 0 ? pane_->TabAt(h)->path : pane_->Path());
        else if (cmd == 2) pane_->CloseTab(h);
        else if (cmd == 3) pane_->CloseOtherTabs(h);
        else if (cmd == 4) pane_->ReopenClosedTab();
        return 0;
    }
    }
    return D2DWindow::OnMessage(msg, wp, lp);
}

// ════════════════ AddressBar ════════════════
AddressBar::~AddressBar() {
    if (hwnd_) RevokeDragDrop(hwnd_);
    if (drop_) drop_->Release();
    if (font_) DeleteObject(font_);
    if (editBrush_) DeleteObject(editBrush_);
}

bool AddressBar::Create(HWND parent) {
    if (!CreateChild(parent)) return false;
    f_ = Format(13.f);
    fChip_ = Format(12.f, DWRITE_FONT_WEIGHT_MEDIUM);
    // 주소의 폴더 이름 위에 파일을 놓으면 그 폴더로
    shell::DropTarget::Callbacks cb;
    cb.targetAt = [this](POINT pt) -> std::wstring {
        ScreenToClient(hwnd_, &pt);
        float x = Dip(pt.x);
        int hit = -1;
        for (int i = 0; i < (int)crumbs_.size(); ++i)
            if (crumbs_[i].w > 0 && x >= crumbs_[i].x && x < crumbs_[i].x + crumbs_[i].w) hit = i;
        if (hit >= 0 && IsDrivesPath(crumbs_[hit].path)) hit = -1;
        if (hit != dropCrumb_) { dropCrumb_ = hit; Invalidate(); }
        return hit >= 0 ? crumbs_[hit].path : L"";
    };
    cb.hover = [this](POINT, bool on) { if (!on && dropCrumb_ != -1) { dropCrumb_ = -1; Invalidate(); } };
    cb.drop = [this](const std::vector<std::wstring>& files, const std::wstring& target, DWORD eff) {
        pane_->Host()->ListDrop(&pane_->List(), files, target, eff);
    };
    drop_ = new shell::DropTarget(hwnd_, cb);
    RegisterDragDrop(hwnd_, drop_);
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
    // 글자 폭은 경로가 바뀔 때 한 번만 잼
    for (auto& cr : crumbs_) cr.w = MeasureText(f_.Get(), cr.label) + 12;
}

int AddressBar::NavButtons() const { return Cfg().layout == 0 ? 4 : 3; }

D2D1_RECT_F AddressBar::SearchBox() const {
    float W = ClientW(), H = ClientH();
    if (Cfg().layout != 0 || W < 420) return D2D1::RectF(0, 0, 0, 0);
    float sw = std::clamp(W * 0.28f, 150.f, 270.f);
    return D2D1::RectF(W - 8 - sw, 4, W - 8, H - 4);
}

D2D1_RECT_F AddressBar::FilterChip() const {
    const std::wstring& f = pane_->Filter();
    D2D1_RECT_F sb = SearchBox();
    if (f.empty() || edit_ || sb.right > sb.left) return D2D1::RectF(0, 0, 0, 0);   // 탐색기형은 검색 상자 안에 보여 줌
    float W = ClientW(), H = ClientH();
    float tw = std::min(MeasureText(fChip_.Get(), f) + 104.f, std::max(120.f, (W - startX_) * 0.5f));
    return D2D1::RectF(W - 8 - 4 - tw, 8, W - 8 - 4, H - 8);
}

void AddressBar::OnPaint(ID2D1DeviceContext*) {
    const auto& c = C();
    float W = ClientW(), H = ClientH();
    Fill(D2D1::RectF(0, 0, W, H), c.bg);
    TabState* t = pane_->Active();
    // 뒤로·앞으로·위로 (+ 탐색기형은 새로 고침)
    int nb = NavButtons();
    bool can[4] = {t && !t->back.empty(), t && !t->fwd.empty(), t && !IsDrivesPath(t->path), t != nullptr};
    for (int i = 0; i < nb; ++i) {
        float x = 6 + i * 30.f, cy = H / 2;
        if (hoverBtn_ == i && can[i]) FillRound(D2D1::RectF(x, cy - 13, x + 28, cy + 13), 7, c.hover);
        UINT32 col = can[i] ? c.text2 : c.disabled;
        if (i < 3) Chevron(x + 14, cy, 10, i == 0 ? 2 : i == 1 ? 0 : 3, col, 1.7f);
        else {
            // 새로 고침: 열린 원 + 끝의 화살촉 (시계 방향)
            float cx = x + 14, r = 5.5f;
            Arc(cx, cy, r, 20, 290, col, 1.5f);
            const float k = 3.14159265f / 180.f;
            float a = 310 * k;
            D2D1_POINT_2F tip{cx + r * std::cos(a), cy + r * std::sin(a)};
            float tx = -std::sin(a), ty = std::cos(a);   // 진행 방향
            for (float d : {-0.6f, 0.6f}) {
                float bx = -(tx * std::cos(d) - ty * std::sin(d)), by = -(tx * std::sin(d) + ty * std::cos(d));
                Line(tip, {tip.x + bx * 4.f, tip.y + by * 4.f}, col, 1.5f);
            }
        }
    }
    startX_ = 6 + nb * 30.f + 6;
    BuildCrumbs();   // 경로가 바뀔 때만 다시 만듦
    D2D1_RECT_F sb = SearchBox();
    bool searchBox = sb.right > sb.left;
    bool editInSearch = edit_ && filterMode_ && searchBox;
    D2D1_RECT_F box = D2D1::RectF(startX_, 4, searchBox ? sb.left - 8 : W - 8, H - 4);
    bool boxEdit = edit_ && !editInSearch;
    FillRound(box, 8, c.bgSub);
    StrokeRound(D2D1::RectF(box.left + 0.5f, box.top + 0.5f, box.right - 0.5f, box.bottom - 0.5f), 8, boxEdit ? c.accent : c.line,
                boxEdit ? 1.5f : 1.f);
    if (searchBox) {
        // 검색 상자 (윈도 탐색기와 같은 자리) — 이 폴더에서 바로 거름, 초성도 됨
        FillRound(sb, 8, c.bgSub);
        bool hot = editInSearch;
        StrokeRound(D2D1::RectF(sb.left + 0.5f, sb.top + 0.5f, sb.right - 0.5f, sb.bottom - 0.5f), 8,
                    hot ? c.accent : (hoverSearch_ ? c.text3 : c.line), hot ? 1.5f : 1.f);
        float mx = sb.left + 15, my = H / 2;
        Circle(mx - 1, my - 1, 4.5f, c.text3, 1.4f);
        Line({mx + 2.3f, my + 2.3f}, {mx + 5.5f, my + 5.5f}, c.text3, 1.6f);
        if (!editInSearch) {
            const std::wstring& f = pane_->Filter();
            if (!f.empty()) {
                std::wstring label = L"'" + f + L"' " + std::to_wstring(t ? t->items.size() : 0) + L"개";
                Text(label, fChip_.Get(), D2D1::RectF(sb.left + 28, sb.top, sb.right - 28, sb.bottom), c.accent);
                float cx = sb.right - 14, cy = H / 2;
                if (hoverSearchX_) FillRound(D2D1::RectF(cx - 9, cy - 9, cx + 9, cy + 9), 5, c.hoverStrong);
                Cross(cx, cy, 7, c.text2, 1.4f);
            } else {
                std::wstring ph = (!t || IsDrivesPath(t->path) || crumbs_.empty()) ? L"폴더를 열면 검색할 수 있음" : crumbs_.back().label + L" 검색";
                Text(ph, f_.Get(), D2D1::RectF(sb.left + 28, sb.top, sb.right - 8, sb.bottom), c.text3);
            }
        }
    }
    if (boxEdit) {
        if (filterMode_) Emoji(L"1F50D", D2D1::RectF(box.left + 8, H / 2 - 8, box.left + 24, H / 2 + 8));
        return;
    }
    // 거르는 중이면 오른쪽 끝에 표시 (누르면 고치기, ✕ 누르면 그만)
    D2D1_RECT_F chip = FilterChip();
    float right = box.right;
    if (chip.right > chip.left) {
        FillRound(chip, 7, c.accentSoft, hoverChip_ ? 1.f : 0.85f);
        Emoji(L"1F50D", D2D1::RectF(chip.left + 8, (chip.top + chip.bottom) / 2 - 7, chip.left + 22, (chip.top + chip.bottom) / 2 + 7));
        std::wstring label = L"'" + pane_->Filter() + L"' " + std::to_wstring(t ? t->items.size() : 0) + L"개";
        Text(label, fChip_.Get(), D2D1::RectF(chip.left + 28, chip.top, chip.right - 26, chip.bottom), c.accent);
        float cx = chip.right - 13, cy = (chip.top + chip.bottom) / 2;
        if (hoverChipX_) FillRound(D2D1::RectF(cx - 8, cy - 8, cx + 8, cy + 8), 4, c.select);
        Cross(cx, cy, 7, c.accent, 1.4f);
        right = chip.left - 6;
    }
    // 너비 계산, 넘치면 앞쪽부터 감춤
    float avail = right - box.left - 16;
    float total = 0;
    for (auto& cr : crumbs_) total += cr.w + 18;
    size_t first = 0;
    while (total > avail && first + 1 < crumbs_.size()) { total -= crumbs_[first].w + 18; ++first; }
    float x = box.left + 6;
    for (size_t i = 0; i < crumbs_.size(); ++i) {
        Crumb& cr = crumbs_[i];
        if (i < first) { cr.x = -1000; cr.sepX = -1000; continue; }
        float tw = cr.w;
        cr.x = x; cr.sepX = x + tw;
        bool last = i + 1 == crumbs_.size();
        if ((int)i == hoverCrumb_ || (int)i == dropCrumb_) FillRound(D2D1::RectF(x, 7, x + tw, H - 7), 6, c.hoverStrong);
        if ((int)i == dropCrumb_) StrokeRound(D2D1::RectF(x + 0.5f, 7.5f, x + tw - 0.5f, H - 7.5f), 6, c.accent, 1.5f);
        Text(cr.label, f_.Get(), D2D1::RectF(x + 6, 4, std::min(x + tw - 4, right), H - 4), last ? c.text : c.text2);
        if ((int)i == hoverSep_) FillRound(D2D1::RectF(cr.sepX, 7, cr.sepX + 18, H - 7), 6, c.hoverStrong);
        Chevron(cr.sepX + 9, H / 2, 8, 0, c.text3, 1.4f);
        x += tw + 18;
    }
}

void AddressBar::ShowChildrenMenu(const std::wstring& path, float x) {
    std::vector<std::wstring> targets;
    std::vector<ui::MenuItem> items;
    if (IsDrivesPath(path)) {
        // 즐겨찾기 → 자주 쓰는 폴더 → 드라이브
        for (auto& f : Cfg().favorites) {
            targets.push_back(f);
            ui::MenuItem m; m.id = (int)targets.size(); m.emoji = L"2B50"; m.text = DisplayName(f);
            items.push_back(m);
        }
        if (!items.empty()) items.push_back(ui::MenuItem::Sep());
        for (auto& k : KnownFolders()) {
            targets.push_back(k.second);
            ui::MenuItem m; m.id = (int)targets.size(); m.emoji = L"1F4C1"; m.text = k.first;
            items.push_back(m);
        }
        items.push_back(ui::MenuItem::Sep());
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

void AddressBar::ShowHistoryMenu(bool back) {
    TabState* t = pane_->Active();
    if (!t) return;
    const auto& v = back ? t->back : t->fwd;
    if (v.empty()) return;
    std::vector<ui::MenuItem> items;
    int n = std::min<int>((int)v.size(), 20);
    for (int i = 0; i < n; ++i) {
        const std::wstring& p = v[v.size() - 1 - i];   // 가까운 곳부터
        ui::MenuItem m;
        m.id = i + 1;
        m.emoji = TabEmoji(p);
        m.text = DisplayName(p);
        if (!IsDrivesPath(p) && !util::IsDriveRoot(p)) m.hint = DisplayName(util::Parent(p));
        items.push_back(m);
    }
    POINT pt{PxI(6 + (back ? 0 : 30.f)), PxI(ClientH() - 4)};
    ClientToScreen(hwnd_, &pt);
    int cmd = ui::PopupMenu(hwnd_, pt, items);
    if (cmd > 0) { if (back) pane_->JumpBack(cmd); else pane_->JumpForward(cmd); }
    SetFocus(pane_->List().hwnd());
}

HFONT AddressBar::EditFont() {
    if (!font_) {
        gfx::EnsureGdiFonts();
        LOGFONTW lf{};
        lf.lfHeight = -PxI(13.f);
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfQuality = CLEARTYPE_QUALITY;
        wcsncpy_s(lf.lfFaceName, gfx::BodyFont(), _TRUNCATE);
        font_ = CreateFontIndirectW(&lf);
    }
    return font_;
}

// 글자 크기·글꼴이 바뀜: 주소 조각 폭을 다시 재고, 열려 있는 입력 상자도 새 글꼴·자리로
void AddressBar::OnLookChanged() {
    f_ = Format(13.f);
    fChip_ = Format(12.f, DWRITE_FONT_WEIGHT_MEDIUM);
    crumbs_.clear();
    HFONT old = font_;
    font_ = nullptr;
    if (edit_) {
        SendMessageW(edit_, WM_SETFONT, (WPARAM)EditFont(), TRUE);
        PlaceEdit();
    }
    if (old) DeleteObject(old);
}

HWND AddressBar::MakeEdit(const std::wstring& text) {
    HWND e = CreateWindowExW(0, L"EDIT", text.c_str(), WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 10, 10, hwnd_,
                             nullptr, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(e, WM_SETFONT, (WPARAM)EditFont(), TRUE);
    SetWindowSubclass(e, &AddressBar::EditProc, 1, (DWORD_PTR)this);
    edit_ = e;
    PlaceEdit();
    return e;
}

void AddressBar::PlaceEdit() {
    if (!edit_) return;
    float W = ClientW(), H = ClientH();
    startX_ = 6 + NavButtons() * 30.f + 6;
    D2D1_RECT_F sb = SearchBox();
    bool searchBox = sb.right > sb.left;
    float left, right;
    if (filterMode_ && searchBox) { left = sb.left + 28; right = sb.right - 8; }
    else { left = startX_ + (filterMode_ ? 30 : 10); right = (searchBox ? sb.left - 8 : W - 8) - 10; }
    int ex = PxI(left), ey = PxI(H / 2 - 9.5f);
    SetWindowPos(edit_, nullptr, ex, ey, std::max(10, PxI(right) - ex), PxI(19), SWP_NOZORDER | SWP_NOACTIVATE);
}

void AddressBar::BeginEdit() {
    if (edit_ && !filterMode_) { SetFocus(edit_); return; }
    if (edit_) EndEdit(true);   // 거르기 입력 중이었으면 거른 채로 두고 주소 입력으로
    filterMode_ = false;
    edit_ = MakeEdit(IsDrivesPath(pane_->Path()) ? L"" : pane_->Path());
    SHAutoComplete(edit_, SHACF_FILESYS_DIRS | SHACF_AUTOSUGGEST_FORCE_ON | SHACF_AUTOAPPEND_FORCE_OFF);
    SendMessageW(edit_, EM_SETSEL, 0, -1);
    SetFocus(edit_);
    Invalidate();
}

void AddressBar::BeginFilter() {
    if (edit_ && filterMode_) { SetFocus(edit_); return; }
    if (IsDrivesPath(pane_->Path())) return;
    if (edit_) EndEdit(false);
    filterMode_ = true;
    edit_ = MakeEdit(pane_->Filter());
    SendMessageW(edit_, EM_SETCUEBANNER, TRUE,
                 (LPARAM)(Cfg().layout == 0 ? L"이 폴더에서 찾기 (초성 ㅅㅇ·*.jpg도 됨)" : L"이 폴더에서 거르기 · 초성(ㅅㅇ)·*.jpg도 됨 · Esc 그만"));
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
    bool filter = filterMode_;
    edit_ = nullptr;
    filterMode_ = false;
    RemoveWindowSubclass(e, &AddressBar::EditProc, 1);
    DestroyWindow(e);
    Invalidate();
    if (GetFocus() == nullptr || GetFocus() == e) SetFocus(pane_->List().hwnd());
    if (filter) {
        // 거르기: Esc(go=false)는 그만두기, 그 밖에는 거른 채로 목록으로
        if (!go) pane_->SetFilter(L"");
        return;
    }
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
        // 거르는 중 ↓ 누르면 목록으로 (거른 채로)
        if (w == VK_DOWN && self->filterMode_) { self->EndEdit(true); return 0; }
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
        // 초점을 잃으면: 주소 입력은 취소, 거르기는 거른 채로 닫음
        if (edit_ && (HWND)lp == edit_ && GetFocus() != edit_) EndEdit(filterMode_);
        return 0;
    case WM_COMMAND:
        // 거르기 입력은 칠 때마다 바로 반영
        if (HIWORD(wp) == EN_CHANGE && edit_ && (HWND)lp == edit_ && filterMode_) {
            int len = GetWindowTextLengthW(edit_);
            std::wstring s(len, L'\0');
            GetWindowTextW(edit_, s.data(), len + 1);
            pane_->SetFilter(s);
            return 0;
        }
        break;
    case WM_CTLCOLOREDIT: {
        const auto& c = C();
        if (!editBrush_) editBrush_ = CreateSolidBrush(RGB((c.bgSub >> 16) & 0xFF, (c.bgSub >> 8) & 0xFF, c.bgSub & 0xFF));
        HDC dc = (HDC)wp;
        SetTextColor(dc, RGB((c.text >> 16) & 0xFF, (c.text >> 8) & 0xFF, c.text & 0xFF));
        SetBkColor(dc, RGB((c.bgSub >> 16) & 0xFF, (c.bgSub >> 8) & 0xFF, c.bgSub & 0xFF));
        return (LRESULT)editBrush_;
    }
    case WM_MOUSEMOVE: {
        float x = Dip(GET_X_LPARAM(lp)), y = Dip(GET_Y_LPARAM(lp));
        int hb = -1, hc = -1, hs = -1;
        D2D1_RECT_F chip = FilterChip();
        bool onChip = chip.right > chip.left && x >= chip.left && x < chip.right && y >= chip.top && y < chip.bottom;
        bool onChipX = onChip && x >= chip.right - 24;
        D2D1_RECT_F sb = SearchBox();
        bool onSearch = sb.right > sb.left && x >= sb.left && x < sb.right && y >= sb.top && y < sb.bottom;
        bool onSearchX = onSearch && !pane_->Filter().empty() && !(edit_ && filterMode_) && x >= sb.right - 26;
        if (onSearch != hoverSearch_ || onSearchX != hoverSearchX_) { hoverSearch_ = onSearch; hoverSearchX_ = onSearchX; Invalidate(); }
        if (x < startX_) hb = std::max(0, std::min(NavButtons() - 1, (int)((x - 6) / 30.f)));
        else if (!onChip && !onSearch) for (int i = 0; i < (int)crumbs_.size(); ++i) {
            auto& cr = crumbs_[i];
            if (x >= cr.x && x < cr.x + cr.w) hc = i;
            else if (x >= cr.sepX && x < cr.sepX + 18) hs = i;
        }
        if (hb != hoverBtn_ || hc != hoverCrumb_ || hs != hoverSep_ || onChip != hoverChip_ || onChipX != hoverChipX_) {
            hoverBtn_ = hb; hoverCrumb_ = hc; hoverSep_ = hs; hoverChip_ = onChip; hoverChipX_ = onChipX;
            Invalidate();
        }
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        hoverBtn_ = hoverCrumb_ = hoverSep_ = -1;
        hoverChip_ = hoverChipX_ = hoverSearch_ = hoverSearchX_ = false;
        Invalidate();
        return 0;
    case WM_LBUTTONDOWN: {
        pane_->Host()->PaneActivated(pane_);
        float x = Dip(GET_X_LPARAM(lp)), y = Dip(GET_Y_LPARAM(lp));
        if (x < startX_) {
            int b = (int)((x - 6) / 30.f);
            if (b == 0) pane_->Back(); else if (b == 1) pane_->Forward(); else if (b == 2) pane_->Up();
            else if (b == 3 && NavButtons() > 3) pane_->Refresh(true);
            SetFocus(pane_->List().hwnd());
            return 0;
        }
        D2D1_RECT_F sb = SearchBox();
        if (sb.right > sb.left && x >= sb.left && x < sb.right && y >= sb.top && y < sb.bottom) {
            if (!pane_->Filter().empty() && !(edit_ && filterMode_) && x >= sb.right - 26) {
                pane_->SetFilter(L"");
                SetFocus(pane_->List().hwnd());
            } else BeginFilter();
            return 0;
        }
        D2D1_RECT_F chip = FilterChip();
        if (chip.right > chip.left && x >= chip.left && x < chip.right && y >= chip.top && y < chip.bottom) {
            if (x >= chip.right - 24) { pane_->SetFilter(L""); SetFocus(pane_->List().hwnd()); }
            else BeginFilter();
            return 0;
        }
        for (int i = 0; i < (int)crumbs_.size(); ++i) {
            auto& cr = crumbs_[i];
            if (x >= cr.x && x < cr.x + cr.w) { pane_->Navigate(cr.path); SetFocus(pane_->List().hwnd()); return 0; }
            if (x >= cr.sepX && x < cr.sepX + 18) { ShowChildrenMenu(cr.path, cr.sepX); SetFocus(pane_->List().hwnd()); return 0; }
        }
        BeginEdit();
        return 0;
    }
    case WM_RBUTTONUP: {
        // 뒤로·앞으로 단추 위: 지나온 폴더 목록에서 바로 고르기
        float rx = Dip(GET_X_LPARAM(lp));
        if (rx < startX_) {
            int b = (int)((rx - 6) / 30.f);
            if (b == 0 || b == 1) ShowHistoryMenu(b == 0);
            return 0;
        }
        std::vector<ui::MenuItem> items;
        ui::MenuItem m;
        m.id = 1; m.emoji = L"1F4CB"; m.text = L"주소 복사"; m.disabled = IsDrivesPath(pane_->Path()); items.push_back(m);
        m = {}; m.id = 2; m.emoji = L"270F"; m.text = L"주소 편집"; m.hint = L"Ctrl+L"; items.push_back(m);
        m = {}; m.id = 3; m.emoji = L"1F50D"; m.text = L"이 폴더에서 거르기"; m.hint = L"Ctrl+F"; m.disabled = IsDrivesPath(pane_->Path());
        items.push_back(m);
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
        else if (cmd == 3) BeginFilter();
        return 0;
    }
    case WM_SIZE: {
        // 창 크기가 바뀌면 입력 상자 자리·너비만 맞춤 (입력 중인 글자는 그대로)
        LRESULT r = D2DWindow::OnMessage(msg, wp, lp);
        PlaceEdit();
        return r;
    }
    case WM_DESTROY:
        RevokeDragDrop(hwnd_);
        break;
    }
    return D2DWindow::OnMessage(msg, wp, lp);
}

// ════════════════ CommandBar ════════════════

bool CommandBar::Create(HWND parent) {
    if (!CreateChild(parent)) return false;
    f_ = Format(12.5f);
    btns_ = {
        {kCmdNewFolder, L"1F4C1", L"새 폴더", 0, false, false},
        {kCmdCut, L"2702", L"잘라내기", 1, false, false},
        {kCmdCopy, nullptr, L"복사", 1, false, false},
        {kCmdPaste, nullptr, L"붙여넣기", 1, false, false},
        {kCmdRename, L"270F", L"이름 바꾸기", 1, false, false},
        {kCmdDelete, L"1F5D1", L"삭제", 1, false, false},
        {kCmdSort, nullptr, L"정렬", 2, true, false},
        {kCmdView, nullptr, L"보기", 2, true, false},
        {kCmdUndo, nullptr, L"되돌리기", 3, false, false},
        {kCmdQuick, L"26A1", L"퀵메뉴", 3, false, false},
        {kCmdMore, nullptr, L"", 3, false, false},
        {kCmdPreview, L"1F3DE", L"미리보기", 4, false, true},
        {kCmdSettings, L"2699", L"설정", 4, false, true},
    };
    return true;
}

// 넓으면 모든 단추에 글자, 좁아지면 잘라내기·복사 등은 아이콘만 → 그래도 좁으면 모두 아이콘만
void CommandBar::DoLayout() {
    float W = ClientW();
    if (W == laidW_) return;
    laidW_ = W;
    auto width = [&](const Btn& b, bool label) {
        float w = 36;
        if (label && b.label[0]) w = 10 + 18 + 6 + MeasureText(f_.Get(), b.label) + 10;
        if (b.drop) w += label ? 12 : 10;
        return w;
    };
    for (int mode = 0; mode < 3; ++mode) {
        float x = 8, rightW = 0;
        int lastGroup = -1;
        for (auto& b : btns_) {
            b.showLabel = mode == 0 || (mode == 1 && (b.group == 0 || b.group == 2 || b.group == 4));
            b.w = width(b, b.showLabel);
            if (b.right) { rightW += b.w; continue; }
            if (lastGroup >= 0 && b.group != lastGroup) x += 13;   // 무리 사이 구분선
            lastGroup = b.group;
            b.x = x;
            x += b.w + 2;
        }
        float rx = W - 8;
        for (auto it = btns_.rbegin(); it != btns_.rend(); ++it)
            if (it->right) { rx -= it->w; it->x = rx; rx -= 2; }
        if (x + 16 <= rx || mode == 2) {
            // 그래도 넘치면 오른쪽 단추와 겹치는 것은 감춤
            for (auto& b : btns_) if (!b.right && b.x + b.w > rx - 4) b.w = 0;
            return;
        }
    }
}

D2D1_RECT_F CommandBar::BtnRect(const Btn& b) const { return D2D1::RectF(b.x, 4, b.x + b.w, ClientH() - 5); }

int CommandBar::Hit(float x, float y) const {
    for (int i = 0; i < (int)btns_.size(); ++i) {
        if (btns_[i].w <= 0) continue;
        D2D1_RECT_F r = BtnRect(btns_[i]);
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) return i;
    }
    return -1;
}

POINT CommandBar::AnchorOf(int cmd) {
    DoLayout();
    POINT pt{0, PxI(ClientH() - 4)};
    for (auto& b : btns_) if (b.cmd == cmd) pt.x = PxI(b.x);
    ClientToScreen(hwnd_, &pt);
    return pt;
}

void CommandBar::OnPaint(ID2D1DeviceContext*) {
    const auto& c = C();
    float W = ClientW(), H = ClientH();
    Fill(D2D1::RectF(0, 0, W, H), c.bg);
    LineH(0, W, H - 0.5f, c.line);
    DoLayout();
    int lastGroup = -1;
    for (int i = 0; i < (int)btns_.size(); ++i) {
        const Btn& b = btns_[i];
        if (b.w <= 0) continue;
        if (!b.right && lastGroup >= 0 && b.group != lastGroup) LineV(b.x - 8.5f, 10, H - 11, c.line);
        if (!b.right) lastGroup = b.group;
        bool enabled = true, on = false;
        pane_->Host()->PaneCommandState(pane_, b.cmd, enabled, on);
        D2D1_RECT_F r = BtnRect(b);
        if (on) FillRound(r, 7, c.accentSoft);
        else if (enabled && i == hover_) FillRound(r, 7, press_ == i ? c.hoverStrong : c.hover);
        float cy = (r.top + r.bottom) / 2, ix = b.x + (b.showLabel && b.label[0] ? 10 : (b.w - (b.drop ? 10 : 0) - 18) / 2);
        UINT32 g = enabled ? c.text2 : c.disabled;
        if (b.emoji) Emoji(b.emoji, D2D1::RectF(ix, cy - 9, ix + 18, cy + 9), enabled ? 1.f : 0.35f);
        else if (b.cmd == kCmdCopy || b.cmd == kCmdPaste || b.cmd == kCmdUndo) {
            LineIcon(b.cmd == kCmdCopy ? kIconCopy : b.cmd == kCmdPaste ? kIconPaste : kIconUndo, ix + 9, cy, g);
        } else if (b.cmd == kCmdSort) {
            // ↑↓
            float ax = ix + 5, bx = ix + 13;
            LineV(ax, cy - 6, cy + 6, g, 1.5f); Chevron(ax, cy - 4, 7, 3, g, 1.5f);
            LineV(bx, cy - 6, cy + 6, g, 1.5f); Chevron(bx, cy + 4, 7, 1, g, 1.5f);
        } else if (b.cmd == kCmdView) {
            // ☰ (자세히 목록 모양)
            for (int k = 0; k < 3; ++k) {
                float ly = cy - 5 + k * 5;
                FillRound(D2D1::RectF(ix + 1, ly - 1, ix + 4, ly + 2), 1, g);
                LineH(ix + 6, ix + 17, ly + 0.5f, g, 1.5f);
            }
        } else if (b.cmd == kCmdMore) {
            for (int k = 0; k < 3; ++k) { float dx = ix + 3 + k * 6; FillRound(D2D1::RectF(dx, cy - 1.5f, dx + 3, cy + 1.5f), 1.5f, g); }
        }
        if (b.showLabel && b.label[0]) {
            float tr = r.right - (b.drop ? 20 : 8);
            Text(b.label, f_.Get(), D2D1::RectF(ix + 24, r.top, tr, r.bottom), on ? c.accent : (enabled ? c.text : c.disabled));
        }
        if (b.drop) Chevron(r.right - (b.showLabel ? 12 : 9), cy + 1, 7, 1, g, 1.3f);
    }
}

LRESULT CommandBar::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_SIZE: laidW_ = -1; break;
    case WM_MOUSEMOVE: {
        int h = Hit(Dip(GET_X_LPARAM(lp)), Dip(GET_Y_LPARAM(lp)));
        if (h != hover_) {
            hover_ = h;
            pane_->Host()->PaneCommandHint(pane_, h >= 0 ? btns_[h].cmd : kCmdNone);
            Invalidate();
        }
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (hover_ != -1) { hover_ = -1; pane_->Host()->PaneCommandHint(pane_, kCmdNone); Invalidate(); }
        return 0;
    case WM_LBUTTONDOWN:
        pane_->Host()->PaneActivated(pane_);
        press_ = Hit(Dip(GET_X_LPARAM(lp)), Dip(GET_Y_LPARAM(lp)));
        Invalidate();
        return 0;
    case WM_LBUTTONUP: {
        int h = Hit(Dip(GET_X_LPARAM(lp)), Dip(GET_Y_LPARAM(lp)));
        int p = press_;
        press_ = -1;
        Invalidate();
        if (p < 0 || p != h) return 0;
        bool enabled = true, on = false;
        int cmd = btns_[p].cmd;
        pane_->Host()->PaneCommandState(pane_, cmd, enabled, on);
        if (enabled) pane_->Host()->PaneCommand(pane_, cmd, AnchorOf(cmd));
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && hover_ >= 0) { SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE; }
        break;
    }
    return D2DWindow::OnMessage(msg, wp, lp);
}

// ════════════════ Pane ════════════════
// 네트워크 경로는 시작할 때 확인하지 않음 (응답 없는 서버 때문에 늦게 열리지 않도록)
static bool IsSlowPath(const std::wstring& p) {
    if (p.size() >= 2 && (p[0] == L'\\' || p[0] == L'/') && (p[1] == L'\\' || p[1] == L'/')) return true;
    if (p.size() >= 2 && p[1] == L':') {
        wchar_t root[4] = {p[0], L':', L'\\', 0};
        return GetDriveTypeW(root) == DRIVE_REMOTE;
    }
    return false;
}


bool Pane::Create(HWND parent) {
    return tabs_bar_.Create(parent) && addr_.Create(parent) && cmd_.Create(parent) && list_.Create(parent);
}

float Pane::HeaderDip() { return 38.f + 38.f + (Cfg().layout == 0 ? 40.f : 0.f); }

void Pane::Layout(int x, int y, int w, int h, int tabReserveRight, int listInset) {
    float s = DpiScale(tabs_bar_.hwnd());
    int th = (int)(38 * s), ah = (int)(38 * s), ch = Cfg().layout == 0 ? (int)(40 * s) : 0;
    tabs_bar_.Move(x, y, std::max(0, w - tabReserveRight), th);
    addr_.Move(x, y + th, w, ah);
    if (ch > 0) cmd_.Move(x, y + th + ah, w, ch);
    listInset = std::max(0, std::min(listInset, w - 120));
    list_.Move(x + listInset, y + th + ah + ch, std::max(0, w - listInset), std::max(0, h - th - ah - ch));
}

void Pane::Show(bool on) {
    int cmd = on ? SW_SHOW : SW_HIDE;
    ShowWindow(tabs_bar_.hwnd(), cmd);
    ShowWindow(addr_.hwnd(), cmd);
    ShowWindow(cmd_.hwnd(), on && Cfg().layout == 0 ? SW_SHOW : SW_HIDE);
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
    t->all.clear();
    t->filter.clear();     // 다른 폴더로 가면 거르기는 풂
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

void Pane::JumpBack(int steps) {
    TabState* t = Active();
    if (!t || steps < 1 || steps > (int)t->back.size()) return;
    std::wstring cur = t->path;
    // 건너뛴 곳들은 앞으로 기록에 차례대로 쌓아 둠 (앞으로 가기로 다시 갈 수 있게)
    t->fwd.push_back(cur);
    for (int i = 1; i < steps; ++i) { t->fwd.push_back(t->back.back()); t->back.pop_back(); }
    std::wstring to = t->back.back();
    t->back.pop_back();
    std::wstring from = t->fwd.back();   // 바로 직전에 있던 곳 (상위 폴더로 돌아가면 그 폴더에 포커스)
    std::wstring focus = (!IsDrivesPath(from) && util::PathEquals(util::Parent(from), to)) ? util::FileName(from) : L"";
    if (IsDrivesPath(to) && util::IsDriveRoot(from)) focus = DisplayName(from);
    Navigate(to, false, focus);
}

void Pane::JumpForward(int steps) {
    TabState* t = Active();
    if (!t || steps < 1 || steps > (int)t->fwd.size()) return;
    t->back.push_back(t->path);
    for (int i = 1; i < steps; ++i) { t->back.push_back(t->fwd.back()); t->fwd.pop_back(); }
    std::wstring to = t->fwd.back();
    t->fwd.pop_back();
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
        t->restoreAnchor = (t->anchor >= 0 && t->anchor < (int)t->items.size()) ? t->items[t->anchor].name : L"";
    }
    bool background = t->restoreFromCurrent;   // 뒤에서 다시 읽은 것(파일 변경 감지 등) → 보던 자리 유지
    t->loading = false;
    t->error = L->error;
    int oldTop = t->top, oldFocus = t->focus;
    std::vector<Entry> fresh = std::move(L->items);
    delete L;
    SortEntries(fresh, t->sortKey, t->sortDesc, Cfg().folderOrder);
    for (auto& e : fresh)
        if (!t->restoreSelect.empty() && t->restoreSelect.count(util::Lower(e.name))) e.selected = true;
    if (t->filter.empty()) t->items = std::move(fresh);
    else { t->all = std::move(fresh); ApplyFilter(t); }
    int focus = -1, anchor = -1;
    for (int i = 0; i < (int)t->items.size(); ++i) {
        const Entry& e = t->items[i];
        if (focus < 0 && !t->restoreFocus.empty() && CompareStringOrdinal(e.name.c_str(), -1, t->restoreFocus.c_str(), -1, TRUE) == CSTR_EQUAL)
            focus = i;
        if (anchor < 0 && !t->restoreAnchor.empty() && CompareStringOrdinal(e.name.c_str(), -1, t->restoreAnchor.c_str(), -1, TRUE) == CSTR_EQUAL)
            anchor = i;
    }
    if (focus < 0) focus = t->restoreKeepView ? std::min(oldFocus, (int)t->items.size() - 1) : 0;
    t->focus = std::max(0, focus);
    t->anchor = anchor >= 0 ? anchor : t->focus;
    t->top = t->restoreKeepView ? oldTop : 0;
    t->restoreSelect.clear();
    t->restoreFocus.clear();
    t->restoreAnchor.clear();
    t->restoreKeepView = false;
    t->restoreFromCurrent = false;
    bool again = t->reloadAgain;
    t->reloadAgain = false;
    if (t == Active()) {
        list_.OnItemsChanged(background);
        RequestIcons(t);
        addr_.Refresh();
        if (!pendingRename.empty()) {
            std::wstring name = std::move(pendingRename);
            pendingRename.clear();
            // 새로 만든 항목이 거르기에 걸려 안 보이면 거르기를 풀고 이름 바꾸기
            if (!t->filter.empty() && !util::MatchFilter(name, t->filter)) SetFilter(L"");
            list_.BeginRenameName(name);
        }
        if (again) Refresh(true);
    }
    tabs_bar_.Invalidate();
    host_->PaneChanged(this);
}

void Pane::RequestIcons(TabState* t) {
    // 실제 아이콘이 필요한 항목 (실행 파일·바로 가기·드라이브)
    std::vector<std::pair<size_t, std::wstring>> req;
    for (size_t i = 0; i < t->items.size(); ++i) {
        const Entry& e = t->items[i];
        if (!e.iconExact && shell::NeedsExactIcon(e.name, e.isDir(), e.isDrive)) req.push_back({i, list_.FullPath((int)i)});
    }
    icons_.Cancel();
    icons_.Request(list_.hwnd(), t->generation, std::move(req));
}

// 거르기 적용: all(폴더 전체)에서 맞는 항목만 items로. 보이지 않는 항목은 선택을 풀어 둠
// (보이지 않는 선택 항목이 지우기·옮기기에 끼어들지 않도록)
void Pane::ApplyFilter(TabState* t) {
    t->items.clear();
    for (auto& e : t->all) {
        if (util::MatchFilter(e.name, t->filter)) t->items.push_back(e);
        else e.selected = false;
    }
}

void Pane::SetFilter(const std::wstring& text) {
    TabState* t = Active();
    if (!t || IsDrivesPath(t->path)) return;
    std::wstring nf = util::Trim(text);
    if (nf == t->filter) return;
    std::wstring focusName = (t->focus >= 0 && t->focus < (int)t->items.size()) ? t->items[t->focus].name : L"";
    if (t->filter.empty()) {
        t->all = std::move(t->items);   // 처음 거르기 시작: 지금 목록 전체를 보관
    } else {
        // 거른 목록에서 바꾼 선택·아이콘을 전체 목록에 되돌려 놓음
        std::unordered_map<std::wstring, const Entry*> seen;
        for (auto& e : t->items) seen.emplace(e.name, &e);
        for (auto& e : t->all) {
            auto it = seen.find(e.name);
            if (it != seen.end()) { e.selected = it->second->selected; e.icon = it->second->icon; e.iconExact = it->second->iconExact; }
        }
    }
    t->filter = nf;
    if (nf.empty()) { t->items = std::move(t->all); t->all.clear(); }
    else ApplyFilter(t);
    // 포커스는 같은 항목이 남아 있으면 그대로, 없으면 맨 위
    t->focus = 0;
    for (int i = 0; i < (int)t->items.size(); ++i) if (t->items[i].name == focusName) { t->focus = i; break; }
    t->anchor = t->focus;
    t->top = 0;
    list_.OnItemsChanged();
    RequestIcons(t);
    addr_.Invalidate();
    tabs_bar_.Invalidate();
    host_->PaneChanged(this);
}

void Pane::MoveTab(int from, int to) {
    int n = (int)tabs_.size();
    if (from < 0 || from >= n || to < 0 || to >= n || from == to) return;
    TabState* act = Active();
    auto t = std::move(tabs_[from]);
    tabs_.erase(tabs_.begin() + from);
    tabs_.insert(tabs_.begin() + to, std::move(t));
    for (int i = 0; i < n; ++i) if (tabs_[i].get() == act) active_ = i;
    tabs_bar_.Invalidate();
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

void Pane::RememberClosed(const std::wstring& path) {
    if (path.empty()) return;
    closed_.push_back(path);
    if (closed_.size() > 20) closed_.erase(closed_.begin());
}

bool Pane::ReopenClosedTab() {
    if (closed_.empty()) return false;
    std::wstring p = closed_.back();
    closed_.pop_back();
    // 그사이 지워진 폴더면 남아 있는 가장 가까운 상위 폴더로
    if (!IsDrivesPath(p) && !IsSlowPath(p)) {
        while (!p.empty() && GetFileAttributesW(util::LongPath(p).c_str()) == INVALID_FILE_ATTRIBUTES) p = util::Parent(p);
        if (p.empty()) p = kDrivesPath;
    }
    NewTab(p);
    return true;
}

void Pane::CloseTab(int i) {
    if (tabs_.size() <= 1 || i < 0 || i >= (int)tabs_.size()) return;
    TabState* before = Active();
    RememberClosed(tabs_[i]->path);
    tabs_.erase(tabs_.begin() + i);
    if (active_ >= (int)tabs_.size()) active_ = (int)tabs_.size() - 1;
    else if (i < active_) active_--;
    if (Active() != before) AfterSwitch();
    else { tabs_bar_.Invalidate(); host_->PaneChanged(this); }
}

void Pane::CloseOtherTabs(int keep) {
    if (keep < 0 || keep >= (int)tabs_.size()) return;
    TabState* before = Active();
    for (int i = 0; i < (int)tabs_.size(); ++i) if (i != keep) RememberClosed(tabs_[i]->path);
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
