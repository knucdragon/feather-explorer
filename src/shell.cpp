#include "shell.h"
#include "util.h"
#include "ui.h"
#include <map>
#include <shobjidl.h>
#include <commoncontrols.h>

namespace shell {

// ── 아이콘 ──
HIMAGELIST SmallImageList(bool large) {
    static HIMAGELIST imlSmall = nullptr, imlLarge = nullptr; // 'small'은 윈도 헤더의 매크로라 다른 이름 사용
    HIMAGELIST& h = large ? imlLarge : imlSmall;
    if (!h) {
        SHFILEINFOW sfi{};
        h = (HIMAGELIST)SHGetFileInfoW(L"x.txt", FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                                       SHGFI_SYSICONINDEX | SHGFI_USEFILEATTRIBUTES | (large ? SHGFI_LARGEICON : SHGFI_SMALLICON));
    }
    return h;
}

int GenericIconIndex(const std::wstring& name, bool isDir) {
    static std::map<std::wstring, int> cache;
    std::wstring key = isDir ? L"<dir>" : util::Lower(util::Extension(name));
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    SHFILEINFOW sfi{};
    std::wstring probe = isDir ? L"folder" : (L"x." + key);
    SHGetFileInfoW(probe.c_str(), isDir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                   SHGFI_SYSICONINDEX | SHGFI_USEFILEATTRIBUTES | SHGFI_SMALLICON);
    cache[key] = sfi.iIcon;
    return sfi.iIcon;
}

int ExactIconIndex(const std::wstring& fullPath) {
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(fullPath.c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX | SHGFI_SMALLICON)) return sfi.iIcon;
    return -1;
}

bool NeedsExactIcon(const std::wstring& name, bool isDir, bool isDrive) {
    if (isDrive) return true;
    if (isDir) return false;
    static const wchar_t* exts[] = {L"exe", L"lnk", L"ico", L"cur", L"ani", L"url", L"msc", L"scr", L"cpl", L"appref-ms", L"website"};
    std::wstring e = util::Lower(util::Extension(name));
    for (auto x : exts) if (e == x) return true;
    return false;
}

HICON IconFromIndex(int index, bool large) {
    if (index < 0) return nullptr;
    return ImageList_GetIcon(SmallImageList(large), index, ILD_TRANSPARENT);
}

IconLoader::IconLoader() : st_(std::make_shared<State>()) {
    done_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE d = nullptr;
    DuplicateHandle(GetCurrentProcess(), done_, GetCurrentProcess(), &d, 0, FALSE, DUPLICATE_SAME_ACCESS);
    th_ = std::thread(&IconLoader::Loop, st_, d);
}
IconLoader::~IconLoader() {
    { std::lock_guard<std::mutex> g(st_->mu); st_->quit = true; st_->q.clear(); }
    st_->cv.notify_all();
    // 아이콘을 읽느라 멈춰 있으면(응답 없는 네트워크) 기다리지 않고 놓아줌 — 상태는 스레드가 함께 쥐고 있어 안전
    if (th_.joinable()) {
        if (!done_ || WaitForSingleObject(done_, 300) == WAIT_OBJECT_0) th_.join();
        else th_.detach();
    }
    if (done_) CloseHandle(done_);
}
void IconLoader::Request(HWND hwnd, uint64_t gen, std::vector<std::pair<size_t, std::wstring>> items) {
    if (items.empty()) return;
    { std::lock_guard<std::mutex> g(st_->mu); st_->q.push_back({hwnd, gen, std::move(items)}); }
    st_->cv.notify_one();
}
void IconLoader::Cancel() {
    std::lock_guard<std::mutex> g(st_->mu);
    st_->q.clear();
}
void IconLoader::Loop(std::shared_ptr<State> st, HANDLE done) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lk(st->mu);
            st->cv.wait(lk, [&] { return st->quit || !st->q.empty(); });
            if (st->quit) break;
            job = std::move(st->q.front());
            st->q.pop_front();
        }
        auto* out = new std::vector<IconResult>();
        ULONGLONG last = GetTickCount64();
        for (auto& it : job.items) {
            {
                std::lock_guard<std::mutex> g(st->mu);
                // 끝내기 또는 새 폴더로 바뀌어 다른 요청이 들어오면 지금 일은 그만둠
                if (st->quit || !st->q.empty()) break;
            }
            int idx = ExactIconIndex(it.second);
            if (idx >= 0) out->push_back({it.first, idx, util::FileName(it.second)});
            if (GetTickCount64() - last > 80 && !out->empty()) {
                if (!PostMessageW(job.hwnd, WM_APP_ICONSREADY, (WPARAM)job.gen, (LPARAM)out)) delete out;
                out = new std::vector<IconResult>();
                last = GetTickCount64();
            }
        }
        if (!out->empty()) { if (!PostMessageW(job.hwnd, WM_APP_ICONSREADY, (WPARAM)job.gen, (LPARAM)out)) delete out; }
        else delete out;
    }
    CoUninitialize();
    if (done) { SetEvent(done); CloseHandle(done); }
}

