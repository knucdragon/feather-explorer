// 메인 창: 두 창(듀얼 패널), 상태 줄, 단축키, 트레이 상주, 전역 단축키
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
    void ListRename(FileList*, int index, const std::wstring& newName) override;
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
    D2D1_RECT_F SplitterRect() const;
    D2D1_RECT_F MenuBtnRect() const;
    void SetActive(int i);
    void UpdateTitle();

    // 명령
    std::vector<std::wstring> SelectedPaths(Pane& p);
    void OpenEntry(Pane& p, int index, bool newTab);
    void StartJob(ops::Kind kind, std::vector<std::wstring> sources, const std::wstring& dest, bool fromCut = false);
    void CopyMoveToOther(bool move);
    void CopyMoveToFolder(bool move);
    void DeleteSelected(bool permanent);
    void NewFolder();
    void ClipboardPut(bool cut);
    void Paste();
    void CopyPaths();
    void ToggleHidden();
    void SetView(int mode);
    void ToggleDual();
    void SwitchPane();
    void MakeShortcuts(const std::vector<std::wstring>& files, const std::wstring& dir);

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
    UINT taskbarCreated_ = 0;
    Com<IDWriteTextFormat> fStatus_, fStatusB_;
    HWND ipc_ = nullptr;
};
