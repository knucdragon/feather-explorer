// 윈도 셸 연동 — 아이콘, 우클릭 메뉴, 클립보드, 끌어 놓기, 실행
#pragma once
#include "common.h"
#include <oleidl.h>
#include <thread>
#include <condition_variable>
#include <deque>

namespace shell {

// ── 아이콘 ──
HIMAGELIST SmallImageList(bool large);
int GenericIconIndex(const std::wstring& name, bool isDir);   // 확장자 기준(빠름)
int ExactIconIndex(const std::wstring& fullPath);              // 실제 파일 기준(느릴 수 있음 — 작업 스레드에서)
bool NeedsExactIcon(const std::wstring& name, bool isDir, bool isDrive);
HICON IconFromIndex(int index, bool large);

struct IconResult { size_t item; int icon; std::wstring name; };
// 실제 아이콘을 뒤에서 받아 오는 작업자
class IconLoader {
public:
    IconLoader();
    ~IconLoader();
    // items: (목록 번호, 전체 경로)
    void Request(HWND hwnd, uint64_t generation, std::vector<std::pair<size_t, std::wstring>> items);
    void Cancel();
private:
    struct Job { HWND hwnd; uint64_t gen; std::vector<std::pair<size_t, std::wstring>> items; };
    // 작업 스레드와 함께 쓰는 상태 (응답 없는 네트워크 경로에서 끝날 때 기다리지 않고 놓아줄 수 있게 공유)
    struct State {
        std::mutex mu;
        std::condition_variable cv;
        std::deque<Job> q;
        bool quit = false;
    };
    static void Loop(std::shared_ptr<State> st, HANDLE done);
    std::shared_ptr<State> st_;
    std::thread th_;
    HANDLE done_ = nullptr;
};

// ── 실행 ──
void Open(HWND owner, const std::wstring& path);
void ShowProperties(HWND owner, const std::vector<std::wstring>& paths);
std::wstring ResolveLinkToFolder(const std::wstring& lnkPath); // 폴더를 가리키는 바로가기면 그 경로

// ── 우클릭 메뉴 ──
enum class Ctx { None, Handled, Open, OpenNewTab, Rename, Delete, Cut, Copy, Paste, Properties, NewFolder, CopyTo, MoveTo, Favorite, QuickMenu };
// favText: 비어 있지 않으면 맨 위에 즐겨찾기 항목('즐겨찾기에 추가' 또는 '즐겨찾기에서 빼기')을 넣음
Ctx ItemMenu(HWND owner, const std::vector<std::wstring>& paths, POINT screenPt, bool extended, bool singleFolder,
             const std::wstring& favText = L"", bool quickMenu = false);
Ctx BackgroundMenu(HWND owner, const std::wstring& folder, POINT screenPt, bool extended, const std::wstring& favText = L"");
// 메뉴가 떠 있는 동안 하위 메뉴 그리기 메시지 전달 (처리했으면 true)
bool HandleMenuMessage(UINT msg, WPARAM wp, LPARAM lp, LRESULT* result);

// 폴더 고르기 창 (취소하면 빈 문자열)
std::wstring PickFolder(HWND owner, const std::wstring& title, const std::wstring& initial);

// ── 데이터 객체·클립보드 ──
Com<IDataObject> DataObjectFor(HWND owner, const std::vector<std::wstring>& paths);
bool SetClipboardFiles(HWND owner, const std::vector<std::wstring>& paths, bool cut);
// 클립보드의 파일 목록. isMove = 잘라내기였는지
bool ClipboardFiles(std::vector<std::wstring>& paths, bool& isMove);
bool HasClipboardFiles();
// 잘라내기 → 붙여넣기가 끝난 뒤 클립보드 비우기 (클립보드에 아직 같은 파일이 있을 때만)
void ClearClipboardIfCut(const std::vector<std::wstring>& pasted);
bool InvokeFolderVerb(HWND owner, const std::wstring& folder, const char* verb); // 예: "paste"

std::vector<std::wstring> FilesFromDataObject(IDataObject* obj);
DWORD PreferredEffect(IDataObject* obj);

// 끌기 시작 (끝날 때까지 반환하지 않음)
DWORD DoDrag(HWND owner, const std::vector<std::wstring>& paths, bool allowMove = true);

// 끌어 놓기 받기
class DropTarget : public IDropTarget {
public:
    struct Callbacks {
        // 커서 아래 대상 폴더 (pt는 화면 좌표). 빈 문자열이면 놓을 수 없음
        std::function<std::wstring(POINT)> targetAt;
        std::function<void(POINT, bool)> hover;   // 강조 표시 (false = 끝)
        // 놓았을 때 실행. effect: DROPEFFECT_COPY / MOVE / LINK
        std::function<void(const std::vector<std::wstring>&, const std::wstring&, DWORD)> drop;
        std::function<std::wstring()> currentFolder;
    };
    DropTarget(HWND hwnd, Callbacks cb);
    virtual ~DropTarget() = default;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override;
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = --ref_; if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject*, DWORD, POINTL, DWORD*) override;
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD*) override;
    HRESULT STDMETHODCALLTYPE DragLeave() override;
    HRESULT STDMETHODCALLTYPE Drop(IDataObject*, DWORD, POINTL, DWORD*) override;
private:
    DWORD Effect(DWORD keys, POINTL pt, DWORD allowed);
    HWND hwnd_;
    Callbacks cb_;
    std::atomic<ULONG> ref_{1};
    Com<IDataObject> obj_;
    std::vector<std::wstring> files_;
    Com<IDropTargetHelper> helper_;
    Com<IDropTarget> shellTarget_; // 파일이 아닌 데이터(메일 첨부 등)는 셸에 맡김
    DWORD lastKeys_ = 0;
    std::wstring cacheTarget_;
    bool cacheBlocked_ = false, cacheAllIn_ = false, cacheSameVol_ = false;
};

} // namespace shell