// ── PIDL 묶음 ──
struct Items {
    Com<IShellFolder> parent;
    std::vector<PIDLIST_ABSOLUTE> abs;
    std::vector<PCUITEMID_CHILD> kids;
    ~Items() { for (auto p : abs) CoTaskMemFree(p); }
    bool Init(const std::vector<std::wstring>& paths) {
        for (auto& p : paths) {
            PIDLIST_ABSOLUTE pidl = nullptr;
            if (FAILED(SHParseDisplayName(util::Normalize(p).c_str(), nullptr, &pidl, 0, nullptr)) || !pidl) return false;
            abs.push_back(pidl);
            PCUITEMID_CHILD child = nullptr;
            Com<IShellFolder> par;
            if (FAILED(SHBindToParent(pidl, IID_IShellFolder, par.PutVoid(), &child))) return false;
            if (!parent) parent = par;
            kids.push_back(child);
        }
        return !kids.empty();
    }
};

// ── 실행 ──
void Open(HWND owner, const std::wstring& path) {
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_ASYNCOK | SEE_MASK_FLAG_LOG_USAGE;
    sei.hwnd = owner;
    sei.lpFile = path.c_str();
    std::wstring dir = util::Parent(path);
    sei.lpDirectory = dir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    ShellExecuteExW(&sei);
}

void ShowProperties(HWND owner, const std::vector<std::wstring>& paths) {
    if (paths.size() == 1) { SHObjectProperties(owner, SHOP_FILEPATH, paths[0].c_str(), nullptr); return; }
    Items it;
    if (!it.Init(paths)) return;
    Com<IDataObject> obj;
    if (SUCCEEDED(it.parent->GetUIObjectOf(owner, (UINT)it.kids.size(), it.kids.data(), IID_IDataObject, nullptr, obj.PutVoid())))
        SHMultiFileProperties(obj.Get(), 0);
}

std::wstring ResolveLinkToFolder(const std::wstring& lnk) {
    Com<IShellLinkW> sl;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, sl.PutVoid()))) return L"";
    Com<IPersistFile> pf;
    if (FAILED(sl.As(pf)) || FAILED(pf->Load(lnk.c_str(), STGM_READ))) return L"";
    wchar_t target[MAX_PATH * 4] = {};
    WIN32_FIND_DATAW fd{};
    if (FAILED(sl->GetPath(target, MAX_PATH * 4, &fd, SLGP_RAWPATH))) return L"";
    std::wstring t = util::ExpandEnv(target);
    DWORD a = GetFileAttributesW(t.c_str());
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) return t;
    return L"";
}

// ── 우클릭 메뉴 ──
static IContextMenu2* g_cm2 = nullptr;
static IContextMenu3* g_cm3 = nullptr;

bool HandleMenuMessage(UINT msg, WPARAM wp, LPARAM lp, LRESULT* result) {
    if (g_cm3) {
        LRESULT r = 0;
        if (SUCCEEDED(g_cm3->HandleMenuMsg2(msg, wp, lp, &r))) { if (result) *result = r; return true; }
    } else if (g_cm2) {
        if (SUCCEEDED(g_cm2->HandleMenuMsg(msg, wp, lp))) { if (result) *result = 0; return true; }
    }
    return false;
}

