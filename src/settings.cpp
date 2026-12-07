#include "settings.h"
#include "util.h"

static Settings g_cfg;
Settings& Cfg() { return g_cfg; }

std::wstring Settings::Dir() {
    PWSTR p = nullptr;
    std::wstring base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) { base = p; CoTaskMemFree(p); }
    std::wstring d = util::Join(base, APP_ID);
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

static std::wstring IniPath() { return util::Join(Settings::Dir(), L"settings.ini"); }

static int GetI(const wchar_t* sec, const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(sec, key, def, IniPath().c_str());
}
static std::wstring GetS(const wchar_t* sec, const wchar_t* key, const wchar_t* def = L"") {
    wchar_t buf[4096];
    GetPrivateProfileStringW(sec, key, def, buf, 4096, IniPath().c_str());
    return buf;
}
static void PutS(const wchar_t* sec, const wchar_t* key, const std::wstring& v) {
    WritePrivateProfileStringW(sec, key, v.c_str(), IniPath().c_str());
}
static void PutI(const wchar_t* sec, const wchar_t* key, int v) { PutS(sec, key, std::to_wstring(v)); }

void Settings::Load() {
    std::wstring ini = IniPath();
    if (GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    x = GetI(L"Window", L"x", CW_USEDEFAULT);
    y = GetI(L"Window", L"y", CW_USEDEFAULT);
    w = GetI(L"Window", L"w", 1280);
    h = GetI(L"Window", L"h", 800);
    maximized = GetI(L"Window", L"maximized", 0) != 0;
    dual = GetI(L"Window", L"dual", 1) != 0;
    split = GetI(L"Window", L"split", 500) / 1000.f;
    if (split < 0.1f || split > 0.9f) split = 0.5f;
    activePane = GetI(L"Window", L"activePane", 0) ? 1 : 0;
    showHidden = GetI(L"View", L"showHidden", 0) != 0;
    confirmMove = GetI(L"Operation", L"confirmMove", 1) != 0;
    winEHook = GetI(L"Operation", L"winEHook", 0) != 0;
    hotkeyMods = (UINT)GetI(L"Operation", L"hotkeyMods", MOD_CONTROL | MOD_ALT);
    hotkeyVk = (UINT)GetI(L"Operation", L"hotkeyVk", 'E');
    trayTipShown = GetI(L"Operation", L"trayTipShown", 0) != 0;
    for (int p = 0; p < 2; ++p) {
        std::wstring sec = L"Pane" + std::to_wstring(p);
        PaneSettings& ps = pane[p];
        ps.tabs.clear();
        int n = GetI(sec.c_str(), L"tabCount", 0);
        for (int i = 0; i < n && i < 64; ++i) {
            std::wstring t = GetS(sec.c_str(), (L"tab" + std::to_wstring(i)).c_str());
            if (!t.empty()) ps.tabs.push_back(t);
        }
        ps.activeTab = GetI(sec.c_str(), L"activeTab", 0);
        ps.viewMode = GetI(sec.c_str(), L"viewMode", 0);
        ps.sortKey = GetI(sec.c_str(), L"sortKey", 0);
        ps.sortDesc = GetI(sec.c_str(), L"sortDesc", 0) != 0;
    }
}

void Settings::Save() const {
    std::wstring ini = IniPath();
    // 유니코드(UTF-16) INI가 되도록 BOM으로 시작하는 빈 파일을 먼저 만듦
    if (GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) {
        HANDLE h = CreateFileW(ini.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) { DWORD wr; WORD bom = 0xFEFF; WriteFile(h, &bom, 2, &wr, nullptr); CloseHandle(h); }
    }
    PutI(L"Window", L"x", x); PutI(L"Window", L"y", y);
    PutI(L"Window", L"w", w); PutI(L"Window", L"h", h);
    PutI(L"Window", L"maximized", maximized);
    PutI(L"Window", L"dual", dual);
    PutI(L"Window", L"split", (int)(split * 1000));
    PutI(L"Window", L"activePane", activePane);
    PutI(L"View", L"showHidden", showHidden);
    PutI(L"Operation", L"confirmMove", confirmMove);
    PutI(L"Operation", L"winEHook", winEHook);
    PutI(L"Operation", L"hotkeyMods", (int)hotkeyMods);
    PutI(L"Operation", L"hotkeyVk", (int)hotkeyVk);
    PutI(L"Operation", L"trayTipShown", trayTipShown);
    for (int p = 0; p < 2; ++p) {
        std::wstring sec = L"Pane" + std::to_wstring(p);
        WritePrivateProfileStringW(sec.c_str(), nullptr, nullptr, ini.c_str()); // 구역 비우기
        const PaneSettings& ps = pane[p];
        PutI(sec.c_str(), L"tabCount", (int)ps.tabs.size());
        for (size_t i = 0; i < ps.tabs.size(); ++i) PutS(sec.c_str(), (L"tab" + std::to_wstring(i)).c_str(), ps.tabs[i]);
        PutI(sec.c_str(), L"activeTab", ps.activeTab);
        PutI(sec.c_str(), L"viewMode", ps.viewMode);
        PutI(sec.c_str(), L"sortKey", ps.sortKey);
        PutI(sec.c_str(), L"sortDesc", ps.sortDesc);
    }
}
