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
    bool Create(HWND parent);
    void SetReserveRight(float dip) { if (reserve_ != dip) { reserve_ = dip; Invalidate(); } } // 창 단추 자리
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
    float reserve_ = 0;
};

class AddressBar : public gfx::D2DWindow {
public:
    explicit AddressBar(Pane* p) : pane_(p) {}
    ~AddressBar() override;
    bool Create(HWND parent);
    void BeginEdit();
    void Refresh() { crumbs_.clear(); Invalidate(); }
    bool Editing() const { return edit_ != nullptr; }
protected:
    void OnPaint(ID2D1DeviceContext*) override;
    LRESULT OnMessage(UINT, WPARAM, LPARAM) override;
private:
    struct Crumb { std::wstring path, label; float x, w; float sepX; };
    void BuildCrumbs();
    void EndEdit(bool go);
    void ShowChildrenMenu(const std::wstring& path, float x);
    static LRESULT CALLBACK EditProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    Pane* pane_;
    Com<IDWriteTextFormat> f_;
    std::vector<Crumb> crumbs_;
    std::wstring crumbsFor_;
    int hoverBtn_ = -1;   // 0 뒤로 1 앞으로 2 위로
    int hoverCrumb_ = -1, hoverSep_ = -1;
    HWND edit_ = nullptr;
    HFONT font_ = nullptr;
    HBRUSH editBrush_ = nullptr;
    float startX_ = 0;
protected:
    void OnThemeChanged() override { if (editBrush_) { DeleteObject(editBrush_); editBrush_ = nullptr; } }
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

    // 이동
    void Navigate(const std::wstring& path, bool addHistory = true, const std::wstring& focusName = L"");
    void Back();
    void Forward();
    void Up();
    void Refresh(bool keepView = true);
    void OnLoaded(Listing* L);    // 작업 스레드 결과
    void OnDirChanged();
    std::wstring Path() const { return tabs_.empty() ? L"" : tabs_[active_]->path; }
    bool ShowsPath(const std::wstring& p) const;
    void SelectNamesAfterReload(const std::vector<std::wstring>& names, const std::wstring& focus);
    std::wstring pendingRename;   // 다시 읽은 뒤 이름 바꾸기 시작할 항목

    void SaveTo(PaneSettings& ps) const;
    void LoadFrom(const PaneSettings& ps);

private:
    void StartLoad(TabState* t);
    void AfterSwitch();
    int id_;
    PaneHost* host_;
    TabBar tabs_bar_;
    AddressBar addr_;
    FileList list_;
    std::vector<std::unique_ptr<TabState>> tabs_;
    int active_ = 0;
    DirWatcher watcher_;
    shell::IconLoader icons_;
};