static std::wstring VerbOf(IContextMenu* cm, UINT cmd) {
    wchar_t buf[256] = {};
    if (FAILED(cm->GetCommandString(cmd, GCS_VERBW, nullptr, (LPSTR)buf, 256))) return L"";
    return util::Lower(buf);
}

constexpr UINT kFirst = 100, kLast = 0x7FFF;
constexpr UINT kOurNewTab = 1, kOurCopyTo = 2, kOurMoveTo = 3, kOurFavorite = 4, kOurQuick = 5;

static Ctx RunMenu(HWND owner, IContextMenu* cm, POINT pt, bool extended, bool singleFolder, bool background, const std::wstring& folder,
                   const std::wstring& favText, bool quick = false) {
    HMENU menu = CreatePopupMenu();
    UINT flags = CMF_NORMAL | CMF_CANRENAME | (extended ? CMF_EXTENDEDVERBS : 0);
    if (!favText.empty()) {
        AppendMenuW(menu, MF_STRING, kOurFavorite, favText.c_str());
        if (background) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    if (!background) {
        if (quick) AppendMenuW(menu, MF_STRING, kOurQuick, L"⚡ 퀵메뉴…");
        if (singleFolder) AppendMenuW(menu, MF_STRING, kOurNewTab, L"새 탭으로 열기");
        AppendMenuW(menu, MF_STRING, kOurCopyTo, L"폴더로 복사…");
        AppendMenuW(menu, MF_STRING, kOurMoveTo, L"폴더로 이동…");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    UINT pos = GetMenuItemCount(menu);
    if (FAILED(cm->QueryContextMenu(menu, pos, kFirst, kLast, flags))) { DestroyMenu(menu); return Ctx::None; }
    Com<IContextMenu2> c2; Com<IContextMenu3> c3;
    cm->QueryInterface(IID_IContextMenu3, c3.PutVoid());
    cm->QueryInterface(IID_IContextMenu2, c2.PutVoid());
    g_cm3 = c3.Get(); g_cm2 = c2.Get();
    UINT cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, owner, nullptr);
    g_cm3 = nullptr; g_cm2 = nullptr;
    Ctx result = Ctx::None;
    if (cmd == kOurNewTab) result = Ctx::OpenNewTab;
    else if (cmd == kOurFavorite) result = Ctx::Favorite;
    else if (cmd == kOurQuick) result = Ctx::QuickMenu;
    else if (cmd == kOurCopyTo) result = Ctx::CopyTo;
    else if (cmd == kOurMoveTo) result = Ctx::MoveTo;
    else if (cmd >= kFirst) {
        std::wstring verb = VerbOf(cm, cmd - kFirst);
        if (verb == L"rename") result = Ctx::Rename;
        else if (verb == L"delete") result = Ctx::Delete;
        else if (verb == L"cut") result = Ctx::Cut;
        else if (verb == L"copy") result = Ctx::Copy;
        else if (verb == L"paste" && background) result = Ctx::Paste;
        else if (verb == L"newfolder") result = Ctx::NewFolder;
        else if (!background && singleFolder && (verb == L"open" || verb == L"explore" || verb == L"opennewwindow"))
            result = (verb == L"opennewwindow") ? Ctx::OpenNewTab : Ctx::Open;
        else {
            CMINVOKECOMMANDINFOEX ici{};
            ici.cbSize = sizeof(ici);
            ici.fMask = CMIC_MASK_UNICODE | CMIC_MASK_PTINVOKE | (GetKeyState(VK_CONTROL) < 0 ? CMIC_MASK_CONTROL_DOWN : 0) |
                        (GetKeyState(VK_SHIFT) < 0 ? CMIC_MASK_SHIFT_DOWN : 0);
            ici.hwnd = owner;
            ici.lpVerb = MAKEINTRESOURCEA(cmd - kFirst);
            ici.lpVerbW = MAKEINTRESOURCEW(cmd - kFirst);
            ici.lpDirectoryW = folder.empty() ? nullptr : folder.c_str();
            ici.nShow = SW_SHOWNORMAL;
            ici.ptInvoke = pt;
            cm->InvokeCommand((LPCMINVOKECOMMANDINFO)&ici);
            result = Ctx::Handled;
        }
    }
    DestroyMenu(menu);
    return result;
}

Ctx ItemMenu(HWND owner, const std::vector<std::wstring>& paths, POINT pt, bool extended, bool singleFolder, const std::wstring& favText,
             bool quickMenu) {
    Items it;
    if (!it.Init(paths)) return Ctx::None;
    Com<IContextMenu> cm;
    if (FAILED(it.parent->GetUIObjectOf(owner, (UINT)it.kids.size(), it.kids.data(), IID_IContextMenu, nullptr, cm.PutVoid())))
        return Ctx::None;
    return RunMenu(owner, cm.Get(), pt, extended, singleFolder, false, util::Parent(paths[0]), favText, quickMenu);
}

static Com<IShellFolder> FolderOf(const std::wstring& folder) {
    Com<IShellFolder> sf;
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (SUCCEEDED(SHParseDisplayName(util::Normalize(folder).c_str(), nullptr, &pidl, 0, nullptr)) && pidl) {
        SHBindToObject(nullptr, pidl, nullptr, IID_IShellFolder, sf.PutVoid());
        CoTaskMemFree(pidl);
    }
    return sf;
}

Ctx BackgroundMenu(HWND owner, const std::wstring& folder, POINT pt, bool extended, const std::wstring& favText) {
    Com<IShellFolder> sf = FolderOf(folder);
    if (!sf) return Ctx::None;
    Com<IContextMenu> cm;
    if (FAILED(sf->CreateViewObject(owner, IID_IContextMenu, cm.PutVoid()))) return Ctx::None;
    return RunMenu(owner, cm.Get(), pt, extended, false, true, folder, favText);
}

bool InvokeFolderVerb(HWND owner, const std::wstring& folder, const char* verb) {
    Com<IShellFolder> sf = FolderOf(folder);
    if (!sf) return false;
    Com<IContextMenu> cm;
    if (FAILED(sf->CreateViewObject(owner, IID_IContextMenu, cm.PutVoid()))) return false;
    HMENU menu = CreatePopupMenu();
    cm->QueryContextMenu(menu, 0, kFirst, kLast, CMF_NORMAL);
    CMINVOKECOMMANDINFO ici{sizeof(ici)};
    ici.hwnd = owner;
    ici.lpVerb = verb;
    ici.nShow = SW_SHOWNORMAL;
    HRESULT hr = cm->InvokeCommand(&ici);
    DestroyMenu(menu);
    return SUCCEEDED(hr);
}

std::wstring PickFolder(HWND owner, const std::wstring& title, const std::wstring& initial) {
    Com<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog, dlg.PutVoid()))) return L"";
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(title.c_str());
    dlg->SetOkButtonLabel(L"이 폴더 선택");
    if (!initial.empty()) {
        Com<IShellItem> init;
        if (SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_IShellItem, init.PutVoid()))) dlg->SetFolder(init.Get());
    }
    if (FAILED(dlg->Show(owner))) return L"";
    Com<IShellItem> res;
    if (FAILED(dlg->GetResult(res.Put()))) return L"";
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(res->GetDisplayName(SIGDN_FILESYSPATH, &p))) { out = p; CoTaskMemFree(p); }
    return out;
}

