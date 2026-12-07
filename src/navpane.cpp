#include "navpane.h"
#include "settings.h"
#include "util.h"
#include <shlobj.h>
#include <algorithm>
#include <thread>

using namespace gfx;

NavPane::~NavPane() {
    if (hwnd_) RevokeDragDrop(hwnd_);
    if (drop_) drop_->Release();
}

bool NavPane::Create(HWND parent) {
    if (!CreateChild(parent)) return false;
    f_ = Format(13.f);
    // '내 PC' 아이콘은 윈도 것을 그대로 (탐색기와 같은 모양)
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (SUCCEEDED(SHGetKnownFolderIDList(FOLDERID_ComputerFolder, 0, nullptr, &pidl)) && pidl) {
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(reinterpret_cast<LPCWSTR>(pidl), 0, &sfi, sizeof(sfi), SHGFI_PIDL | SHGFI_SYSICONINDEX | SHGFI_SMALLICON))
            pcIcon_ = sfi.iIcon;
        CoTaskMemFree(pidl);
    }
    // 탐색 창의 폴더·드라이브 위에 파일을 놓으면 그곳으로 복사·이동
    shell::DropTarget::Callbacks cb;
    cb.targetAt = [this](POINT pt) -> std::wstring {
        ScreenToClient(hwnd_, &pt);
        int h = HitItem(Dip(pt.x), Dip(pt.y));
        if (h >= 0 && items_[h].kind == kPC) h = -1;
        if (h != dropHi_) { dropHi_ = h; Invalidate(); }
        return h >= 0 ? items_[h].path : L"";
    };
    cb.hover = [this](POINT, bool on) { if (!on && dropHi_ != -1) { dropHi_ = -1; Invalidate(); } };
    cb.drop = [this](const std::vector<std::wstring>& files, const std::wstring& target, DWORD eff) {
        dropHi_ = -1;
        Invalidate();
        host_->NavDrop(files, target, eff);
    };
    drop_ = new shell::DropTarget(hwnd_, cb);
    RegisterDragDrop(hwnd_, drop_);
    return true;
}

void NavPane::Reload() {
    if (!hwnd_) return;
    uint64_t gen = ++gen_;
    HWND h = hwnd_;
    // 내 PC 목록 읽기(즐겨찾기·자주 쓰는 폴더·드라이브)를 그대로 씀 — 드라이브 이름 읽기가 늦어도 화면은 멈추지 않음
    std::thread([h, gen]() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        auto* L = new Listing(ReadFolder(kDrivesPath, false));
        CoUninitialize();
        if (!PostMessageW(h, WM_APP_NAV_LOADED, (WPARAM)gen, (LPARAM)L)) delete L;
    }).detach();
}

void NavPane::OnLoaded(Listing* L) {
    std::vector<Entry> places, favs, drives;
    for (auto& e : L->items) {
        if (e.place == 2) places.push_back(e);
        else if (e.place == 1) favs.push_back(e);
        else drives.push_back(e);
    }
    auto byRank = [](const Entry& a, const Entry& b) { return a.rank < b.rank; };
    std::stable_sort(places.begin(), places.end(), byRank);
    std::stable_sort(favs.begin(), favs.end(), byRank);
    std::stable_sort(drives.begin(), drives.end(), byRank);
    items_.clear();
    // 윈도 탐색기 순서: 자주 쓰는 폴더 → 고정한 폴더(즐겨찾기) → 내 PC와 드라이브
    for (auto& e : places) items_.push_back({e.name, e.drivePath, kPlace, shell::GenericIconIndex(e.name, true)});
    for (auto& e : favs) items_.push_back({e.name, e.drivePath, kFavorite, shell::GenericIconIndex(e.name, true)});
    items_.push_back({L"내 PC", kDrivesPath, kPC, pcIcon_});
    for (auto& e : drives) items_.push_back({e.name, e.drivePath, kDrive, shell::GenericIconIndex(e.drivePath, false)});
    LayoutRows();
    // 실제 아이콘(바탕 화면·다운로드·드라이브 모양)은 뒤에서 받아 옴
    std::vector<std::pair<size_t, std::wstring>> req;
    for (size_t i = 0; i < items_.size(); ++i)
        if (items_[i].kind != kPC) req.push_back({i, items_[i].path});
    icons_.Request(hwnd_, gen_, std::move(req));
    hover_ = press_ = dropHi_ = -1;
    Invalidate();
}

