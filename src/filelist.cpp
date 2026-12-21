#include "filelist.h"
#include "util.h"
#include "settings.h"
#include <cmath>
#include <unordered_map>
#include <uxtheme.h>

using namespace gfx;

FileList::~FileList() {
    if (hwnd_) RevokeDragDrop(hwnd_);
    if (drop_) drop_->Release();
    if (editFont_) DeleteObject(editFont_);
    if (editBrush_) DeleteObject(editBrush_);
}

void FileList::OnThemeChanged() {
    // 스크롤 막대도 테마를 따름
    SetWindowTheme(hwnd_, IsDark() ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    if (editBrush_) { DeleteObject(editBrush_); editBrush_ = nullptr; }
    iconBmps_.clear();
}

void FileList::MakeFonts() {
    fName_ = Format(12.5f);
    fSmall_ = Format(11.5f);
    fHeader_ = Format(11.5f, DWRITE_FONT_WEIGHT_MEDIUM);
    fBig_ = WrapFormat(13.5f, DWRITE_FONT_WEIGHT_MEDIUM);
}

// 글자 크기·글꼴이 바뀜: 글꼴을 새로 만들고, 한 화면에 들어가는 줄 수가 달라지므로 스크롤 막대도 다시 맞춤
void FileList::OnLookChanged() {
    MakeFonts();
    if (editFont_ && !edit_) { DeleteObject(editFont_); editFont_ = nullptr; }
    UpdateScrollBars();
    if (tab_ && tab_->focus >= 0 && tab_->focus < Count()) EnsureVisible(tab_->focus);   // 보던 항목이 화면 밖으로 밀리지 않게
}

bool FileList::Create(HWND parent) {
    if (!CreateChild(parent, 0, WS_VSCROLL | WS_HSCROLL | WS_TABSTOP)) return false;
    MakeFonts();
    colExt_ = (float)Cfg().colExt; colSize_ = (float)Cfg().colSize; colDate_ = (float)Cfg().colDate; colAttr_ = (float)Cfg().colAttr;
    shell::DropTarget::Callbacks cb;
    cb.targetAt = [this](POINT pt) -> std::wstring {
        if (!tab_ || IsDrivesPath(tab_->path)) {
            if (!tab_) return L"";
        }
        ScreenToClient(hwnd_, &pt);
        int i = HitTest(Dip(pt.x), Dip(pt.y));
        if (i >= 0 && tab_->items[i].isDir()) { SetDropHighlight(i); return FullPath(i); }
        SetDropHighlight(-1);
        if (IsDrivesPath(tab_->path)) return L"";
        return tab_->path;
    };
    cb.hover = [this](POINT, bool on) { if (!on) SetDropHighlight(-1); };
    cb.drop = [this](const std::vector<std::wstring>& files, const std::wstring& target, DWORD eff) {
        host_->ListDrop(this, files, target, eff);
    };
    cb.currentFolder = [this]() -> std::wstring { return tab_ && !IsDrivesPath(tab_->path) ? tab_->path : L""; };
    drop_ = new shell::DropTarget(hwnd_, cb);
    RegisterDragDrop(hwnd_, drop_);
    OnThemeChanged();
    return true;
}

void FileList::SetTab(TabState* t) {
    if (edit_) EndRename(false);
    tab_ = t;
    hover_ = -1;
    Relayout();
}

std::wstring FileList::FullPath(int i) const {
    if (!tab_ || i < 0 || i >= Count()) return L"";
    const Entry& e = tab_->items[i];
    if (e.isDrive) return e.drivePath;
    return util::Join(tab_->path, e.name);
}

// ── 배치 계산 ──
int FileList::RowsPerCol() const { return std::max(1, (int)std::floor(ClientH() / RowH())); }
int FileList::VisibleRows() const { return std::max(1, (int)std::floor((ClientH() - HeaderH()) / RowH())); }
float FileList::ColW() const { return tab_ && tab_->colWidthHint > 0 ? tab_->colWidthHint : 220.f; }
int FileList::VisibleCols() const { return std::max(1, (int)std::floor(ClientW() / ColW())); }

D2D1_RECT_F FileList::ItemRect(int i) const {
    if (tab_->viewMode == 1) {
        float y = HeaderH() + (i - tab_->top) * RowH();
        return D2D1::RectF(0, y, ClientW(), y + RowH());
    }
    int rpc = RowsPerCol();
    int col = i / rpc, row = i % rpc;
    float x = (col - tab_->top) * ColW();
    return D2D1::RectF(x, row * RowH(), x + ColW(), row * RowH() + RowH());
}

int FileList::HitTest(float x, float y, bool* onEmpty) const {
    if (onEmpty) *onEmpty = false;
    if (!tab_) return -1;
    int idx;
    if (tab_->viewMode == 1) {
        if (y < HeaderH()) return -1;
        idx = tab_->top + (int)std::floor((y - HeaderH()) / RowH());
    } else {
        int rpc = RowsPerCol();
        int row = (int)std::floor(y / RowH());
        if (row >= rpc || row < 0) { if (onEmpty) *onEmpty = true; return -1; }
        int col = tab_->top + (int)std::floor(x / ColW());
        idx = col * rpc + row;
    }
    if (idx < 0 || idx >= Count()) { if (onEmpty) *onEmpty = true; return -1; }
    return idx;
}

void FileList::UpdateScrollBars() {
    if (!tab_) return;
    static bool inUpdate = false;
    if (inUpdate) return;
    inUpdate = true;
    SCROLLINFO si{sizeof(si)};
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL;
    if (tab_->viewMode == 1) {
        ShowScrollBar(hwnd_, SB_HORZ, FALSE);
        int vis = VisibleRows();
        bool need = Count() > vis;
        ShowScrollBar(hwnd_, SB_VERT, need);
        vis = VisibleRows();
        tab_->top = std::clamp(tab_->top, 0, std::max(0, Count() - vis));
        si.nMin = 0; si.nMax = std::max(0, Count() - 1); si.nPage = vis; si.nPos = tab_->top;
        if (need) SetScrollInfo(hwnd_, SB_VERT, &si, TRUE);
    } else {
        ShowScrollBar(hwnd_, SB_VERT, FALSE);
        int rpc = RowsPerCol();
        int cols = (Count() + rpc - 1) / rpc;
        bool need = cols > VisibleCols();
        ShowScrollBar(hwnd_, SB_HORZ, need);
        rpc = RowsPerCol();
        cols = (Count() + rpc - 1) / rpc;
        int vis = VisibleCols();
        tab_->top = std::clamp(tab_->top, 0, std::max(0, cols - vis));
        si.nMin = 0; si.nMax = std::max(0, cols - 1); si.nPage = vis; si.nPos = tab_->top;
        if (need) SetScrollInfo(hwnd_, SB_HORZ, &si, TRUE);
    }
    inUpdate = false;
}

void FileList::ScrollTo(int top) {
    if (!tab_) return;
    tab_->top = std::max(0, top);
    UpdateScrollBars();
    PositionEdit();
    Invalidate();
}

void FileList::Relayout() {
    UpdateScrollBars();
    PositionEdit();
    Invalidate();
}

// 이름 바꾸는 중에 목록이 움직이면 입력 상자도 그 항목을 따라감
void FileList::PositionEdit() {
    if (!edit_ || !tab_) return;
    int idx = -1;
    for (int i = 0; i < Count(); ++i) if (tab_->items[i].name == editName_) { idx = i; break; }
    if (idx < 0) { SetWindowPos(edit_, nullptr, -10000, -10000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); return; }
    D2D1_RECT_F r = ItemRect(idx);
    bool visible = r.bottom > HeaderH() && r.top < ClientH() && r.right > 0 && r.left < ClientW();
    if (!visible) { SetWindowPos(edit_, nullptr, -10000, -10000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); return; }
    SetWindowPos(edit_, nullptr, PxI(r.left + 26), PxI(r.top), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void FileList::EnsureVisible(int i) {
    if (!tab_ || i < 0 || i >= Count()) return;
    if (tab_->viewMode == 1) {
        int vis = VisibleRows();
        if (i < tab_->top) ScrollTo(i);
        else if (i >= tab_->top + vis) ScrollTo(i - vis + 1);
    } else {
        int col = i / RowsPerCol();
        int vis = VisibleCols();
        if (col < tab_->top) ScrollTo(col);
        else if (col >= tab_->top + vis) ScrollTo(col - vis + 1);
    }
}

void FileList::OnItemsChanged(bool keepScroll) {
    if (!tab_) return;
    // 여러 열 목록의 열 너비: 이름 길이로 어림 (빠르게)
    float maxW = 0;
    size_t n = std::min<size_t>(tab_->items.size(), 3000);
    for (size_t i = 0; i < n; ++i) {
        float w = 0;
        for (wchar_t c : tab_->items[i].name) w += (c < 0x80) ? 6.9f : 12.2f;
        maxW = std::max(maxW, w);
    }
    tab_->colWidthHint = std::clamp(maxW + 24 + 64, 170.f, 380.f);
    if (IsDrivesPath(tab_->path)) tab_->colWidthHint = 300.f;
    tab_->focus = std::clamp(tab_->focus, 0, std::max(0, Count() - 1));
    Relayout();
    if (!keepScroll) EnsureVisible(tab_->focus);
}

void FileList::Changed() {
    host_->ListSelectionChanged(this);
    Invalidate();
}

// ── 선택 ──
void FileList::SetFocusIndex(int index, bool select, bool extend, bool keepOthers) {
    if (!tab_ || Count() == 0) return;
    index = std::clamp(index, 0, Count() - 1);
    auto& it = tab_->items;
    if (extend) {
        if (!keepOthers) for (auto& e : it) e.selected = false;
        int a = std::min(tab_->anchor, index), b = std::max(tab_->anchor, index);
        for (int i = a; i <= b; ++i) it[i].selected = true;
    } else if (select) {
        if (!keepOthers) for (auto& e : it) e.selected = false;
        it[index].selected = true;
        tab_->anchor = index;
    }
    tab_->focus = index;
    EnsureVisible(index);
    Changed();
}

void FileList::SelectAll(bool on) {
    if (!tab_) return;
    for (auto& e : tab_->items) e.selected = on;
    Changed();
}

void FileList::InvertSelection() {
    if (!tab_) return;
    for (auto& e : tab_->items) e.selected = !e.selected;
    Changed();
}

int FileList::SelectedCount() const {
    int n = 0;
    if (tab_) for (auto& e : tab_->items) if (e.selected) ++n;
    return n;
}

uint64_t FileList::SelectedBytes() const {
    uint64_t n = 0;
    if (tab_) for (auto& e : tab_->items) if (e.selected && !e.isDir()) n += e.size;
    return n;
}

std::vector<int> FileList::SelectedIndexes() const {
    std::vector<int> v;
    if (!tab_) return v;
    for (int i = 0; i < Count(); ++i) if (tab_->items[i].selected) v.push_back(i);
    return v;
}

std::vector<int> FileList::TargetIndexes() const {
    std::vector<int> v = SelectedIndexes();
    if (v.empty() && tab_ && Count() > 0 && tab_->focus >= 0 && tab_->focus < Count()) v.push_back(tab_->focus);
    return v;
}

// ── 그리기 ──
ID2D1Bitmap* FileList::IconBitmap(int index) {
    if (index < 0) return nullptr;
    auto it = iconBmps_.find(index);
    if (it != iconBmps_.end()) return it->second.Get();
    Com<ID2D1Bitmap> bmp;
    HICON h = shell::IconFromIndex(index, scale_ >= 1.24f);
    if (h && WIC()) {
        Com<IWICBitmap> wb;
        Com<IWICFormatConverter> conv;
        if (SUCCEEDED(WIC()->CreateBitmapFromHICON(h, wb.Put())) && SUCCEEDED(WIC()->CreateFormatConverter(conv.Put())) &&
            SUCCEEDED(conv->Initialize(wb.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
            dc_->CreateBitmapFromWicBitmap(conv.Get(), nullptr, bmp.Put());
        }
    }
    if (h) DestroyIcon(h);
    iconBmps_[index] = bmp;
    return bmp.Get();
}

void FileList::PaintItemCell(int i, const D2D1_RECT_F& r, bool details) {
    Entry& e = tab_->items[i];
    const auto& c = C();
    bool active = host_->ListIsActive(this);
    if (e.selected) Fill(r, active ? c.select : c.selectIdle);
    else if (i == hover_) Fill(r, c.hover);
    if (i == dropHi_) StrokeRound(D2D1::RectF(r.left + 1, r.top + 1, r.right - 1, r.bottom - 1), 4, c.accent, 1.5f);
    if (i == tab_->focus && focused_ && active)
        StrokeRound(D2D1::RectF(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f), 3, c.accent, 1.f);

    // 처음엔 종류별 공통 아이콘(빠름), 드라이브·자주 쓰는 폴더는 곧 실제 아이콘으로 바뀜
    if (e.icon < 0) e.icon = shell::GenericIconIndex(e.isDrive && !e.place ? e.drivePath : e.name, e.isDir() && (!e.isDrive || e.place));
    float x = r.left + 6;
    if (ID2D1Bitmap* bmp = IconBitmap(e.icon)) {
        float y = (r.top + r.bottom) / 2 - 8;
        dc_->DrawBitmap(bmp, D2D1::RectF(x, y, x + 16, y + 16), (e.isHidden() ? 0.55f : 1.f), D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }
    x += 22;
    UINT32 tc = e.isHidden() ? c.hiddenText : c.text;
    float right = r.right - 6;
    if (!details) {
        // 여러 열 목록: 이름 + 오른쪽에 작은 크기
        std::wstring sz;
        if (e.isDrive) sz = e.total ? util::FormatSizeShort(e.free) + L" 남음" : L"";
        else if (!e.isDir()) sz = util::FormatSizeShort(e.size);
        // 칸마다 글자 폭을 재지 않고 고정 폭 (그리기 빠르게)
        float szW = sz.empty() ? 0 : (e.isDrive ? 82.f : 50.f);
        Text(e.name, fName_.Get(), D2D1::RectF(x, r.top, right - szW, r.bottom), tc);
        if (!sz.empty()) Text(sz, fSmall_.Get(), D2D1::RectF(right - szW, r.top, right, r.bottom), c.text3, DWRITE_TEXT_ALIGNMENT_TRAILING);
        return;
    }
    float W = r.right;
    float xs[4];
    bool sh[4];
    ColumnX(W, xs, sh);
    float xExt = xs[0], xSize = xs[1], xDate = xs[2], xAttr = xs[3];
    if (e.isDrive) {
        // 내 PC는 열이 둘(이름 · 위치·남은 공간)
        xExt = std::max(W - colAttr_ - colDate_ - colSize_ - colExt_, x + 80);
    }
    std::wstring nameShown = e.name;
    std::wstring ext;
    if (!e.isDir() && sh[0]) {   // 확장자 열을 감췄으면 이름에 붙여 보여 줌
        ext = util::Extension(e.name);
        if (!ext.empty()) nameShown = util::StripExtension(e.name);
    }
    Text(nameShown, fName_.Get(), D2D1::RectF(x, r.top, xExt - 8, r.bottom), tc);
    if (e.isDrive) {
        // 내 PC: 드라이브는 사용량 막대 + 남은 공간, 자주 쓰는 폴더·즐겨찾기는 실제 위치를 흐리게
        float cy = (r.top + r.bottom) / 2;
        if (e.place) {
            Text(e.drivePath, fSmall_.Get(), D2D1::RectF(xExt, r.top, W - 6, r.bottom), c.text3);
        } else if (e.total) {
            float barW = std::clamp((W - 8 - xExt) * 0.35f, 60.f, 140.f);
            D2D1_RECT_F bar = D2D1::RectF(xExt, cy - 3, xExt + barW, cy + 3);
            FillRound(bar, 3, c.bgBar);
            double used = 1.0 - (double)e.free / (double)e.total;
            used = std::clamp(used, 0.0, 1.0);
            if (used > 0) FillRound(D2D1::RectF(bar.left, bar.top, bar.left + (float)(barW * used), bar.bottom), 3, used >= 0.9 ? c.danger : c.accent);
            Text(util::FormatSize(e.free) + L" 남음 / " + util::FormatSize(e.total), fSmall_.Get(),
                 D2D1::RectF(xExt + barW + 10, r.top, W - 6, r.bottom), used >= 0.9 ? c.danger : c.text2);
        }
        return;
    }
    if (sh[0]) Text(ext, fSmall_.Get(), D2D1::RectF(xExt, r.top, xSize - 6, r.bottom), c.text3);
    if (sh[1] && !e.isDir()) Text(util::FormatSize(e.size), fSmall_.Get(), D2D1::RectF(xSize, r.top, xDate - 10, r.bottom), c.text2, DWRITE_TEXT_ALIGNMENT_TRAILING);
    if (sh[2]) Text(util::FormatTime(e.mtime), fSmall_.Get(), D2D1::RectF(xDate, r.top, xAttr - 6, r.bottom), c.text2);
    if (sh[3]) Text(util::FormatAttrs(e.attrs), fSmall_.Get(), D2D1::RectF(xAttr, r.top, W - 4, r.bottom), c.text3);
}

void FileList::ColumnX(float W, float x[4], bool show[4]) const {
    const float cw[4] = {colExt_, colSize_, colDate_, colAttr_};
    const int hideOrder[4] = {3, 0, 1, 2};
    for (int i = 0; i < 4; ++i) show[i] = true;
    for (int k = 0;; ++k) {
        float pos = W;
        for (int i = 3; i >= 0; --i) {
            if (show[i]) pos -= cw[i];
            x[i] = pos;
        }
        if (pos - 28 >= 170 || k == 4) return;
        show[hideOrder[k]] = false;
    }
}

void FileList::PaintDetails() {
    const auto& c = C();
    float W = ClientW();
    // 머리글
    D2D1_RECT_F h = D2D1::RectF(0, 0, W, HeaderH());
    Fill(h, c.bgSub);
    LineH(0, W, HeaderH() - 0.5f, c.line);
    if (IsDrivesPath(tab_->path)) {
        float xExt = std::max(W - colAttr_ - colDate_ - colSize_ - colExt_, 108.f);
        // 내 PC: 정렬 없이 고정 순서라 머리글도 단순하게
        Text(L"이름", fHeader_.Get(), D2D1::RectF(28, 0, xExt - 8, HeaderH()), c.text2);
        Text(L"위치 · 남은 공간", fHeader_.Get(), D2D1::RectF(xExt, 0, W - 6, HeaderH()), c.text2);
        LineV(xExt - 4, 6, HeaderH() - 6, c.line);
        int vis = VisibleRows() + 1;
        for (int i = tab_->top; i < Count() && i < tab_->top + vis; ++i) PaintItemCell(i, ItemRect(i), true);
        return;
    }
    float xs[4];
    bool sh[4];
    ColumnX(W, xs, sh);
    struct Col { const wchar_t* t; float x, w; int key; DWRITE_TEXT_ALIGNMENT al; bool show; };
    Col cols[] = {{L"이름", 28, xs[0] - 28, 0, DWRITE_TEXT_ALIGNMENT_LEADING, true},
                  {L"확장자", xs[0], colExt_, 1, DWRITE_TEXT_ALIGNMENT_LEADING, sh[0]},
                  {L"크기", xs[1], colSize_ - 10, 2, DWRITE_TEXT_ALIGNMENT_TRAILING, sh[1]},
                  {L"수정한 날짜", xs[2], colDate_, 3, DWRITE_TEXT_ALIGNMENT_LEADING, sh[2]},
                  {L"속성", xs[3], colAttr_, 4, DWRITE_TEXT_ALIGNMENT_LEADING, sh[3]}};
    for (auto& col : cols) {
        if (!col.show) continue;
        UINT32 tc = (tab_->sortKey == col.key) ? c.accent : c.text2;
        Text(col.t, fHeader_.Get(), D2D1::RectF(col.x, 0, col.x + col.w, HeaderH()), tc, col.al);
        if (tab_->sortKey == col.key) {
            float tw = MeasureText(fHeader_.Get(), col.t);
            float ax = col.al == DWRITE_TEXT_ALIGNMENT_TRAILING ? col.x + col.w - tw - 9 : col.x + tw + 8;
            Chevron(ax, HeaderH() / 2, 7, tab_->sortDesc ? 1 : 3, c.accent, 1.3f);
        }
        if (col.key > 0) LineV(col.x - 4, 6, HeaderH() - 6, c.line);
    }
    int vis = VisibleRows() + 1;
    for (int i = tab_->top; i < Count() && i < tab_->top + vis; ++i) PaintItemCell(i, ItemRect(i), true);
}

void FileList::PaintList() {
    int rpc = RowsPerCol();
    int first = tab_->top * rpc;
    int last = std::min(Count(), (tab_->top + VisibleCols() + 1) * rpc);
    for (int i = first; i < last; ++i) PaintItemCell(i, ItemRect(i), false);
}

void FileList::PaintEmptyState() {
    const auto& c = C();
    std::wstring msg;
    const wchar_t* emoji = L"1F4C2";
    if (tab_->loading) {
        if (GetTickCount64() - tab_->loadStart < 250) return;
        msg = L"불러오는 중…";
        emoji = L"23F3";
    } else if (tab_->error) {
        msg = L"폴더를 열 수 없음\n" + util::ErrorText(tab_->error);
        emoji = L"1F6AB";
    } else if (!tab_->filter.empty()) {
        msg = L"'" + tab_->filter + L"'와(과) 맞는 항목 없음\nEsc를 누르면 거르기를 그만둠";
        emoji = L"1F50D";
    } else msg = L"빈 폴더\n파일을 끌어다 놓거나 Ctrl+V로 붙여넣기 · Ctrl+Shift+N으로 새 폴더";
    float top = HeaderH() + 56;
    float cx = ClientW() / 2;
    Emoji(emoji, D2D1::RectF(cx - 22, top, cx + 22, top + 44), 0.9f);
    TextTop(msg, fBig_.Get(), D2D1::RectF(24, top + 56, ClientW() - 24, top + 120), c.text3, DWRITE_TEXT_ALIGNMENT_CENTER);
}

void FileList::OnPaint(ID2D1DeviceContext*) {
    if (!tab_) return;
    if (tab_->viewMode == 1) PaintDetails();
    else PaintList();
    if (Count() == 0) PaintEmptyState();
    const auto& c = C();
    if (banding_) {
        D2D1_RECT_F r = D2D1::RectF(std::min(bandStart_.x, bandEnd_.x), std::min(bandStart_.y, bandEnd_.y),
                                    std::max(bandStart_.x, bandEnd_.x), std::max(bandStart_.y, bandEnd_.y));
        Fill(r, c.accent, 0.12f);
        Stroke(r, c.accent, 1);
    }
    // 이름 입력 이동 표시
    if (!typeBuf_.empty() && GetTickCount64() - typeTime_ < 1200) {
        float w = MeasureText(fName_.Get(), typeBuf_) + 24;
        D2D1_RECT_F r = D2D1::RectF(ClientW() - w - 10, HeaderH() + 8, ClientW() - 10, HeaderH() + 34);
        FillRound(r, 7, c.overlay, 0.88f);
        Text(typeBuf_, fName_.Get(), D2D1::RectF(r.left + 12, r.top, r.right - 8, r.bottom), c.overlayText);
    }
}

// ── 입력 ──
int FileList::HeaderSplitAt(float x) const {
    if (!tab_ || tab_->viewMode != 1 || IsDrivesPath(tab_->path)) return -1;
    float xs[4];
    bool sh[4];
    ColumnX(ClientW(), xs, sh);
    for (int i = 0; i < 4; ++i) if (sh[i] && std::fabs(x - (xs[i] - 4)) <= 4) return i;
    return -1;
}

void FileList::HeaderClick(float x) {
    float xs[4];
    bool sh[4];
    ColumnX(ClientW(), xs, sh);
    int key = 0;
    for (int i = 3; i >= 0 && key == 0; --i) if (sh[i] && x >= xs[i]) key = i + 1;
    if (tab_->sortKey == key) SetSort(key, !tab_->sortDesc);
    else SetSort(key, key == 2 || key == 3);
}

void FileList::SetSort(int key, bool desc) {
    if (!tab_ || IsDrivesPath(tab_->path)) return;
    tab_->sortKey = std::max(0, std::min(4, key));
    tab_->sortDesc = desc;
    std::wstring focusName = (tab_->focus >= 0 && tab_->focus < Count()) ? tab_->items[tab_->focus].name : L"";
    SortEntries(tab_->items, tab_->sortKey, tab_->sortDesc, Cfg().folderOrder);
    if (!tab_->filter.empty()) SortEntries(tab_->all, tab_->sortKey, tab_->sortDesc, Cfg().folderOrder);
    for (int i = 0; i < Count(); ++i) if (tab_->items[i].name == focusName) { tab_->focus = i; break; }
    EnsureVisible(tab_->focus);
    Changed();
}

void FileList::OnKeyDown(UINT vk) {
    if (!tab_) return;
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
    int f = tab_->focus;
    int n = Count();
    int step = 0;
    bool list = tab_->viewMode == 0;
    int rpc = RowsPerCol();
    if (!alt) {
        switch (vk) {
        case VK_UP: step = -1; break;
        case VK_DOWN: step = 1; break;
        case VK_LEFT: if (list) step = -rpc; break;
        case VK_RIGHT: if (list) step = rpc; break;
        case VK_PRIOR: step = list ? -rpc * VisibleCols() : -VisibleRows(); break;
        case VK_NEXT: step = list ? rpc * VisibleCols() : VisibleRows(); break;
        case VK_HOME: step = -n; break;
        case VK_END: step = n; break;
        }
    }
    if (step != 0 && n > 0) {
        int target = std::clamp(f + step, 0, n - 1);
        if (list && (vk == VK_LEFT || vk == VK_RIGHT) && f + step >= n) target = n - 1;
        if (shift) SetFocusIndex(target, true, true, ctrl);
        else if (ctrl) SetFocusIndex(target, false, false, true);
        else SetFocusIndex(target, true, false, false);
        typeBuf_.clear();
        return;
    }
    if (vk == VK_SPACE && !alt && !typeBuf_.empty() && GetTickCount64() - typeTime_ < 1000) return; // 이름 입력 중 공백
    // 하나 선택: Insert는 선택하고 다음 줄로, Ctrl+Space는 그 자리에서 (Space는 미리보기)
    if ((vk == VK_INSERT && !alt && !ctrl && !shift) || (vk == VK_SPACE && ctrl && !alt)) {
        if (n == 0) return;
        tab_->items[f].selected = !tab_->items[f].selected;
        tab_->anchor = f;
        if (vk == VK_INSERT && f < n - 1) tab_->focus = f + 1;
        EnsureVisible(tab_->focus);
        Changed();
        return;
    }
    if (vk == VK_ESCAPE && !typeBuf_.empty()) { typeBuf_.clear(); Invalidate(); return; }
    if (host_->ListKey(this, vk, ctrl, shift, alt)) return;
    if (vk == VK_RETURN && n > 0) { host_->ListOpen(this, f); return; }
    if (vk == VK_ESCAPE) { if (SelectedCount()) SelectAll(false); return; }
}

void FileList::OnChar(wchar_t ch) {
    if (!tab_ || ch < 32 || ch == 127) return;
    if (GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) return;
    ULONGLONG now = GetTickCount64();
    if (now - typeTime_ > 1000) typeBuf_.clear();
    if (ch == L' ' && typeBuf_.empty()) return;
    typeBuf_ += ch;
    typeTime_ = now;
    int n = Count();
    int start = typeBuf_.size() == 1 ? tab_->focus + 1 : tab_->focus;
    for (int k = 0; k < n; ++k) {
        int i = (start + k) % n;
        if (util::StartsWithNoCase(tab_->items[i].name, typeBuf_)) { SetFocusIndex(i, true, false, false); break; }
    }
    Invalidate();
    SetTimer(hwnd_, 2, 1300, nullptr);
}

void FileList::OnLButtonDown(int px, int py, WPARAM keys, bool dbl) {
    SetFocus(hwnd_);
    host_->ListActivated(this);
    if (!tab_) return;
    float x = Dip(px), y = Dip(py);
    if (tab_->viewMode == 1 && y < HeaderH()) {
        int sp = HeaderSplitAt(x);
        if (sp >= 0) {
            // 열 경계 끌기 시작 (두 번 누르면 기본 너비)
            if (dbl) {
                float def[4] = {64, 84, 124, 52};
                float* w[4] = {&colExt_, &colSize_, &colDate_, &colAttr_};
                *w[sp] = def[sp];
                Cfg().colExt = (int)colExt_; Cfg().colSize = (int)colSize_; Cfg().colDate = (int)colDate_; Cfg().colAttr = (int)colAttr_;
                Invalidate();
                return;
            }
            splitDrag_ = sp;
            splitStartX_ = x;
            float* w[4] = {&colExt_, &colSize_, &colDate_, &colAttr_};
            splitStartW_ = *w[sp];
            SetCapture(hwnd_);
            return;
        }
        if (!dbl && !IsDrivesPath(tab_->path)) HeaderClick(x);
        return;
    }
    bool empty = false;
    int i = HitTest(x, y, &empty);
    bool ctrl = (keys & MK_CONTROL) != 0, shift = (keys & MK_SHIFT) != 0;
    if (dbl) { if (i >= 0) host_->ListOpen(this, i); return; }
    if (i >= 0) {
        if (ctrl && !shift) {
            tab_->items[i].selected = !tab_->items[i].selected;
            tab_->focus = tab_->anchor = i;
            Changed();
        } else if (shift) {
            SetFocusIndex(i, true, true, ctrl);
        } else if (!tab_->items[i].selected) {
            SetFocusIndex(i, true, false, false);
        } else {
            tab_->focus = i;
            pendingSingle_ = i;
            Changed();
        }
        POINT sp{px, py};
        ClientToScreen(hwnd_, &sp);
        if (DragDetect(hwnd_, sp)) {
            pendingSingle_ = -1;
            std::vector<std::wstring> paths;
            for (int k : SelectedIndexes()) paths.push_back(FullPath(k));
            // 내 PC(드라이브·자주 쓰는 폴더)에서 끌면 옮기기는 막고 복사·바로 가기만
            if (!paths.empty()) shell::DoDrag(hwnd_, paths, !IsDrivesPath(tab_->path));
        } else if (pendingSingle_ >= 0) {
            SetFocusIndex(pendingSingle_, true, false, false);
            pendingSingle_ = -1;
        }
        return;
    }
    // 빈 곳: 끌어서 선택
    if (!ctrl) SelectAll(false);
    banding_ = true;
    bandStart_ = bandEnd_ = D2D1::Point2F(x, y);
    bandBase_.clear();
    for (auto& e : tab_->items) bandBase_.push_back(e.selected);
    SetCapture(hwnd_);
}

void FileList::OnMouseMove(int px, int py, WPARAM) {
    if (!tab_) return;
    float x = Dip(px), y = Dip(py);
    if (splitDrag_ >= 0) {
        // 열은 오른쪽에 붙어 있어 경계를 왼쪽으로 끌면 오른쪽 열이 넓어짐
        float* w[4] = {&colExt_, &colSize_, &colDate_, &colAttr_};
        float mins[4] = {36, 40, 60, 36};
        *w[splitDrag_] = std::clamp(splitStartW_ + (splitStartX_ - x), mins[splitDrag_], 400.f);
        Invalidate();
        return;
    }
    if (banding_) {
        bandEnd_ = D2D1::Point2F(x, y);
        D2D1_RECT_F b = D2D1::RectF(std::min(bandStart_.x, x), std::min(bandStart_.y, y), std::max(bandStart_.x, x), std::max(bandStart_.y, y));
        int n = Count();
        int first, last;
        if (tab_->viewMode == 1) { first = tab_->top; last = std::min(n, tab_->top + VisibleRows() + 1); }
        else { int rpc = RowsPerCol(); first = tab_->top * rpc; last = std::min(n, (tab_->top + VisibleCols() + 1) * rpc); }
        for (int i = first; i < last; ++i) {
            D2D1_RECT_F r = ItemRect(i);
            if (tab_->viewMode == 1) r.right = std::min(r.right, 28 + 260.f);
            bool hit = !(r.right < b.left || r.left > b.right || r.bottom < b.top || r.top > b.bottom);
            tab_->items[i].selected = (i < (int)bandBase_.size() && bandBase_[i]) || hit;
        }
        Changed();
        return;
    }
    int h = HitTest(x, y);
    if (h != hover_) {
        hover_ = h;
        Invalidate();
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&tme);
    }
}

void FileList::OnLButtonUp(int, int) {
    if (splitDrag_ >= 0) {
        splitDrag_ = -1;
        ReleaseCapture();
        Cfg().colExt = (int)colExt_; Cfg().colSize = (int)colSize_; Cfg().colDate = (int)colDate_; Cfg().colAttr = (int)colAttr_;
        return;
    }
    if (banding_) {
        banding_ = false;
        ReleaseCapture();
        Invalidate();
    }
}

// ── 이름 바꾸기 ──
void FileList::BeginRenameName(const std::wstring& name, const std::wstring& initialText) {
    if (!tab_) return;
    for (int i = 0; i < Count(); ++i)
        if (CompareStringOrdinal(tab_->items[i].name.c_str(), -1, name.c_str(), -1, TRUE) == CSTR_EQUAL) {
            SetFocusIndex(i, true, false, false);
            BeginRename(i, initialText);
            return;
        }
}

void FileList::BeginRename(int index, const std::wstring& initialText) {
    if (!tab_ || index < 0 || index >= Count() || tab_->items[index].isDrive) return;
    if (edit_) EndRename(false);
    EnsureVisible(index);
    D2D1_RECT_F r = ItemRect(index);
    float x = r.left + 26;
    float w = (tab_->viewMode == 1) ? std::max(240.f, ClientW() * 0.45f) : std::max(ColW() - 26, 200.f);
    editName_ = tab_->items[index].name;
    editPath_ = FullPath(index);
    if (!editFont_) {
        gfx::EnsureGdiFonts();
        LOGFONTW lf{};
        lf.lfHeight = -PxI(12.5f);
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfQuality = CLEARTYPE_QUALITY;
        wcsncpy_s(lf.lfFaceName, gfx::BodyFont(), _TRUNCATE);
        editFont_ = CreateFontIndirectW(&lf);
    }
    // 고쳐 쓰던 글자가 있으면(이름이 잘못돼 다시 연 경우) 그대로 이어서
    const std::wstring& shown = initialText.empty() ? editName_ : initialText;
    edit_ = CreateWindowExW(0, L"EDIT", shown.c_str(), WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                            PxI(x), PxI(r.top), PxI(w), PxI(RowH()), hwnd_, nullptr, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(edit_, WM_SETFONT, (WPARAM)editFont_, TRUE);
    SetWindowSubclass(edit_, &FileList::EditProc, 1, (DWORD_PTR)this);
    const Entry& e = tab_->items[index];
    int selEnd = (int)shown.size();
    if (!e.isDir()) { std::wstring stem = util::StripExtension(shown); selEnd = (int)stem.size(); }
    SendMessageW(edit_, EM_SETSEL, 0, selEnd);
    SetFocus(edit_);
}

void FileList::EndRename(bool commit) {
    if (!edit_) return;
    HWND e = edit_;
    edit_ = nullptr;
    int len = GetWindowTextLengthW(e);
    std::wstring s(len, L'\0');
    GetWindowTextW(e, s.data(), len + 1);
    RemoveWindowSubclass(e, &FileList::EditProc, 1);
    DestroyWindow(e);
    std::wstring from = editPath_, oldName = editName_;
    editPath_.clear(); editName_.clear();
    if (GetFocus() == nullptr || GetFocus() == e) SetFocus(hwnd_);
    if (commit && !from.empty() && s != oldName) host_->ListRename(this, from, s);
    Invalidate();
}

LRESULT CALLBACK FileList::EditProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR ref) {
    auto* self = reinterpret_cast<FileList*>(ref);
    switch (m) {
    case WM_GETDLGCODE: return DLGC_WANTALLKEYS | DefSubclassProc(h, m, w, l);
    case WM_KEYDOWN:
        if (w == VK_RETURN || w == VK_TAB) { self->EndRename(true); return 0; }
        if (w == VK_ESCAPE) { self->EndRename(false); return 0; }
        break;
    case WM_CHAR:
        if (w == VK_RETURN || w == VK_ESCAPE || w == VK_TAB) return 0;
        break;
    case WM_KILLFOCUS:
        // 입력 상자 자신의 메시지 처리 중에 없애지 않도록 늦춰서 확정
        if (self->edit_ == h) PostMessageW(self->hwnd_, WM_APP_ENDEDIT, 0, (LPARAM)h);
        break;
    }
    return DefSubclassProc(h, m, w, l);
}

void FileList::ApplyIcons(uint64_t gen, std::vector<shell::IconResult>* r) {
    if (tab_ && gen == tab_->generation) {
        std::unordered_map<std::wstring, size_t> byName;  // 정렬·거르기로 자리가 바뀐 경우에만 만듦
        for (auto& x : *r) {
            // 그사이 정렬이 바뀌었을 수 있어 이름으로 확인
            size_t i = x.item;
            if (i >= tab_->items.size() || (!tab_->items[i].isDrive && tab_->items[i].name != x.name)) {
                if (byName.empty()) for (size_t k = 0; k < tab_->items.size(); ++k) byName.emplace(tab_->items[k].name, k);
                auto it = byName.find(x.name);
                i = it == byName.end() ? tab_->items.size() : it->second;
            }
            if (i < tab_->items.size()) { tab_->items[i].icon = x.icon; tab_->items[i].iconExact = true; }
        }
        Invalidate();
    }
    delete r;
}

LRESULT FileList::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    LRESULT mr = 0;
    if ((msg == WM_INITMENUPOPUP || msg == WM_DRAWITEM || msg == WM_MEASUREITEM || msg == WM_MENUCHAR) &&
        shell::HandleMenuMessage(msg, wp, lp, &mr))
        return mr;
    switch (msg) {
    case WM_GETDLGCODE: return DLGC_WANTALLKEYS | DLGC_WANTCHARS | DLGC_WANTARROWS | DLGC_WANTTAB;
    case WM_SETFOCUS: focused_ = true; host_->ListActivated(this); Invalidate(); return 0;
    case WM_KILLFOCUS: focused_ = false; Invalidate(); return 0;
    case WM_KEYUP:
        // Shift만 눌렀다 뗐는지 (다른 키·클릭과 섞이면 아님)
        if (wp == VK_SHIFT && shiftTap_) { shiftTap_ = false; host_->ListShiftTap(this); return 0; }
        break;
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (wp == VK_SHIFT) { if (!(lp & 0x40000000)) shiftTap_ = true; return 0; }
        shiftTap_ = false;
        if (msg == WM_SYSKEYDOWN && (wp == VK_F4 || (wp != VK_LEFT && wp != VK_RIGHT && wp != VK_UP && wp != VK_DOWN &&
            wp != VK_RETURN && !(wp >= VK_F1 && wp <= VK_F12) && wp != VK_OEM_3 && !(wp >= '0' && wp <= '9') &&
            !(wp >= 'A' && wp <= 'Z'))))
            break;
        OnKeyDown((UINT)wp);
        return 0;
    case WM_SYSCHAR: return 0;
    case WM_CHAR: OnChar((wchar_t)wp); return 0;
    case WM_TIMER:
        if (wp == 2 || wp == 3) { KillTimer(hwnd_, (UINT_PTR)wp); Invalidate(); }
        return 0;
    case WM_APP_ICONSREADY:
        ApplyIcons((uint64_t)wp, reinterpret_cast<std::vector<shell::IconResult>*>(lp));
        return 0;
    case WM_APP_ENDEDIT:
        if (edit_ && (HWND)lp == edit_ && GetFocus() != edit_) EndRename(true);
        return 0;
    case WM_CTLCOLOREDIT: {
        const auto& c = C();
        if (!editBrush_) editBrush_ = CreateSolidBrush(RGB((c.bg >> 16) & 0xFF, (c.bg >> 8) & 0xFF, c.bg & 0xFF));
        HDC dc = (HDC)wp;
        SetTextColor(dc, RGB((c.text >> 16) & 0xFF, (c.text >> 8) & 0xFF, c.text & 0xFF));
        SetBkColor(dc, RGB((c.bg >> 16) & 0xFF, (c.bg >> 8) & 0xFF, c.bg & 0xFF));
        return (LRESULT)editBrush_;
    }
    case WM_DESTROY:
        RevokeDragDrop(hwnd_);
        break;
    case WM_CAPTURECHANGED:
        // 끌기 도중 다른 창으로 넘어가면 끌기를 끝냄
        if ((HWND)lp != hwnd_) {
            if (banding_) { banding_ = false; Invalidate(); }
            if (splitDrag_ >= 0) {
                splitDrag_ = -1;
                Cfg().colExt = (int)colExt_; Cfg().colSize = (int)colSize_; Cfg().colDate = (int)colDate_; Cfg().colAttr = (int)colAttr_;
            }
        }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && tab_ && tab_->viewMode == 1) {
            POINT p; GetCursorPos(&p); ScreenToClient(hwnd_, &p);
            if ((Dip(p.y) < HeaderH() && HeaderSplitAt(Dip(p.x)) >= 0) || splitDrag_ >= 0) {
                SetCursor(LoadCursor(nullptr, IDC_SIZEWE));
                return TRUE;
            }
        }
        break;
    case WM_LBUTTONDOWN: shiftTap_ = false; OnLButtonDown(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), wp, false); return 0;
    case WM_LBUTTONDBLCLK: OnLButtonDown(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), wp, true); return 0;
    case WM_LBUTTONUP: OnLButtonUp(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); return 0;
    case WM_MOUSEMOVE: OnMouseMove(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), wp); return 0;
    case WM_MOUSELEAVE: if (hover_ != -1) { hover_ = -1; Invalidate(); } return 0;
    case WM_MBUTTONDOWN: {
        shiftTap_ = false;
        SetFocus(hwnd_);
        int i = HitTest(Dip(GET_X_LPARAM(lp)), Dip(GET_Y_LPARAM(lp)));
        if (i >= 0) host_->ListOpenNewTab(this, i);
        return 0;
    }
    case WM_RBUTTONDOWN: {
        shiftTap_ = false;
        SetFocus(hwnd_);
        host_->ListActivated(this);
        int i = HitTest(Dip(GET_X_LPARAM(lp)), Dip(GET_Y_LPARAM(lp)));
        if (i >= 0 && !tab_->items[i].selected) SetFocusIndex(i, true, false, false);
        else if (i < 0) SelectAll(false);
        else { tab_->focus = i; Invalidate(); }
        return 0;
    }
    case WM_CONTEXTMENU: {
        if (!tab_) return 0;
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        bool onItem;
        if (lp == -1) {
            EnsureVisible(tab_->focus);
            D2D1_RECT_F r = ItemRect(tab_->focus);
            pt = {PxI(r.left + 30), PxI(r.bottom)};
            ClientToScreen(hwnd_, &pt);
            onItem = SelectedCount() > 0;
        } else {
            POINT cp = pt;
            ScreenToClient(hwnd_, &cp);
            onItem = HitTest(Dip(cp.x), Dip(cp.y)) >= 0;
        }
        host_->ListContextMenu(this, pt, onItem, GetKeyState(VK_SHIFT) < 0);
        return 0;
    }
    case WM_XBUTTONUP:
        host_->ListKey(this, GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? VK_BROWSER_BACK : VK_BROWSER_FORWARD, false, false, false);
        return TRUE;
    case WM_MOUSEWHEEL: {
        shiftTap_ = false;
        if (!tab_) return 0;
        // Ctrl+휠: 글자 크기 (윈도 탐색기·웹 브라우저처럼). 이름을 바꾸는 중에는 하지 않음
        if (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) {
            if (Renaming()) return 0;
            zoomAccum_ += GET_WHEEL_DELTA_WPARAM(wp);
            int notches = zoomAccum_ / WHEEL_DELTA;
            if (notches != 0) {
                zoomAccum_ -= notches * WHEEL_DELTA;
                host_->ListKey(this, notches > 0 ? VK_OEM_PLUS : VK_OEM_MINUS, true, false, false);
            }
            return 0;
        }
        zoomAccum_ = 0;
        // 터치패드처럼 잘게 오는 값은 모아서 처리
        wheelAccum_ += GET_WHEEL_DELTA_WPARAM(wp);
        UINT lines = 3;
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        if (lines == 0 || lines > 50) lines = 3;
        int step = tab_->viewMode == 1 ? (int)lines : 1;
        int notches = wheelAccum_ / WHEEL_DELTA;
        if (notches != 0) {
            wheelAccum_ -= notches * WHEEL_DELTA;
            ScrollTo(tab_->top - notches * step);
        }
        return 0;
    }
    case WM_MOUSEHWHEEL: {
        if (!tab_ || tab_->viewMode == 1) return 0;
        ScrollTo(tab_->top + (GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1));
        return 0;
    }
    case WM_VSCROLL: case WM_HSCROLL: {
        if (!tab_) return 0;
        int bar = msg == WM_VSCROLL ? SB_VERT : SB_HORZ;
        SCROLLINFO si{sizeof(si), SIF_ALL};
        GetScrollInfo(hwnd_, bar, &si);
        int pos = si.nPos;
        switch (LOWORD(wp)) {
        case SB_LINEUP: pos -= 1; break;
        case SB_LINEDOWN: pos += 1; break;
        case SB_PAGEUP: pos -= (int)si.nPage; break;
        case SB_PAGEDOWN: pos += (int)si.nPage; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = si.nTrackPos; break;
        case SB_TOP: pos = 0; break;
        case SB_BOTTOM: pos = si.nMax; break;
        }
        ScrollTo(pos);
        return 0;
    }
    case WM_SIZE:
        D2DWindow::OnMessage(msg, wp, lp);
        Relayout();
        return 0;
    }
    return D2DWindow::OnMessage(msg, wp, lp);
}
