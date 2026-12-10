#include "explorerwatch.h"
#include "util.h"
#include "model.h"
#include <exdisp.h>
#include <exdispid.h>
#include <servprov.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <map>
#include <set>

namespace {

const UINT kMsgRegistered = WM_APP + 1;
const UINT_PTR kScanTimer = 1;
const wchar_t* kClass = L"FeatherExplorerWatch";

// 작은 COM 포인터 (이 파일 안에서만)
template <class T> struct Ptr {
    T* p = nullptr;
    Ptr() = default;
    Ptr(const Ptr&) = delete;
    Ptr& operator=(const Ptr&) = delete;
    ~Ptr() { if (p) p->Release(); }
    T** Put() { if (p) { p->Release(); p = nullptr; } return &p; }
    void** PutVoid() { return reinterpret_cast<void**>(Put()); }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

// 새 탐색기 창이 생겼다는 알림만 받음 (DShellWindowsEvents)
class Sink : public IDispatch {
public:
    explicit Sink(HWND w) : w_(w) {}
    virtual ~Sink() = default;
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDispatch || riid == DIID_DShellWindowsEvents) {
            *ppv = static_cast<IDispatch*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref_); }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = InterlockedDecrement(&ref_);
        if (!r) delete this;
        return r;
    }
    STDMETHODIMP GetTypeInfoCount(UINT* n) override { if (n) *n = 0; return S_OK; }
    STDMETHODIMP GetTypeInfo(UINT, LCID, ITypeInfo**) override { return E_NOTIMPL; }
    STDMETHODIMP GetIDsOfNames(REFIID, LPOLESTR*, UINT, LCID, DISPID*) override { return E_NOTIMPL; }
    STDMETHODIMP Invoke(DISPID id, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*, EXCEPINFO*, UINT*) override {
        if (id == DISPID_WINDOWREGISTERED) PostMessageW(w_, kMsgRegistered, 0, 0);
        return S_OK;
    }

private:
    HWND w_;
    volatile LONG ref_ = 1;
};

struct Pending {
    ULONGLONG first = 0, readyAt = 0, stableSince = 0;
    std::wstring lastFolder;
    bool hidden = false;
};

struct Ctx {
    HWND notify = nullptr, wnd = nullptr;
    std::shared_ptr<std::atomic<ULONGLONG>> bypass;
    IShellWindows* sw = nullptr;
    std::set<HWND> known;            // 그대로 둘 창 (켤 때 이미 있던 창, 가로채지 않기로 한 창)
    std::map<HWND, Pending> pending;
    ULONGLONG scanUntil = 0;
    bool scanning = false;
};

// 창의 지금 폴더(바탕 화면 기준 절대 이름)와 첫 번째 선택 항목(파일 시스템 경로)
bool ReadView(IWebBrowser2* wb, std::wstring& folder, std::wstring& sel) {
    Ptr<IServiceProvider> sp;
    if (FAILED(wb->QueryInterface(IID_IServiceProvider, sp.PutVoid())) || !sp) return false;
    Ptr<IShellBrowser> sb;
    if (FAILED(sp->QueryService(SID_STopLevelBrowser, IID_IShellBrowser, sb.PutVoid())) || !sb) return false;
    Ptr<IShellView> sv;
    if (FAILED(sb->QueryActiveShellView(sv.Put())) || !sv) return false;
    Ptr<IFolderView2> fv;
    if (FAILED(sv->QueryInterface(IID_IFolderView2, fv.PutVoid())) || !fv) return false;
    Ptr<IPersistFolder2> pf;
    if (FAILED(fv->GetFolder(IID_IPersistFolder2, pf.PutVoid())) || !pf) return false;
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (FAILED(pf->GetCurFolder(&pidl)) || !pidl) return false;
    PWSTR name = nullptr;
    HRESULT hr = SHGetNameFromIDList(pidl, SIGDN_DESKTOPABSOLUTEPARSING, &name);
    CoTaskMemFree(pidl);
    if (FAILED(hr) || !name) return false;
    folder = name;
    CoTaskMemFree(name);
    sel.clear();
    Ptr<IShellItemArray> arr;
    if (SUCCEEDED(fv->GetSelection(FALSE, arr.Put())) && arr) {
        DWORD n = 0;
        if (SUCCEEDED(arr->GetCount(&n)) && n > 0) {
            Ptr<IShellItem> it;
            if (SUCCEEDED(arr->GetItemAt(0, it.Put())) && it) {
                PWSTR p = nullptr;
                if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) { sel = p; CoTaskMemFree(p); }
            }
        }
    }
    return true;
}

