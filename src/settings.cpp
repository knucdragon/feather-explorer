#include "settings.h"
#include "util.h"
#include <map>

static Settings g_cfg;
Settings& Cfg() { return g_cfg; }

std::wstring Settings::Dir() {
    static std::wstring cached;   // 한 번만 찾음
    if (!cached.empty()) return cached;
    PWSTR p = nullptr;
    std::wstring base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) { base = p; CoTaskMemFree(p); }
    std::wstring d = util::Join(base, APP_ID);
    CreateDirectoryW(d.c_str(), nullptr);
    if (!base.empty()) cached = d;
    return d;
}

static std::wstring IniPath() { return util::Join(Settings::Dir(), L"settings.ini"); }

// 설정 파일을 한 번에 읽어 [구역] 키=값 표로 (키마다 파일을 다시 여는 GetPrivateProfile* 대신 — 시작이 빨라짐)
using IniMap = std::map<std::wstring, std::map<std::wstring, std::wstring>>;
static bool ReadIni(const std::wstring& path, IniMap& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart > 4 * 1024 * 1024) { CloseHandle(h); return false; }
    std::string raw((size_t)sz.QuadPart, '\0');
    DWORD got = 0;
    BOOL ok = raw.empty() || ReadFile(h, raw.data(), (DWORD)raw.size(), &got, nullptr);
    CloseHandle(h);
    if (!ok) return false;
    raw.resize(got);
    std::wstring text;
    if (raw.size() >= 2 && (unsigned char)raw[0] == 0xFF && (unsigned char)raw[1] == 0xFE) {
        text.assign((raw.size() - 2) / 2, L'\0');
        memcpy(text.data(), raw.data() + 2, text.size() * 2);
    } else {
        size_t off = (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) ? 3 : 0;
        int n = MultiByteToWideChar(CP_UTF8, 0, raw.data() + off, (int)(raw.size() - off), nullptr, 0);
        text.assign(n > 0 ? n : 0, L'\0');
        if (n > 0) MultiByteToWideChar(CP_UTF8, 0, raw.data() + off, (int)(raw.size() - off), text.data(), n);
    }
    std::wstring sec;
    size_t i = 0;
    while (i < text.size()) {
        size_t e = text.find(L'\n', i);
        if (e == std::wstring::npos) e = text.size();
        std::wstring line = util::Trim(text.substr(i, e - i));
        i = e + 1;
        if (line.empty() || line[0] == L';') continue;
        if (line.front() == L'[' && line.back() == L']') { sec = util::Lower(line.substr(1, line.size() - 2)); continue; }
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        out[sec][util::Lower(util::Trim(line.substr(0, eq)))] = util::Trim(line.substr(eq + 1));
    }
    return true;
}

