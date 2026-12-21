// 메인 창: 두 창(듀얼 패널), 탭을 올린 제목 표시줄, 상태 줄, 단축키, 트레이 상주, 전역 단축키
#pragma once
#include "pane.h"
#include "opsui.h"
#include "quickview.h"
#include "quickmenu.h"
#include "navpane.h"
#include "explorerwatch.h"

class MainWindow : public gfx::D2DWindow, public PaneHost, public qv::QuickViewHost, public NavHost {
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
    void ShowAppMenu(POINT screenPt, bool above = true) override;
    void PaneCommand(Pane*, int cmd, POINT anchor) override;
    void PaneCommandState(Pane*, int cmd, bool& enabled, bool& on) override;
    void PaneCommandHint(Pane*, int cmd) override;
    // NavHost (탐색 창)
    void NavOpen(const std::wstring& path, int how) override;
    std::wstring NavCurrentPath() override;
    void NavDrop(const std::vector<std::wstring>& files, const std::wstring& target, DWORD effect) override;
    void NavMenu(const std::wstring& path, bool favorite, POINT screenPt) override;
    void NavResized() override;
    void ListActivated(FileList*) override;
    void ListOpen(FileList*, int index) override;
    void ListOpenNewTab(FileList*, int index) override;
    bool ListKey(FileList*, UINT vk, bool ctrl, bool shift, bool alt) override;
    void ListSelectionChanged(FileList*) override;
    void ListContextMenu(FileList*, POINT screenPt, bool onItem, bool extended) override;
    void ListRename(FileList*, const std::wstring& fromPath, const std::wstring& newName) override;
    void ListDrop(FileList*, const std::vector<std::wstring>& files, const std::wstring& targetDir, DWORD effect) override;
    bool ListIsActive(FileList* l) override;
    void ListShiftTap(FileList* l) override;
    // QuickViewHost (미리보기)
    void QuickViewClosed() override;
    void QuickViewMenu(POINT screenPt) override;
    void QuickViewOpen(const std::wstring& path) override;
    bool QuickViewDockRect(RECT& screen) override;

protected:
    void OnPaint(ID2D1DeviceContext*) override;
    LRESULT OnMessage(UINT, WPARAM, LPARAM) override;
    void OnLookChanged() override;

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
    D2D1_RECT_F MenuBtnRect() const;   // 간결형에만 (탐색기형은 명령 줄의 ⋯)
    bool Explorer() const { return Cfg().layout == 0; }
    void SetLayout(int layout);        // 0 탐색기형, 1 간결형
    void ToggleNav();
    void BarsChanged();                // 명령 줄·탐색 창 다시 그리기 (선택·되돌리기·미리보기·클립보드가 바뀌면)
    void ShowSortMenu(POINT pt);
    void SetFolderOrder(int order);   // 0 폴더 먼저, 1 파일 먼저, 2 섞어서 — 열린 탭을 모두 다시 정렬
    void ShowViewMenu(POINT pt);
    std::wstring CommandHint(int cmd);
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
    // recordUndo: 끝난 뒤 되돌리기 목록에 넣을지 (되돌리기로 시작한 작업은 넣지 않음), after: 끝난 뒤 할 일
    void StartJob(ops::Kind kind, std::vector<std::wstring> sources, const std::wstring& dest, bool fromCut = false,
                  bool recordUndo = true, std::function<void()> after = {});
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
    // 상태 줄에 잠깐 띄우는 알림. undoable이면 알림을 눌러 바로 되돌림
    void Toast(const wchar_t* emoji, const std::wstring& text, bool undoable = false, UINT ms = 4500);
    void ShowNewFeatureTip();
    // 상태 줄 단추: 간결형 0 미리보기 1 퀵메뉴 2 되돌리기 3 즐겨찾기 / 탐색기형 4 자세히 5 여러 열 목록(오른쪽 끝)
    D2D1_RECT_F StatusBtnRect(int i) const;
    bool StatusBtnVisible(int i) const { return Explorer() ? i >= 4 : i < 4; }
    std::wstring StatusBtnHint(int i);
    // 되돌리기 (Ctrl+Z): 이름 바꾸기·새 폴더·복사·이동·휴지통으로 보내기
    struct UndoAction {
        enum class Kind { Rename, NewFolder, Copy, Move, Recycle, Create } kind = Kind::Rename;   // Create: 퀵메뉴로 새로 만든 파일
        std::vector<std::pair<std::wstring, std::wstring>> items;   // 이름: {원래, 바뀐} / 새 폴더·휴지통: {경로, ""} / 복사·이동: {원본, 대상}
        FILETIME when{};
        std::wstring Label() const;
    };
    void PushUndo(UndoAction a);
    void Undo();
    void SelectAfterReload(const std::vector<std::wstring>& paths);   // 경로들이 보이는 창에서 다시 읽은 뒤 선택
    // 미리보기 (Space)·퀵메뉴 (미리보기 중 Shift)
    void ToggleQuickView();
    void UpdateQuickView();                  // 목록 포커스가 바뀌면 따라감
    void ShowQuickMenu(POINT screenPt, std::vector<std::wstring> paths = {}, bool above = false);
    std::vector<ui::MenuItem> QuickMenuItems(const std::vector<std::wstring>& paths);
    void OnQuickMenuDone(qm::OpResult* r);
    void ReleasePreviewOf(const std::vector<std::wstring>& paths);   // 미리보기가 그 파일을 잡고 있으면 닫아 놓아줌
    // 즐겨찾기 (Ctrl+D)
    void ToggleFavorite(const std::wstring& path);
    void RemoveFavorites(const std::vector<std::wstring>& paths);
    void FavoritesChanged();
    void ToggleWinE();
    void SetWinE(bool on, bool quiet);   // quiet: 안내 창 없이 (설정 창·처음 질문에서)
    // 기본 탐색기: 폴더 열기 연결 + Win+E + 시작할 때 미리 띄우기 + 윈도 탐색기 창 가로채기
    void SetDefaultExplorer(bool on, bool quiet);
    void UpdateWatcher();
    void OpenWindowsExplorer(const std::wstring& path);   // 가로채지 않고 윈도 탐색기로
    void OpenFromOutside(const std::wstring& path);        // 다른 프로그램이 연 폴더·파일: 지금 탭이 같은 폴더면 그대로, 아니면 새 탭
    void ShowSettings(const std::wstring& shotPng = L"");
    std::vector<ui::SettingRow> SettingRows();
    void SettingChanged(int id, int value);
    void MaybeAskWinE();                 // 처음 한 번: Win+E로 깃털 탐색기를 열지 물음
    ui::DialogSpec DefaultQuestion();
    void ToggleAutoStart();
    void SetThemeMode(int mode);
    // 글자 크기·글꼴 (눈이 편하게) — 모든 창에 바로 반영
    void SetZoom(int percent, bool toast);
    void StepZoom(int dir);            // 1 크게, -1 작게, 0 보통(100%)
    void SetBodyFontChoice(const std::wstring& family);
    void ShowFontMenu(HWND owner, POINT pt);
    std::vector<ui::MenuItem> FontMenuItems();
    std::vector<ui::MenuItem> ViewMenuItems();
    void ApplyLook();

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
    UINT toastMs_ = 4500;
    bool toastUndo_ = false, hoverToast_ = false;
    D2D1_RECT_F toastRect_{};
    int hoverStatus_ = -1;
    std::wstring cmdHint_;                // 명령 줄 단추 설명 (상태 줄 오른쪽)
    std::unique_ptr<NavPane> nav_;
    std::unique_ptr<ExplorerWatcher> watcher_;
    std::vector<UndoAction> undo_;
    bool shotMode_ = false;
    std::unique_ptr<qv::QuickView> qv_;   // 화면 그림 만들 때는 설정을 저장하지 않음
    UINT taskbarCreated_ = 0;
    Com<IDWriteTextFormat> fStatus_, fStatusB_;
    HWND ipc_ = nullptr;
};
