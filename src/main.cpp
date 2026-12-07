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

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    std::wstring cmdline = GetCommandLineW();

    // 제거·업그레이드용: Win+E 연결 해제, 떠 있는 프로그램 닫기
    if (util::ContainsNoCase(cmdline, L"/unhook")) {
        integration::SetWinEHook(false);
        SendToRunning(L"FeatherExplorer.exe /quit", 1);
        return 0;
    }
    if (util::ContainsNoCase(cmdline, L"/quit")) {
        SendToRunning(L"FeatherExplorer.exe /quit", 1);
        return 0;
    }

    // 한 번만 실행: 이미 떠 있으면 명령줄을 넘기고 끝냄 (Win+E·단축키로 빠르게 열리도록)
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\FeatherExplorer.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        SendToRunning(cmdline, 50);
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    OleInitialize(nullptr);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&icc);
    if (!gfx::Init()) {
        MessageBoxW(nullptr, L"그래픽 기능을 초기화하지 못했습니다.", APP_NAME, MB_ICONERROR);
        return 1;
    }
    Cfg().Load();

    bool startHidden = util::ContainsNoCase(cmdline, L"/tray");
    auto main = std::make_unique<MainWindow>();
    if (!main->Create(startHidden)) {
        MessageBoxW(nullptr, L"창을 만들지 못했습니다.", APP_NAME, MB_ICONERROR);
        return 1;
    }
    main->HandleCommandLine(cmdline, false);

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
