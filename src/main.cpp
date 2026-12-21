// 깃털 탐색기 — 시작점
#include "mainwnd.h"
#include "settings.h"
#include "util.h"
#include "integration.h"

// 떠 있는 깃털 탐색기에 명령 보내기
static bool SendToRunning(const std::wstring& cmdline, int waitTries) {
    HWND ipc = nullptr;
    for (int i = 0; i < waitTries && !ipc; ++i) {
        ipc = FindWindowExW(HWND_MESSAGE, nullptr, L"FeatherExplorerIPC", nullptr);
        if (!ipc) Sleep(40);
    }
    if (!ipc) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(ipc, &pid);
    AllowSetForegroundWindow(pid);
    COPYDATASTRUCT cds{0xFE01, (DWORD)((cmdline.size() + 1) * sizeof(wchar_t)), (PVOID)cmdline.c_str()};
    DWORD_PTR res = 0;
    SendMessageTimeoutW(ipc, WM_COPYDATA, 0, (LPARAM)&cds, SMTO_ABORTIFHUNG, 20000, &res);
    return true;
}

// 떠 있는 프로그램을 닫고 끝날 때까지 잠깐 기다림 (설치·제거용)
static void QuitRunning() {
    HWND ipc = FindWindowExW(HWND_MESSAGE, nullptr, L"FeatherExplorerIPC", nullptr);
    if (!ipc) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(ipc, &pid);
    HANDLE proc = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
    SendToRunning(L"FeatherExplorer.exe /quit", 1);
    if (proc) { WaitForSingleObject(proc, 8000); CloseHandle(proc); }
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    std::wstring cmdline = GetCommandLineW();
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(cmdline.c_str(), &argc);
    std::vector<std::wstring> args;
    for (int i = 1; argv && i < argc; ++i) args.push_back(argv[i]);
    if (argv) LocalFree(argv);
    auto has = [&](const wchar_t* a) {
        for (auto& x : args) if (util::Lower(x) == a) return true;
        return false;
    };
    auto after = [&](const wchar_t* a) -> std::wstring {
        for (size_t i = 0; i + 1 < args.size(); ++i) if (util::Lower(args[i]) == a) return args[i + 1];
        return L"";
    };

    // 설치·제거 프로그램이 부르는 명령 (창 없이 처리하고 끝냄)
    if (has(L"/unhook")) {
        integration::SetFolderHook(false);   // 지운 뒤 폴더가 안 열리는 일이 없도록 가장 먼저
        integration::SetWinEHook(false);
        integration::SetAutoStart(false);
        QuitRunning();
        return 0;
    }
    if (has(L"/quit")) { QuitRunning(); return 0; }
    // 설치 프로그램이 고른 선택 반영: /setdefault on|off(기본 탐색기), /setwine on|off, /setautostart on|off (/hook = /setwine on)
    // (/wine 은 Win+E로 열 때 붙는 표시라 다른 이름을 씀)
    if (has(L"/hook") || has(L"/setwine") || has(L"/setautostart") || has(L"/setdefault")) {
        Cfg().Load();
        std::wstring df = util::Lower(after(L"/setdefault"));
        if (df == L"on") {
            bool ok = integration::SetFolderHook(true);
            if (integration::SetWinEHook(true)) Cfg().winEHook = true;
            integration::SetAutoStart(true);   // 미리 떠 있어야 다른 프로그램의 '폴더 열기'를 받음
            Cfg().defaultExplorer = ok;
        } else if (df == L"off") {
            integration::SetFolderHook(false);
            integration::SetWinEHook(false);
            Cfg().winEHook = false;
            Cfg().defaultExplorer = false;
        }
        if (df == L"on" || df == L"off") Cfg().askedDefault = Cfg().askedWinE = true;
        std::wstring we = has(L"/hook") ? L"on" : util::Lower(after(L"/setwine"));
        if (we == L"on") { if (integration::SetWinEHook(true)) Cfg().winEHook = true; }
        else if (we == L"off") { integration::SetWinEHook(false); Cfg().winEHook = false; }
        if (we == L"on" || we == L"off") Cfg().askedWinE = true;   // 설치할 때 골랐으면 처음 실행 때 다시 묻지 않음
        std::wstring as = util::Lower(after(L"/setautostart"));
        if (as == L"on") integration::SetAutoStart(true);
        else if (as == L"off") integration::SetAutoStart(false);
        Cfg().Save();
        return 0;
    }
    bool shots = has(L"/shot");

    // 한 번만 실행: 이미 떠 있으면 명령줄을 넘기고 끝냄 (Win+E·단축키로 빠르게 열리도록)
    HANDLE mutex = nullptr;
    if (!shots) {
        mutex = CreateMutexW(nullptr, TRUE, L"Local\\FeatherExplorer.SingleInstance");
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            SendToRunning(cmdline, 150);
            if (mutex) CloseHandle(mutex);
            return 0;
        }
    }

    OleInitialize(nullptr);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&icc);
    if (!gfx::Init()) {
        MessageBoxW(nullptr, L"그래픽 기능을 초기화하지 못함.", APP_NAME, MB_ICONERROR);
        return 1;
    }
    Cfg().Load();
    gfx::SetDark(Cfg().theme == 0 ? gfx::SystemPrefersDark() : Cfg().theme == 2);
    // 글자 크기·글꼴 (창을 만들기 전에) — 고른 글꼴이 지워졌으면 기본 글꼴로
    UiZoom() = Cfg().zoom / 100.f;
    if (!Cfg().font.empty() && !gfx::SetBodyFont(Cfg().font)) Cfg().font.clear();

    bool startHidden = has(L"/tray") && !shots;
    auto main = std::make_unique<MainWindow>();
    if (!main->Create(startHidden)) {
        MessageBoxW(nullptr, L"창을 만들지 못함.", APP_NAME, MB_ICONERROR);
        return 1;
    }
    if (shots) {
        std::wstring dir = after(L"/shot");
        if (dir.empty()) dir = L"shots";
        main->RunShots(util::Normalize(dir));
        main->Quit(true);
    } else {
        main->HandleCommandLine(cmdline, false);
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    main.reset();
    gfx::Shutdown();
    OleUninitialize();
    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    return 0;
}
