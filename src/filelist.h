// 파일 목록 컨트롤 — 보이는 줄만 그리는 가상 목록 (여러 열 목록 / 자세히)
#pragma once
#include "gfx.h"
#include "model.h"
#include "shell.h"
#include <map>
#include <set>

struct TabState {
    std::wstring path;
    std::vector<std::wstring> back, fwd;
    std::vector<Entry> items;
    int focus = 0, anchor = 0;
    int top = 0;            // 자세히: 맨 위 줄 / 여러 열: 맨 왼쪽 열
    int viewMode = 0;       // 0 여러 열 목록, 1 자세히
    int sortKey = 0;
    bool sortDesc = false;
    uint64_t generation = 0;
    bool loading = false;
    ULONGLONG loadStart = 0;
    DWORD error = 0;
    std::wstring restoreFocus;               // 다시 읽은 뒤 포커스 둘 이름
    std::set<std::wstring> restoreSelect;    // 다시 읽은 뒤 선택할 이름(소문자)
    bool restoreKeepView = false;
    bool restoreFromCurrent = false;         // 다시 읽기가 끝날 때의 선택·포커스를 이어감
    bool reloadAgain = false;                // 읽는 동안 또 바뀜 → 끝나면 한 번 더 읽음
    std::wstring restoreAnchor;              // Shift 선택 기준점 이어가기
    float colWidthHint = 0;                  // 여러 열 목록의 열 너비
    // 빠른 거르기 (Ctrl+F): items 에는 맞는 항목만, all 에는 폴더 전체
    std::wstring filter;
    std::vector<Entry> all;
    size_t totalCount() const { return filter.empty() ? items.size() : all.size(); }
};

class FileList;

class FileListHost {
public:
    virtual ~FileListHost() = default;
    virtual void ListActivated(FileList*) = 0;
    virtual void ListOpen(FileList*, int index) = 0;
    virtual void ListOpenNewTab(FileList*, int index) = 0;
    virtual bool ListKey(FileList*, UINT vk, bool ctrl, bool shift, bool alt) = 0;
    virtual void ListSelectionChanged(FileList*) = 0;
    virtual void ListContextMenu(FileList*, POINT screenPt, bool onItem, bool extended) = 0;
    // 이름 바꾸기 확정: 편집을 시작할 때의 전체 경로 기준 (그사이 목록이 바뀌어도 엉뚱한 파일을 바꾸지 않도록)
    virtual void ListRename(FileList*, const std::wstring& fromPath, const std::wstring& newName) = 0;
    virtual void ListDrop(FileList*, const std::vector<std::wstring>& files, const std::wstring& targetDir, DWORD effect) = 0;
    virtual bool ListIsActive(FileList*) = 0;
    virtual void ListShiftTap(FileList*) {}   // Shift만 눌렀다 뗌 (미리보기 중이면 퀵메뉴)
};

class FileList : public gfx::D2DWindow {
public:
    FileList(FileListHost* host) : host_(host) {}
    ~FileList() override;
    bool Create(HWND parent);
    void SetTab(TabState* t);
    TabState* Tab() const { return tab_; }

    // 조작
    void EnsureVisible(int index);
    void SetFocusIndex(int index, bool select, bool extend, bool keepOthers);
    void SelectAll(bool on);
    void InvertSelection();
    int SelectedCount() const;
    uint64_t SelectedBytes() const;
    std::vector<int> SelectedIndexes() const;  // 실제로 선택한 항목만 (지우기·복사 등)
    std::vector<int> TargetIndexes() const;    // 선택이 없으면 포커스 항목 (열기 등)
    std::wstring FullPath(int index) const;
    void BeginRename(int index, const std::wstring& initialText = L"");
    void BeginRenameName(const std::wstring& name, const std::wstring& initialText = L"");
    bool Renaming() const { return edit_ != nullptr; }
    void Relayout();
    void OnItemsChanged(bool keepScroll = false);     // 새 목록 반영 (keepScroll: 뒤에서 다시 읽은 경우 보던 자리 유지)
    void ApplyIcons(uint64_t gen, std::vector<shell::IconResult>* r);
    void SetDropHighlight(int index) { if (dropHi_ != index) { dropHi_ = index; Invalidate(); } }
    int HitTest(float xDip, float yDip, bool* onEmpty = nullptr) const;
    void SetSort(int key, bool desc);   // 0 이름 1 확장자 2 크기 3 날짜 4 속성 (포커스 항목은 그대로 따라감)

protected:
    void OnPaint(ID2D1DeviceContext* dc) override;
    LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp) override;
    void OnDeviceLost() override { iconBmps_.clear(); }
    void OnThemeChanged() override;
    void OnLookChanged() override;