void NavPane::LayoutRows() {
    float y = 8;
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].kind == kPC && i > 0) y += 13;   // 구분선
        items_[i].y = y;
        y += RowH();
    }
    contentH_ = y + 8;
    ClampScroll();
}

void NavPane::ClampScroll() { scroll_ = std::max(0.f, std::min(scroll_, contentH_ - ClientH())); }

int NavPane::HitItem(float x, float y) const {
    if (x < 0 || x >= ClientW() - 5) return -1;
    y += scroll_;
    for (int i = 0; i < (int)items_.size(); ++i)
        if (y >= items_[i].y && y < items_[i].y + RowH()) return i;
    return -1;
}

ID2D1Bitmap* NavPane::IconBitmap(int index) {
    if (index < 0) return nullptr;
    auto it = bmps_.find(index);
    if (it != bmps_.end()) return it->second.Get();
    Com<ID2D1Bitmap> bmp;
    HICON h = shell::IconFromIndex(index, scale_ >= 1.24f);
    if (h && WIC()) {
        Com<IWICBitmap> wb;
        Com<IWICFormatConverter> conv;
        if (SUCCEEDED(WIC()->CreateBitmapFromHICON(h, wb.Put())) && SUCCEEDED(WIC()->CreateFormatConverter(conv.Put())) &&
            SUCCEEDED(conv->Initialize(wb.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
            dc_->CreateBitmapFromWicBitmap(conv.Get(), nullptr, bmp.Put());
    }
    if (h) DestroyIcon(h);
    bmps_[index] = bmp;
    return bmp.Get();
}

void NavPane::OnPaint(ID2D1DeviceContext*) {
    const auto& c = C();
    float W = ClientW(), H = ClientH();
    Fill(D2D1::RectF(0, 0, W, H), c.bg);
    std::wstring cur = host_->NavCurrentPath();
    // 지금 폴더와 같은 항목을 표시 (같은 폴더가 둘이면 위의 것 하나만)
    int curIdx = -1;
    for (int i = 0; i < (int)items_.size() && curIdx < 0; ++i) {
        const Item& it = items_[i];
        if (it.kind == kPC ? IsDrivesPath(cur) : (!IsDrivesPath(cur) && util::PathEquals(it.path, cur))) curIdx = i;
    }
    for (int i = 0; i < (int)items_.size(); ++i) {
        const Item& it = items_[i];
        float y = it.y - scroll_;
        if (y + RowH() < 0 || y > H) continue;
        if (it.kind == kPC && i > 0) LineH(16, W - 16, y - 6.5f, c.line);
        D2D1_RECT_F r = D2D1::RectF(6, y + 1, W - 9, y + RowH() - 1);
        if (i == curIdx) FillRound(r, 6, c.select);
        else if (i == hover_ || i == dropHi_) FillRound(r, 6, c.hover);
        if (i == dropHi_) StrokeRound(D2D1::RectF(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f), 6, c.accent, 1.5f);
        float x = it.kind == kDrive ? 34.f : 14.f;
        if (it.kind == kPC) Chevron(x - 2, y + RowH() / 2, 7, 1, c.text3, 1.3f);   // 펼쳐진 내 PC
        float ix = it.kind == kPC ? x + 6 : x;
        float cy = y + RowH() / 2;
        if (ID2D1Bitmap* b = IconBitmap(it.icon)) dc_->DrawBitmap(b, D2D1::RectF(ix, cy - 8, ix + 16, cy + 8));
        else Emoji(it.kind == kPC ? L"1F4BB" : it.kind == kDrive ? L"1F4BE" : L"1F4C1", D2D1::RectF(ix, cy - 8, ix + 16, cy + 8));
        float tr = W - 14 - (it.kind == kFavorite ? 16 : 0);
        Text(it.name, f_.Get(), D2D1::RectF(ix + 24, y, tr, y + RowH()), c.text);
        if (it.kind == kFavorite) Emoji(L"2B50", D2D1::RectF(W - 28, cy - 6, W - 16, cy + 6), 0.85f);
    }
    // 오른쪽 경계 (끌어서 너비 조절)
    LineV(W - 0.5f, 0, H, hoverSizer_ || sizing_ ? c.accent : c.line, hoverSizer_ || sizing_ ? 2.f : 1.f);
}

LRESULT NavPane::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_APP_NAV_LOADED: {
        std::unique_ptr<Listing> L(reinterpret_cast<Listing*>(lp));
        if ((uint64_t)wp == gen_) OnLoaded(L.get());
        return 0;
    }
    case WM_APP_ICONSREADY: {
        std::unique_ptr<std::vector<shell::IconResult>> r(reinterpret_cast<std::vector<shell::IconResult>*>(lp));
        if ((uint64_t)wp != gen_) return 0;
        for (auto& x : *r)
            if (x.item < items_.size()) items_[x.item].icon = x.icon;
        Invalidate();
        return 0;
    }
    case WM_SIZE: {
        LRESULT res = D2DWindow::OnMessage(msg, wp, lp);
        ClampScroll();
        return res;
    }
    case WM_MOUSEMOVE: {
        float x = Dip(GET_X_LPARAM(lp)), y = Dip(GET_Y_LPARAM(lp));
        if (sizing_) {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ClientToScreen(hwnd_, &p);
            Cfg().navW = std::clamp(sizeStartW_ + (int)Dip(p.x - (int)sizeStartX_), 140, 420);
            host_->NavResized();
            return 0;
        }
        int h = HitItem(x, y);
        bool hs = OnSizer(x);
        if (h != hover_ || hs != hoverSizer_) { hover_ = h; hoverSizer_ = hs; Invalidate(); }
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (hover_ != -1 || hoverSizer_) { hover_ = -1; hoverSizer_ = false; Invalidate(); }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT p; GetCursorPos(&p); ScreenToClient(hwnd_, &p);
            if (sizing_ || OnSizer(Dip(p.x))) { SetCursor(LoadCursor(nullptr, IDC_SIZEWE)); return TRUE; }
        }
        break;
    case WM_LBUTTONDOWN: {
        float x = Dip(GET_X_LPARAM(lp)), y = Dip(GET_Y_LPARAM(lp));
        if (OnSizer(x)) {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ClientToScreen(hwnd_, &p);
            sizing_ = true;
            sizeStartX_ = (float)p.x;
            sizeStartW_ = Cfg().navW;
            SetCapture(hwnd_);
            Invalidate();
            return 0;
        }
        press_ = HitItem(x, y);
        return 0;
    }
    case WM_LBUTTONUP: {
        if (sizing_) { sizing_ = false; ReleaseCapture(); Invalidate(); return 0; }
        int h = HitItem(Dip(GET_X_LPARAM(lp)), Dip(GET_Y_LPARAM(lp)));
        int p = press_;
        press_ = -1;
        if (h >= 0 && h == p) host_->NavOpen(items_[h].path, 0);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (sizing_ && (HWND)lp != hwnd_) { sizing_ = false; Invalidate(); }
        return 0;
    case WM_MBUTTONUP: {
        int h = HitItem(Dip(GET_X_LPARAM(lp)), Dip(GET_Y_LPARAM(lp)));
        if (h >= 0) host_->NavOpen(items_[h].path, 1);
        return 0;
    }
    case WM_RBUTTONUP: {
        int h = HitItem(Dip(GET_X_LPARAM(lp)), Dip(GET_Y_LPARAM(lp)));
        if (h < 0) return 0;
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ClientToScreen(hwnd_, &pt);
        host_->NavMenu(items_[h].path, items_[h].kind == kFavorite, pt);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        if (contentH_ <= ClientH()) return 0;
        scroll_ -= GET_WHEEL_DELTA_WPARAM(wp) / 120.f * RowH() * 2;
        ClampScroll();
        Invalidate();
        return 0;
    }
    case WM_DESTROY:
        RevokeDragDrop(hwnd_);
        break;
    }
    return D2DWindow::OnMessage(msg, wp, lp);
}
