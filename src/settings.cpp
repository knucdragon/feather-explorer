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
    theme = std::clamp(GetI(L"View", L"theme", 0), 0, 2);
    colExt = std::clamp(GetI(L"View", L"colExt", 64), 36, 400);
    colSize = std::clamp(GetI(L"View", L"colSize", 84), 40, 400);
    colDate = std::clamp(GetI(L"View", L"colDate", 124), 60, 400);
    colAttr = std::clamp(GetI(L"View", L"colAttr", 52), 36, 400);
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

// 한꺼번에 임시 파일로 쓴 뒤 바꿔 끼움 (쓰다가 꺼져도 설정 파일이 깨지지 않도록)
void Settings::Save() const {
    std::wstring t;
    auto sec = [&](const wchar_t* name) { t += L"["; t += name; t += L"]\r\n"; };
    auto kv = [&](const wchar_t* k, const std::wstring& v) { t += k; t += L"="; t += v; t += L"\r\n"; };
    auto ki = [&](const wchar_t* k, long long v) { kv(k, std::to_wstring(v)); };
    sec(L"Window");
    ki(L"x", x); ki(L"y", y); ki(L"w", w); ki(L"h", h);
    ki(L"maximized", maximized); ki(L"dual", dual); ki(L"split", (int)(split * 1000)); ki(L"activePane", activePane);
    sec(L"View");
    ki(L"showHidden", showHidden); ki(L"theme", theme);
    ki(L"colExt", colExt); ki(L"colSize", colSize); ki(L"colDate", colDate); ki(L"colAttr", colAttr);
    sec(L"Operation");
    ki(L"confirmMove", confirmMove); ki(L"winEHook", winEHook);
    ki(L"hotkeyMods", (int)hotkeyMods); ki(L"hotkeyVk", (int)hotkeyVk); ki(L"trayTipShown", trayTipShown);
    for (int p = 0; p < 2; ++p) {
        std::wstring name = L"Pane" + std::to_wstring(p);
        sec(name.c_str());
        const PaneSettings& ps = pane[p];
        ki(L"tabCount", (long long)ps.tabs.size());
        for (size_t i = 0; i < ps.tabs.size(); ++i) kv((L"tab" + std::to_wstring(i)).c_str(), ps.tabs[i]);
        ki(L"activeTab", ps.activeTab); ki(L"viewMode", ps.viewMode); ki(L"sortKey", ps.sortKey); ki(L"sortDesc", ps.sortDesc);
    }
    std::wstring ini = IniPath(), tmp = ini + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    WORD bom = 0xFEFF;
    DWORD wr = 0;
    bool ok = WriteFile(h, &bom, 2, &wr, nullptr) && WriteFile(h, t.data(), (DWORD)(t.size() * sizeof(wchar_t)), &wr, nullptr);
    FlushFileBuffers(h);
    CloseHandle(h);
    if (ok) MoveFileExW(tmp.c_str(), ini.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    else DeleteFileW(tmp.c_str());
}