void Settings::Load() {
    IniMap ini;
    if (!ReadIni(IniPath(), ini)) { fresh = true; return; }
    auto S = [&](const wchar_t* sec, const wchar_t* key, const wchar_t* def = L"") -> std::wstring {
        auto a = ini.find(util::Lower(sec));
        if (a == ini.end()) return def;
        auto b = a->second.find(util::Lower(key));
        return b == a->second.end() ? std::wstring(def) : b->second;
    };
    auto I = [&](const wchar_t* sec, const wchar_t* key, int def) -> int {
        std::wstring v = S(sec, key);
        if (v.empty()) return def;
        wchar_t* end = nullptr;
        long long n = wcstoll(v.c_str(), &end, 10);
        return (end && end != v.c_str()) ? (int)n : def;
    };
    x = I(L"Window", L"x", CW_USEDEFAULT);
    y = I(L"Window", L"y", CW_USEDEFAULT);
    w = I(L"Window", L"w", 1280);
    h = I(L"Window", L"h", 800);
    maximized = I(L"Window", L"maximized", 0) != 0;
    dual = I(L"Window", L"dual", 0) != 0;
    split = I(L"Window", L"split", 500) / 1000.f;
    if (split < 0.1f || split > 0.9f) split = 0.5f;
    activePane = I(L"Window", L"activePane", 0) ? 1 : 0;
    showHidden = I(L"View", L"showHidden", 0) != 0;
    theme = std::clamp(I(L"View", L"theme", 0), 0, 2);
    zoom = SnapZoom(I(L"View", L"zoom", 100));
    font = S(L"View", L"font");
    layout = std::clamp(I(L"View", L"layout", 0), 0, 1);
    folderOrder = std::clamp(I(L"View", L"folderOrder", 0), 0, 2);
    showNav = I(L"View", L"showNav", 1) != 0;
    navW = std::clamp(I(L"View", L"navW", 210), 140, 420);
    colExt = std::clamp(I(L"View", L"colExt", 64), 36, 400);
    colSize = std::clamp(I(L"View", L"colSize", 84), 40, 400);
    colDate = std::clamp(I(L"View", L"colDate", 124), 60, 400);
    colAttr = std::clamp(I(L"View", L"colAttr", 52), 36, 400);
    confirmMove = I(L"Operation", L"confirmMove", 1) != 0;
    winEHook = I(L"Operation", L"winEHook", 0) != 0;
    hotkeyMods = (UINT)I(L"Operation", L"hotkeyMods", MOD_CONTROL | MOD_ALT);
    hotkeyVk = (UINT)I(L"Operation", L"hotkeyVk", 'E');
    trayTipShown = I(L"Operation", L"trayTipShown", 0) != 0;
    tipVersion = I(L"Operation", L"tipVersion", 0);
    askedWinE = I(L"Operation", L"askedWinE", 0) != 0;
    defaultExplorer = I(L"Operation", L"defaultExplorer", 0) != 0;
    askedDefault = I(L"Operation", L"askedDefault", 0) != 0;
    for (int p = 0; p < 2; ++p) {
        std::wstring sec = L"Pane" + std::to_wstring(p);
        PaneSettings& ps = pane[p];
        ps.tabs.clear();
        int n = I(sec.c_str(), L"tabCount", 0);
        for (int i = 0; i < n && i < 64; ++i) {
            std::wstring t = S(sec.c_str(), (L"tab" + std::to_wstring(i)).c_str());
            if (!t.empty()) ps.tabs.push_back(t);
        }
        ps.activeTab = I(sec.c_str(), L"activeTab", 0);
        ps.viewMode = std::clamp(I(sec.c_str(), L"viewMode", 1), 0, 1);
        ps.sortKey = std::clamp(I(sec.c_str(), L"sortKey", 0), 0, 4);
        ps.sortDesc = I(sec.c_str(), L"sortDesc", 0) != 0;
    }
    favorites.clear();
    int nf = I(L"Favorites", L"count", 0);
    for (int i = 0; i < nf && i < 200; ++i) {
        std::wstring f = S(L"Favorites", (L"f" + std::to_wstring(i)).c_str());
        if (!f.empty() && !IsFavorite(f)) favorites.push_back(f);
    }
}

bool Settings::IsFavorite(const std::wstring& path) const {
    for (auto& f : favorites) if (util::PathEquals(f, path)) return true;
    return false;
}

bool Settings::ToggleFavorite(const std::wstring& path) {
    for (size_t i = 0; i < favorites.size(); ++i)
        if (util::PathEquals(favorites[i], path)) { favorites.erase(favorites.begin() + i); return false; }
    favorites.push_back(util::Normalize(path));
    return true;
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
    ki(L"showHidden", showHidden); ki(L"theme", theme); ki(L"zoom", zoom); kv(L"font", font);
    ki(L"layout", layout); ki(L"showNav", showNav); ki(L"navW", navW); ki(L"folderOrder", folderOrder);
    ki(L"colExt", colExt); ki(L"colSize", colSize); ki(L"colDate", colDate); ki(L"colAttr", colAttr);
    sec(L"Operation");
    ki(L"confirmMove", confirmMove); ki(L"winEHook", winEHook);
    ki(L"hotkeyMods", (int)hotkeyMods); ki(L"hotkeyVk", (int)hotkeyVk); ki(L"trayTipShown", trayTipShown); ki(L"tipVersion", tipVersion); ki(L"askedWinE", askedWinE);
    ki(L"defaultExplorer", defaultExplorer); ki(L"askedDefault", askedDefault);
    for (int p = 0; p < 2; ++p) {
        std::wstring name = L"Pane" + std::to_wstring(p);
        sec(name.c_str());
        const PaneSettings& ps = pane[p];
        ki(L"tabCount", (long long)ps.tabs.size());
        for (size_t i = 0; i < ps.tabs.size(); ++i) kv((L"tab" + std::to_wstring(i)).c_str(), ps.tabs[i]);
        ki(L"activeTab", ps.activeTab); ki(L"viewMode", ps.viewMode); ki(L"sortKey", ps.sortKey); ki(L"sortDesc", ps.sortDesc);
    }
    sec(L"Favorites");
    ki(L"count", (long long)favorites.size());
    for (size_t i = 0; i < favorites.size(); ++i) kv((L"f" + std::to_wstring(i)).c_str(), favorites[i]);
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