// 가로챌 곳이면 깃털 탐색기에서 열 경로, 아니면 빈 문자열
std::wstring Classify(const std::wstring& folder) {
    if (_wcsicmp(folder.c_str(), L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}") == 0 ||   // 내 PC
        _wcsicmp(folder.c_str(), L"::{F874310E-B6B7-47DC-BC84-B9E6B38F5903}") == 0)     // 홈 (윈도 11)
        return kDrivesPath;
    bool fsPath = (folder.size() >= 3 && folder[1] == L':' && folder[2] == L'\\') || folder.rfind(L"\\\\", 0) == 0;
    if (!fsPath) return L"";                       // 제어판·휴지통·네트워크·라이브러리 등은 윈도 탐색기 그대로
    DWORD a = GetFileAttributesW(util::LongPath(folder).c_str());
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) return L"";   // ZIP 안 등
    return folder;
}

void Scan(Ctx& c) {
    if (c.scanning || !c.sw) return;
    c.scanning = true;
    ULONGLONG now = GetTickCount64();
    bool bypass = now < c.bypass->load();
    struct Win { HWND h; IWebBrowser2* wb; };
    std::vector<Win> wins;
    std::map<HWND, int> perFrame;
    long n = 0;
    c.sw->get_Count(&n);
    for (long i = 0; i < n; ++i) {
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_I4;
        v.lVal = i;
        IDispatch* d = nullptr;
        if (FAILED(c.sw->Item(v, &d)) || !d) continue;
        IWebBrowser2* wb = nullptr;
        HRESULT hr = d->QueryInterface(IID_IWebBrowser2, reinterpret_cast<void**>(&wb));
        d->Release();
        if (FAILED(hr) || !wb) continue;
        SHANDLE_PTR h = 0;
        if (FAILED(wb->get_HWND(&h)) || !h) { wb->Release(); continue; }
        wins.push_back({(HWND)h, wb});
        ++perFrame[(HWND)h];
    }
    for (auto& w : wins) {
        HWND h = w.h;
        if (c.known.count(h)) continue;
        if (bypass || perFrame[h] > 1) {   // 우리가 연 창, 탭이 여러 개인 창은 그대로
            c.known.insert(h);
            auto it = c.pending.find(h);
            if (it != c.pending.end()) { if (it->second.hidden) ShowWindow(h, SW_SHOW); c.pending.erase(it); }
            continue;
        }
        Pending& p = c.pending[h];
        if (!p.first) p.first = now;
        std::wstring folder, sel;
        if (!ReadView(w.wb, folder, sel)) {
            if (now - p.first > 4000) {   // 끝내 준비가 안 되면 손대지 않음
                if (p.hidden) ShowWindow(h, SW_SHOW);
                c.known.insert(h);
                c.pending.erase(h);
            }
            continue;
        }
        // 창이 처음 홈을 보였다가 바로 다른 폴더로 가는 경우가 있어, 같은 폴더가 잠깐 유지되는지 봄
        if (folder != p.lastFolder) {
            p.lastFolder = folder;
            p.stableSince = now;
        }
        std::wstring target = Classify(folder);
        if (target.empty()) {
            if (p.hidden) { ShowWindow(h, SW_SHOW); p.hidden = false; }
            if (now - p.stableSince >= 400) {   // 제어판 등: 그대로 둠
                c.known.insert(h);
                c.pending.erase(h);
            }
            continue;
        }
        if (!p.hidden) {
            // 가로챌 창은 바로 숨김 (깜빡임 줄이기) — '폴더 열기'는 폴더를 연 뒤 파일을 고르므로 잠깐 더 기다림
            ShowWindow(h, SW_HIDE);
            p.hidden = true;
            p.readyAt = now;
        }
        ULONGLONG settle = target == kDrivesPath ? 450 : 150;
        if (now - p.stableSince < settle) continue;
        if (sel.empty() && now - p.readyAt < 400) continue;
        std::wstring open = (!sel.empty() && target != kDrivesPath) ? sel : target;
        auto* s = new std::wstring(open);
        if (PostMessageW(c.notify, WM_APP_EXPLORER_OPEN, 0, reinterpret_cast<LPARAM>(s))) {
            w.wb->Quit();
        } else {
            delete s;
            ShowWindow(h, SW_SHOW);
        }
        c.known.insert(h);
        c.pending.erase(h);
    }
    for (auto& w : wins) w.wb->Release();
    // 닫힌 창은 목록에서 뺌
    for (auto it = c.known.begin(); it != c.known.end();) it = IsWindow(*it) ? std::next(it) : c.known.erase(it);
    for (auto it = c.pending.begin(); it != c.pending.end();) it = IsWindow(it->first) ? std::next(it) : c.pending.erase(it);
    if (now > c.scanUntil && c.pending.empty()) KillTimer(c.wnd, kScanTimer);
    c.scanning = false;
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Ctx* c = reinterpret_cast<Ctx*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (c) {
        if (m == kMsgRegistered) {
            c->scanUntil = GetTickCount64() + 4000;
            SetTimer(h, kScanTimer, 100, nullptr);
            return 0;
        }
        if (m == WM_TIMER && w == kScanTimer) { Scan(*c); return 0; }
    }
    return DefWindowProcW(h, m, w, l);
}