// ── 데이터 객체·클립보드 ──
Com<IDataObject> DataObjectFor(HWND owner, const std::vector<std::wstring>& paths) {
    Com<IDataObject> obj;
    Items it;
    if (!it.Init(paths)) return obj;
    it.parent->GetUIObjectOf(owner, (UINT)it.kids.size(), it.kids.data(), IID_IDataObject, nullptr, obj.PutVoid());
    return obj;
}

static CLIPFORMAT CfPreferred() { static CLIPFORMAT cf = (CLIPFORMAT)RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT); return cf; }

static void SetDword(IDataObject* obj, CLIPFORMAT cf, DWORD v) {
    FORMATETC fe{cf, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM sm{};
    sm.tymed = TYMED_HGLOBAL;
    sm.hGlobal = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    if (!sm.hGlobal) return;
    *(DWORD*)GlobalLock(sm.hGlobal) = v;
    GlobalUnlock(sm.hGlobal);
    if (FAILED(obj->SetData(&fe, &sm, TRUE))) ReleaseStgMedium(&sm);
}

static bool g_lastWasCut = false;

bool SetClipboardFiles(HWND owner, const std::vector<std::wstring>& paths, bool cut) {
    Com<IDataObject> obj = DataObjectFor(owner, paths);
    if (!obj) return false;
    SetDword(obj.Get(), CfPreferred(), cut ? DROPEFFECT_MOVE : (DROPEFFECT_COPY | DROPEFFECT_LINK));
    if (FAILED(OleSetClipboard(obj.Get()))) return false;
    OleFlushClipboard();
    g_lastWasCut = cut;
    return true;
}

std::vector<std::wstring> FilesFromDataObject(IDataObject* obj) {
    std::vector<std::wstring> out;
    if (!obj) return out;
    FORMATETC fe{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM sm{};
    if (FAILED(obj->GetData(&fe, &sm))) return out;
    HDROP hd = (HDROP)GlobalLock(sm.hGlobal);
    if (hd) {
        UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; ++i) {
            UINT len = DragQueryFileW(hd, i, nullptr, 0);
            std::wstring s(len, L'\0');
            DragQueryFileW(hd, i, s.data(), len + 1);
            out.push_back(s);
        }
        GlobalUnlock(sm.hGlobal);
    }
    ReleaseStgMedium(&sm);
    return out;
}

DWORD PreferredEffect(IDataObject* obj) {
    FORMATETC fe{CfPreferred(), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM sm{};
    if (FAILED(obj->GetData(&fe, &sm))) return DROPEFFECT_COPY;
    DWORD v = DROPEFFECT_COPY;
    if (void* p = GlobalLock(sm.hGlobal)) { v = *(DWORD*)p; GlobalUnlock(sm.hGlobal); }
    ReleaseStgMedium(&sm);
    return v;
}

bool ClipboardFiles(std::vector<std::wstring>& paths, bool& isMove) {
    Com<IDataObject> obj;
    if (FAILED(OleGetClipboard(obj.Put())) || !obj) return false;
    paths = FilesFromDataObject(obj.Get());
    isMove = (PreferredEffect(obj.Get()) & DROPEFFECT_MOVE) != 0;
    return !paths.empty();
}

bool HasClipboardFiles() { return IsClipboardFormatAvailable(CF_HDROP) != 0; }

void ClearClipboardIfCut(const std::vector<std::wstring>& pasted) {
    // 그사이 다른 내용을 복사했으면 건드리지 않음
    std::vector<std::wstring> now;
    bool isMove = false;
    if (!ClipboardFiles(now, isMove) || !isMove || now.size() != pasted.size()) return;
    for (size_t i = 0; i < now.size(); ++i) if (!util::PathEquals(now[i], pasted[i])) return;
    if (OpenClipboard(nullptr)) { EmptyClipboard(); CloseClipboard(); }
    g_lastWasCut = false;
}

// ── 끌기 ──
DWORD DoDrag(HWND owner, const std::vector<std::wstring>& paths, bool allowMove) {
    Com<IDataObject> obj = DataObjectFor(owner, paths);
    if (!obj) return DROPEFFECT_NONE;
    DWORD eff = DROPEFFECT_NONE;
    SHDoDragDrop(owner, obj.Get(), nullptr, DROPEFFECT_COPY | (allowMove ? DROPEFFECT_MOVE : 0) | DROPEFFECT_LINK, &eff);
    return eff;
}

// ── 끌어 놓기 받기 ──
DropTarget::DropTarget(HWND hwnd, Callbacks cb) : hwnd_(hwnd), cb_(std::move(cb)) {
    CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_IDropTargetHelper, helper_.PutVoid());
}

HRESULT DropTarget::QueryInterface(REFIID riid, void** ppv) {
    if (riid == IID_IUnknown || riid == IID_IDropTarget) { *ppv = static_cast<IDropTarget*>(this); AddRef(); return S_OK; }
    *ppv = nullptr;
    return E_NOINTERFACE;
}

DWORD DropTarget::Effect(DWORD keys, POINTL pt, DWORD allowed) {
    POINT p{pt.x, pt.y};
    std::wstring target = cb_.targetAt ? cb_.targetAt(p) : L"";
    if (target.empty()) return DROPEFFECT_NONE;
    // 대상 폴더가 바뀔 때만 계산 (마우스를 움직일 때마다 파일 수천 개를 다시 따지지 않도록)
    if (target != cacheTarget_) {
        cacheTarget_ = target;
        cacheBlocked_ = false;
        cacheAllIn_ = !files_.empty();
        for (auto& f : files_) {
            // 자기 자신(또는 자기 하위 폴더) 위에 놓는 것 막기
            if (util::PathEquals(f, target)) { cacheBlocked_ = true; break; }
            if (util::IsSameOrInside(target, f)) {
                DWORD a = GetFileAttributesW(util::LongPath(f).c_str());
                if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) { cacheBlocked_ = true; break; }
            }
            if (cacheAllIn_ && !util::PathEquals(util::Parent(f), target)) cacheAllIn_ = false;
        }
        cacheSameVol_ = !files_.empty() && util::SameVolume(files_[0], target);
    }
    if (cacheBlocked_) return DROPEFFECT_NONE;
    DWORD eff;
    if ((keys & MK_CONTROL) && (keys & MK_SHIFT)) eff = DROPEFFECT_LINK;
    else if (keys & MK_CONTROL) eff = DROPEFFECT_COPY;
    else if (keys & MK_SHIFT) eff = DROPEFFECT_MOVE;
    else if (keys & MK_ALT) eff = DROPEFFECT_LINK;
    else eff = cacheSameVol_ ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
    if (!(allowed & eff)) eff = (allowed & DROPEFFECT_COPY) ? DROPEFFECT_COPY : (allowed & DROPEFFECT_MOVE) ? DROPEFFECT_MOVE : DROPEFFECT_NONE;
    // 이미 그 폴더에 있는 항목을 그 자리에 옮기는 것은 할 일 없음
    if (cacheAllIn_ && eff == DROPEFFECT_MOVE && !(keys & MK_RBUTTON)) eff = DROPEFFECT_NONE;
    if (cb_.hover) cb_.hover(p, true);
    return eff;
}

