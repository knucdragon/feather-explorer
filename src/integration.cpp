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
    if (path.empty() || path.rfind(L"::", 0) == 0) {
        wchar_t win[MAX_PATH];
        GetWindowsDirectoryW(win, MAX_PATH);
        ShellExecuteW(nullptr, L"open", util::Join(win, L"explorer.exe").c_str(), L"shell:MyComputerFolder", nullptr, SW_SHOWNORMAL);
        return;
    }
    // 폴더의 '열기'는 깃털 탐색기로 바꿔 둘 수 있으므로 'explore'(윈도 탐색기 고유 동작)로 엶
    if ((INT_PTR)ShellExecuteW(nullptr, L"explore", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL) <= 32) {
        wchar_t win[MAX_PATH];
        GetWindowsDirectoryW(win, MAX_PATH);
        ShellExecuteW(nullptr, L"open", util::Join(win, L"explorer.exe").c_str(), (L"/e,\"" + path + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    }
}

// ── 폴더 열기 연결 ──
static const wchar_t* kVerb = L"FeatherExplorer";

static std::wstring RegDefault(const std::wstring& key) {
    wchar_t buf[1024] = {};
    DWORD cb = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buf, &cb) != ERROR_SUCCESS) return L"";
    return buf;
}

static bool SetDefaultStr(const std::wstring& key, const wchar_t* name, const std::wstring& v) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    LSTATUS r = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

static bool SetClassVerb(const wchar_t* cls, bool on) {
    std::wstring shell = std::wstring(L"Software\\Classes\\") + cls + L"\\shell";
    std::wstring verb = shell + L"\\" + kVerb;
    if (on) {
        std::wstring exe = ExePath();
        bool ok = SetDefaultStr(verb, nullptr, L"깃털 탐색기로 열기");
        ok = SetDefaultStr(verb, L"Icon", L"\"" + exe + L"\",0") && ok;
        ok = SetDefaultStr(verb + L"\\command", nullptr, L"\"" + exe + L"\" \"%1\"") && ok;
        ok = ok && SetDefaultStr(shell, nullptr, kVerb);   // 명령이 다 써진 뒤에야 기본 동작으로 (반쯤 바뀐 상태 방지)
        return ok;
    }
    // 기본 동작이 우리 것일 때만 되돌림 (다른 프로그램 설정은 건드리지 않음)
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, shell.c_str(), 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
        if (_wcsicmp(RegDefault(shell).c_str(), kVerb) == 0) RegDeleteValueW(k, nullptr);
        RegCloseKey(k);
    }
    LSTATUS r = RegDeleteTreeW(HKEY_CURRENT_USER, verb.c_str());
    return r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND;
}

bool IsFolderHookOn() {
    return _wcsicmp(RegDefault(L"Software\\Classes\\Directory\\shell").c_str(), kVerb) == 0 &&
           util::Lower(RegDefault(L"Software\\Classes\\Directory\\shell\\FeatherExplorer\\command")).find(L"featherexplorer") != std::wstring::npos;
}

bool SetFolderHook(bool on) {
    bool a = SetClassVerb(L"Directory", on);
    bool b = SetClassVerb(L"Drive", on);
    if (on && !(a && b)) { SetClassVerb(L"Directory", false); SetClassVerb(L"Drive", false); }   // 반만 바뀌면 되돌림
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return a && b;
}

} // namespace integration
