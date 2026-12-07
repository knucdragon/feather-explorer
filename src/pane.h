// 창 하나(왼쪽/오른쪽): 탭 줄 + 주소 줄 + 파일 목록
#pragma once
#include "filelist.h"
#include "settings.h"

class Pane;

class PaneHost : public FileListHost {
public:
    virtual void PaneActivated(Pane*) = 0;
    virtual void PaneChanged(Pane*) = 0;     // 경로·탭 변경 (제목·상태줄 갱신)
    virtual HWND MainHwnd() = 0;
    virtual void ShowAppMenu(POINT screenPt) = 0;
};

class TabBar : public gfx::D2DWindow {
public:
    explicit TabBar(Pane* p) : pane_(p) {}
    ~TabBar() override;
    bool Create(HWND parent);
protected:
    void OnPaint(ID2D1DeviceContext*) override;
    LRESULT OnMessage(UINT, WPARAM, LPARAM) override;
private:
    struct Slot { float x, w; };
    std::vector<Slot> Layout() const;
    int HitTab(float x, bool* onClose) const;
    float PlusX() const;
    Pane* pane_;
    Com<IDWriteTextFormat> f_;
    int hover_ = -1;
    bool hoverClose_ = false, hoverPlus_ = false;
    // 탭 끌어 순서 바꾸기
    int pressTab_ = -1;
    float pressX_ = 0;
    bool draggingTab_ = false;
    // 파일을 탭 위에 끌어 놓기 (그 탭의 폴더로 복사·이동, 잠시 머물면 그 탭으로 바뀜)
    shell::DropTarget* drop_ = nullptr;
    int dropTab_ = -1;
    ULONGLONG dropSince_ = 0;
};

class AddressBar : public gfx::D2DWindow {
public:
    explicit AddressBar(Pane* p) : pane_(p) {}
    ~AddressBar() override;
    bool Create(HWND parent);
    void BeginEdit();
    void BeginFilter();              // 빠른 거르기 입력 (Ctrl+F)
    void Refresh() { crumbs_.clear(); Invalidate(); }
    bool Editing() const { return edit_ != nullptr; }
protected:
    void OnPaint(ID2D1DeviceContext*) override;
    LRESULT OnMessage(UINT, WPARAM, LPARAM) override;
    void OnThemeChanged() override { if (editBrush_) { DeleteObject(editBrush_); editBrush_ = nullptr; } }
private:
    struct Crumb { std::wstring path, label; float x, w; float sepX; };
    void BuildCrumbs();
    void EndEdit(bool go);
    void ShowChildrenMenu(const std::wstring& path, float x);
    void ShowHistoryMenu(bool back);     // 뒤로·앞으로 단추 오른쪽 클릭: 지나온 폴더 목록
    HWND MakeEdit(const std::wstring& text);
    D2D1_RECT_F FilterChip() const;      // 거르는 중 표시 (오른쪽 끝)
    static LRESULT CALLBACK EditProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    Pane* pane_;
    Com<IDWriteTextFormat> f_, fChip_;
    std::vector<Crumb> crumbs_;
    std::wstring crumbsFor_;
    int hoverBtn_ = -1;   // 0 뒤로 1 앞으로 2 위로
    int hoverCrumb_ = -1, hoverSep_ = -1;
    bool hoverChip_ = false, hoverChipX_ = false;
    HWND edit_ = nullptr;
    bool filterMode_ = false;
    HFONT font_ = nullptr;
    HBRUSH editBrush_ = nullptr;
    float startX_ = 0;
    shell::DropTarget* drop_ = nullptr;
    int dropCrumb_ = -1;
};

class Pane {
public:
    Pane(int id, PaneHost* host) : id_(id), host_(host), tabs_bar_(this), addr_(this), list_(host) {}
    bool Create(HWND parent);
    void Layout(int x, int y, int w, int h, int tabReserveRight = 0);  // tabReserveRight: 창 단추 자리(픽셀)
    void Show(bool on);
    int Id() const { return id_; }
    PaneHost* Host() { return host_; }
    FileList& List() { return list_; }
    AddressBar& Address() { return addr_; }
    TabBar& Tabs() { return tabs_bar_; }
    void ThemeChanged() { tabs_bar_.ThemeChanged(); addr_.ThemeChanged(); list_.ThemeChanged(); }

    // 탭
    int TabCount() const { return (int)tabs_.size(); }
    int ActiveIndex() const { return active_; }
    TabState* Active() { return tabs_.empty() ? nullptr : tabs_[active_].get(); }
    TabState* TabAt(int i) { return tabs_[i].get(); }
    void NewTab(const std::wstring& path, bool activate = true);
    void CloseTab(int i);
    void CloseOtherTabs(int keep);
    void ActivateTab(int i);
    void MoveTab(int from, int to);
    bool ReopenClosedTab();                    // 마지막에 닫은 탭 다시 열기
    bool HasClosedTabs() const { return !closed_.empty(); }

    // 이동
    void Navigate(const std::wstring& path, bool addHistory = true, const std::wstring& focusName = L"");
    void Back() { JumpBack(1); }
    void Forward() { JumpForward(1); }
    void JumpBack(int steps);                  // 기록 목록에서 고른 곳으로 한 번에
    void JumpForward(int steps);
    void Up();
    void Refresh(bool keepView = true);
    void OnLoaded(Listing* L);    // 작업 스레드 결과
    void OnDirChanged();
    std::wstring Path() const { return tabs_.empty() ? L"" : tabs_[active_]->path; }
    bool ShowsPath(const std::wstring& p) const;
    void SelectNamesAfterReload(const std::vector<std::wstring>& names, const std::wstring& focus);
    // 빠른 거르기: 이름에 글자가 들어간 항목만 (여러 낱말은 모두, * ? 무늬, 한글 초성 ㅅㅇ도 됨)
    void SetFilter(const std::wstring& text);
    const std::wstring& Filter() { static const std::wstring none; return Active() ? Active()->filter : none; }
    std::wstring pendingRename;   // 다시 읽은 뒤 이름 바꾸기 시작할 항목

    void SaveTo(PaneSettings& ps) const;
    void LoadFrom(const PaneSettings& ps);

private:
    void StartLoad(TabState* t);
    void AfterSwitch();
    void ApplyFilter(TabState* t);
    void RequestIcons(TabState* t);
    int id_;
    PaneHost* host_;
    TabBar tabs_bar_;
    AddressBar addr_;
    FileList list_;
    std::vector<std::unique_ptr<TabState>> tabs_;
    int active_ = 0;
    std::vector<std::wstring> closed_;         // 닫은 탭 경로 (최근 것이 뒤, 최대 20개)
    void RememberClosed(const std::wstring& path);
    DirWatcher watcher_;
    shell::IconLoader icons_;
};
