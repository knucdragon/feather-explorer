// 메인 창: 두 창(듀얼 패널), 탭을 올린 제목 표시줄, 상태 줄, 단축키, 트레이 상주, 전역 단축키
#pragma once
#include "pane.h"
#include "opsui.h"

class MainWindow : public gfx::D2DWindow, public PaneHost {
public:
    MainWindow();
    ~MainWindow() override;
    bool Create(bool startHidden);
    void HandleCommandLine(const std::wstring& cmdline, bool fromOtherInstance);
    void ShowMain();
    void ToggleMain();
    void Quit(bool force = false);
    void ApplyTheme();
    void RunShots(const std::wstring& dir);   // 화면 확인용 그림 저장

    // PaneHost / FileListHost
    void PaneActivated(Pane* p) override;
    void PaneChanged(Pane* p) override;
    HWND MainHwnd() override { return hwnd_; }
    void ShowAppMenu(POINT screenPt) override;
    void ListActivated(FileList*) override;
    void ListOpen(FileList*, int index) override;
    void ListOpenNewTab(FileList*, int index) override;
    bool ListKey(FileList*, UINT vk, bool ctrl, bool shift, bool alt) override;
    void ListSelectionChanged(FileList*) override;
    void ListContextMenu(FileList*, POINT screenPt, bool onItem, bool extended) override;
    void ListRename(FileList*, const std::wstring& fromPath, const std::wstring& newName) override;
    void ListDrop(FileList*, const std::vector<std::wstring>& files, const std::wstring& targetDir, DWORD effect) override;
    bool ListIsActive(FileList* l) override;

protected:
    void OnPaint(ID2D1DeviceContext*) override;
    LRESULT OnMessage(UINT, WPARAM, LPARAM) override;

private:
    Pane& Active() { return *panes_[active_]; }
    Pane& Other() { return *panes_[1 - active_]; }
    Pane* PaneOf(FileList* l);
    void LayoutChildren();
    float StatusH() const { return 28.f; }
    float TabH() const { return 38.f; }
    float CapW() const { return 46.f; }
    D2D1_RECT_F CapBtn(int i) const;   // 0 최소화 1 최대화 2 닫기
    D2D1_RECT_F SplitterRect() const;
    D2D1_RECT_F MenuBtnRect() const;
    LRESULT HitTest(LPARAM lp);
    void SetActive(int i);
    void UpdateTitle();
    std::vector<ui::MenuItem> AppMenuItems();
    void RunAppMenuCommand(int cmd);
    void ShowAbout();

    // 명령
    std::vector<std::wstring> SelectedPaths(Pane& p);
    void OpenPath(Pane& p, const std::wstring& full, bool isDir, bool newTab);
    void OpenEntry(Pane& p, int index, bool newTab);
    void StartJob(ops::Kind kind, std::vector<std::wstring> sources, const std::wstring& dest, bool fromCut = false);
    void CopyMoveToOther(bool move);
    void CopyMoveToFolder(bool move, std::vector<std::wstring> paths = {});
    void DeleteSelected(bool permanent);
    void DeletePaths(const std::vector<std::wstring>& paths, bool permanent);
    void NewFolder();
    void ClipboardPut(bool cut, std::vector<std::wstring> paths = {});
    void Paste();
    void CopyPaths();
    void ToggleHidden();
    void SetView(int mode);
    void ToggleDual();
    void SwitchPane();
    void MakeShortcuts(const std::vector<std::wstring>& files, const std::wstring& dir);
    void Toast(const wchar_t* emoji, const std::wstring& text);   // 상태 줄에 잠깐 띄우는 알림
    void ToggleWinE();
    void ToggleAutoStart();
    void SetThemeMode(int mode);

    // 트레이·단축키
    void AddTray();
    void RemoveTray();
    void TrayMenu();
    void RegisterHotkey();
    void SaveState();

    std::unique_ptr<Pane> panes_[2];
    int active_ = 0;
    OpsManager ops_;
    NOTIFYICONDATAW nid_{};
    bool trayAdded_ = false;
    bool quitting_ = false;
    bool draggingSplit_ = false;
    bool hoverMenu_ = false;
    int capHover_ = -1, capPress_ = -1;
    std::wstring toastText_;
    const wchar_t* toastEmoji_ = L"";
    ULONGLONG toastAt_ = 0;
    UINT taskbarCreated_ = 0;
    Com<IDWriteTextFormat> fStatus_, fStatusB_;
    HWND ipc_ = nullptr;
};
