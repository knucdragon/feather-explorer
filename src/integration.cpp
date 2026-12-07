#include "integration.h"
#include "util.h"

namespace integration {

static const wchar_t* kKeyRoot = L"Software\\Classes\\CLSID\\{52205fd8-5dfb-447d-801a-d0b52f2e83e1}";
static const wchar_t* kKeyCmd = L"Software\\Classes\\CLSID\\{52205fd8-5dfb-447d-801a-d0b52f2e83e1}\\shell\\opennewwindow\\command";

std::wstring ExePath() {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    return std::wstring(buf, n);
}

static std::wstring ReadCmd() {
    wchar_t buf[2048] = {};
    DWORD cb = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, kKeyCmd, nullptr, RRF_RT_REG_SZ, nullptr, buf, &cb) != ERROR_SUCCESS) return L"";
    return buf;
}

bool IsWinEHookOn() {
    std::wstring cmd = util::Lower(ReadCmd());
    return cmd.find(L"featherexplorer") != std::wstring::npos;
}

bool SetWinEHook(bool on) {
    if (on) {
        HKEY k;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kKeyCmd, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
        std::wstring cmd = L"\"" + ExePath() + L"\" /wine";
        LSTATUS a = RegSetValueExW(k, nullptr, 0, REG_SZ, (const BYTE*)cmd.c_str(), (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
        LSTATUS b = RegSetValueExW(k, L"DelegateExecute", 0, REG_SZ, (const BYTE*)L"", sizeof(wchar_t));
        RegCloseKey(k);
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        return a == ERROR_SUCCESS && b == ERROR_SUCCESS;
    }
    // 우리가 만든 연결일 때만 지움 (다른 프로그램 설정은 건드리지 않음)
    if (!IsWinEHookOn()) return true;
    LSTATUS r = RegDeleteTreeW(HKEY_CURRENT_USER, kKeyRoot);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND;
}

static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

bool IsAutoStartOn() {
    wchar_t buf[2048] = {};
    DWORD cb = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, APP_ID, RRF_RT_REG_SZ, nullptr, buf, &cb) != ERROR_SUCCESS) return false;
    return util::Lower(buf).find(L"featherexplorer") != std::wstring::npos;
}

bool SetAutoStart(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    LSTATUS r;
    if (on) {
        std::wstring cmd = L"\"" + ExePath() + L"\" /tray";
        r = RegSetValueExW(k, APP_ID, 0, REG_SZ, (const BYTE*)cmd.c_str(), (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        r = RegDeleteValueW(k, APP_ID);
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    }
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

void OpenInWindowsExplorer(const std::wstring& path) {
    wchar_t win[MAX_PATH];
    GetWindowsDirectoryW(win, MAX_PATH);
    std::wstring exe = util::Join(win, L"explorer.exe");
    std::wstring arg = path.empty() || path.rfind(L"::", 0) == 0 ? L"shell:MyComputerFolder" : (L"\"" + path + L"\"");
    ShellExecuteW(nullptr, L"open", exe.c_str(), arg.c_str(), nullptr, SW_SHOWNORMAL);
}

} // namespace integration