HRESULT DropTarget::DragEnter(IDataObject* obj, DWORD keys, POINTL pt, DWORD* eff) {
    obj_ = Com<IDataObject>(obj);
    if (obj) obj->AddRef();
    files_ = FilesFromDataObject(obj);
    cacheTarget_.clear();
    lastKeys_ = keys;
    POINT p{pt.x, pt.y};
    if (helper_) helper_->DragEnter(hwnd_, obj, &p, *eff);
    if (files_.empty()) {
        // 파일이 아닌 데이터: 현재 폴더의 셸 놓기 대상에 맡김
        shellTarget_.Reset();
        std::wstring folder = cb_.currentFolder ? cb_.currentFolder() : L"";
        if (!folder.empty()) {
            Com<IShellFolder> sf;
            PIDLIST_ABSOLUTE pidl = nullptr;
            if (SUCCEEDED(SHParseDisplayName(folder.c_str(), nullptr, &pidl, 0, nullptr)) && pidl) {
                SHBindToObject(nullptr, pidl, nullptr, IID_IShellFolder, sf.PutVoid());
                CoTaskMemFree(pidl);
            }
            if (sf) sf->CreateViewObject(hwnd_, IID_IDropTarget, shellTarget_.PutVoid());
        }
        if (shellTarget_) return shellTarget_->DragEnter(obj, keys, pt, eff);
        *eff = DROPEFFECT_NONE;
        return S_OK;
    }
    *eff = Effect(keys, pt, *eff);
    return S_OK;
}