private:
    void MakeFonts();
    // 배치
    float RowH() const { return 22.f; }
    float HeaderH() const { return tab_ && tab_->viewMode == 1 ? 24.f : 0.f; }
    int RowsPerCol() const;
    int VisibleRows() const;
    int VisibleCols() const;
    float ColW() const;
    D2D1_RECT_F ItemRect(int index) const;
    void UpdateScrollBars();
    void ScrollTo(int top);
    int Count() const { return tab_ ? (int)tab_->items.size() : 0; }

    void PaintDetails();
    void PaintList();
    void PaintItemCell(int i, const D2D1_RECT_F& r, bool details);
    void PaintEmptyState();
    ID2D1Bitmap* IconBitmap(int index);

    void OnKeyDown(UINT vk);
    void OnChar(wchar_t ch);
    void OnLButtonDown(int x, int y, WPARAM keys, bool dbl);
    void OnMouseMove(int x, int y, WPARAM keys);
    void OnLButtonUp(int x, int y);
    void HeaderClick(float x);
    int HeaderSplitAt(float x) const;   // 열 경계 (0 확장자 앞 · 1 크기 앞 · 2 날짜 앞 · 3 속성 앞), 없으면 -1
    // 자세히 보기 열 왼쪽 끝 x[0 확장자 1 크기 2 날짜 3 속성]. 좁으면 속성 → 확장자 → 크기 → 날짜 순으로 감춰
    // 이름 칸을 넉넉히 남김 (감춘 열은 너비 0, show=false)
    void ColumnX(float W, float x[4], bool show[4]) const;
    void PositionEdit();
    void Changed();

    // 이름 바꾸기 편집 상자
    static LRESULT CALLBACK EditProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    void EndRename(bool commit);

    FileListHost* host_;
    TabState* tab_ = nullptr;
    Com<IDWriteTextFormat> fName_, fSmall_, fHeader_, fBig_;
    std::map<int, Com<ID2D1Bitmap>> iconBmps_;
    shell::DropTarget* drop_ = nullptr;
    int hover_ = -1;
    int dropHi_ = -1;
    bool focused_ = false;
    // 끌어 선택
    bool banding_ = false;
    D2D1_POINT_2F bandStart_{}, bandEnd_{};
    std::vector<bool> bandBase_;
    // 이름 입력 이동
    std::wstring typeBuf_;
    ULONGLONG typeTime_ = 0;
    // 편집
    HWND edit_ = nullptr;
    std::wstring editPath_, editName_;
    HFONT editFont_ = nullptr;
    HBRUSH editBrush_ = nullptr;
    int wheelAccum_ = 0;
    int zoomAccum_ = 0;     // Ctrl+휠 (글자 크기)
    // 클릭 후 선택 정리
    int pendingSingle_ = -1;
    bool shiftTap_ = false;
    // 자세히 보기 열 너비 (머리글 경계를 끌어 조절 · 설정에 저장)
    float colExt_ = 64, colSize_ = 84, colDate_ = 124, colAttr_ = 52;
    int splitDrag_ = -1;
    float splitStartX_ = 0, splitStartW_ = 0;
};