struct ThreadArgs {
    HWND notify;
    std::shared_ptr<std::atomic<ULONGLONG>> bypass;
    HANDLE ready;
    DWORD* threadId;
};

DWORD WINAPI ThreadMain(LPVOID param) {
    std::unique_ptr<ThreadArgs> a(reinterpret_cast<ThreadArgs*>(param));
    MSG m;
    PeekMessageW(&m, nullptr, WM_USER, WM_USER, PM_NOREMOVE);   // 스레드 메시지 큐를 먼저 만듦
    *a->threadId = GetCurrentThreadId();
    SetEvent(a->ready);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 0;
    Ctx c;
    c.notify = a->notify;
    c.bypass = a->bypass;
    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClass;
    RegisterClassW(&wc);
    c.wnd = CreateWindowExW(0, kClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    IConnectionPoint* cp = nullptr;
    DWORD cookie = 0;
    Sink* sink = nullptr;
    if (c.wnd && SUCCEEDED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_IShellWindows, reinterpret_cast<void**>(&c.sw))) && c.sw) {
        // 켤 때 이미 열려 있던 창은 건드리지 않음
        long n = 0;
        c.sw->get_Count(&n);
        for (long i = 0; i < n; ++i) {
            VARIANT v;
            VariantInit(&v);
            v.vt = VT_I4;
            v.lVal = i;
            IDispatch* d = nullptr;
            if (FAILED(c.sw->Item(v, &d)) || !d) continue;
            IWebBrowser2* wb = nullptr;
            if (SUCCEEDED(d->QueryInterface(IID_IWebBrowser2, reinterpret_cast<void**>(&wb))) && wb) {
                SHANDLE_PTR hw = 0;
                if (SUCCEEDED(wb->get_HWND(&hw)) && hw) c.known.insert((HWND)hw);
                wb->Release();
            }
            d->Release();
        }
        SetWindowLongPtrW(c.wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&c));
        IConnectionPointContainer* cpc = nullptr;
        if (SUCCEEDED(c.sw->QueryInterface(IID_IConnectionPointContainer, reinterpret_cast<void**>(&cpc))) && cpc) {
            if (SUCCEEDED(cpc->FindConnectionPoint(DIID_DShellWindowsEvents, &cp)) && cp) {
                sink = new Sink(c.wnd);
                if (FAILED(cp->Advise(sink, &cookie))) cookie = 0;
            }
            cpc->Release();
        }
        while (GetMessageW(&m, nullptr, 0, 0) > 0) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    // 정리: 숨겨 둔 채 남은 창이 있으면 다시 보이게
    for (auto& p : c.pending) if (p.second.hidden && IsWindow(p.first)) ShowWindow(p.first, SW_SHOW);
    if (c.wnd) { KillTimer(c.wnd, kScanTimer); SetWindowLongPtrW(c.wnd, GWLP_USERDATA, 0); }
    if (cp) {
        if (cookie) cp->Unadvise(cookie);
        cp->Release();
    }
    if (sink) sink->Release();
    if (c.sw) c.sw->Release();
    if (c.wnd) DestroyWindow(c.wnd);
    CoUninitialize();
    return 0;
}

} // namespace

void ExplorerWatcher::Start() {
    if (thread_) return;
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    auto* a = new ThreadArgs{notify_, bypassUntil_, ready, &threadId_};
    thread_ = CreateThread(nullptr, 0, ThreadMain, a, 0, nullptr);
    if (!thread_) {
        delete a;
    } else if (ready) {
        WaitForSingleObject(ready, 2000);   // 스레드 번호를 받은 뒤에야 끌 수 있음
    }
    if (ready) CloseHandle(ready);
}

void ExplorerWatcher::Stop() {
    if (!thread_) return;
    if (threadId_) PostThreadMessageW(threadId_, WM_QUIT, 0, 0);
    // 탐색기가 응답하지 않아 오래 걸리면 기다리지 않고 놓아 둠 (스레드는 자기 상태만 씀)
    WaitForSingleObject(thread_, 2000);
    CloseHandle(thread_);
    thread_ = nullptr;
    threadId_ = 0;
}