HRESULT DropTarget::DragOver(DWORD keys, POINTL pt, DWORD* eff) {
    lastKeys_ = keys;
    POINT p{pt.x, pt.y};
    if (helper_) helper_->DragOver(&p, *eff);
    if (shellTarget_) return shellTarget_->DragOver(keys, pt, eff);
    *eff = files_.empty() ? DROPEFFECT_NONE : Effect(keys, pt, *eff);
    return S_OK;
}

HRESULT DropTarget::DragLeave() {
    if (helper_) helper_->DragLeave();
    if (shellTarget_) { shellTarget_->DragLeave(); shellTarget_.Reset(); }
    if (cb_.hover) cb_.hover({0, 0}, false);
    obj_.Reset();
    files_.clear();
    cacheTarget_.clear();
    return S_OK;
}

HRESULT DropTarget::Drop(IDataObject* obj, DWORD keys, POINTL pt, DWORD* eff) {
    POINT p{pt.x, pt.y};
    if (helper_) helper_->Drop(obj, &p, *eff);
    if (cb_.hover) cb_.hover({0, 0}, false);
    if (shellTarget_) {
        HRESULT hr = shellTarget_->Drop(obj, keys, pt, eff);
        shellTarget_.Reset();
        return hr;
    }
    DWORD allowed = *eff;
    // 놓는 순간의 Ctrl·Shift·Alt + 끌던 마우스 단추
    DWORD k = (keys & (MK_CONTROL | MK_SHIFT | MK_ALT)) | (lastKeys_ & (MK_LBUTTON | MK_RBUTTON));
    DWORD e = files_.empty() ? DROPEFFECT_NONE : Effect(k, pt, allowed);
    std::wstring target = cb_.targetAt ? cb_.targetAt(p) : L"";
    // 오른쪽 버튼으로 끌었으면 메뉴로 묻기
    if (e != DROPEFFECT_NONE && (k & MK_RBUTTON)) {
        std::vector<ui::MenuItem> items;
        auto add = [&](int id, const wchar_t* emoji, const wchar_t* text, bool ok) {
            ui::MenuItem m; m.id = id; m.emoji = emoji; m.text = text; m.disabled = !ok; items.push_back(m);
        };
        add(1, L"1F4CB", L"여기에 복사", (allowed & DROPEFFECT_COPY) != 0);
        add(2, L"1F69A", L"여기로 이동", (allowed & DROPEFFECT_MOVE) != 0);
        add(3, L"1F517", L"여기에 바로 가기 만들기", (allowed & DROPEFFECT_LINK) != 0);
        items.push_back(ui::MenuItem::Sep());
        add(4, L"", L"취소", true);
        UINT c = (UINT)ui::PopupMenu(hwnd_, POINT{pt.x, pt.y}, items);
        e = c == 1 ? DROPEFFECT_COPY : c == 2 ? DROPEFFECT_MOVE : c == 3 ? DROPEFFECT_LINK : DROPEFFECT_NONE;
    }
    *eff = e;
    // 놓을 곳 표시는 여기서 지움 (위에서 대상을 다시 찾느라 표시가 다시 켜졌을 수 있음)
    if (cb_.hover) cb_.hover({0, 0}, false);
    if (e != DROPEFFECT_NONE && !target.empty() && cb_.drop) {
        auto files = files_;
        cb_.drop(files, target, e);
        // 이동은 우리가 직접 처리하므로 원본 쪽 프로그램이 지우지 않도록 '복사'로 알림
        if (e == DROPEFFECT_MOVE) *eff = DROPEFFECT_NONE;
    }
    obj_.Reset();
    files_.clear();
    cacheTarget_.clear();
    return S_OK;
}

} // namespace shell
