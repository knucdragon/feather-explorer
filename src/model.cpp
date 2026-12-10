#include "model.h"
#include "util.h"
#include "fileops.h"
#include <mutex>

bool IsDrivesPath(const std::wstring& p) { return p == kDrivesPath; }

static std::mutex g_favMu;
static std::vector<std::wstring> g_favorites;

void SetFavoriteFolders(const std::vector<std::wstring>& paths) {
    std::lock_guard<std::mutex> lk(g_favMu);
    g_favorites = paths;
}

std::vector<std::pair<std::wstring, std::wstring>> KnownFolders() {
    static const struct { const KNOWNFOLDERID* id; const wchar_t* name; } kf[] = {
        {&FOLDERID_Desktop, L"바탕 화면"}, {&FOLDERID_Downloads, L"다운로드"}, {&FOLDERID_Documents, L"문서"},
        {&FOLDERID_Pictures, L"사진"},     {&FOLDERID_Music, L"음악"},         {&FOLDERID_Videos, L"동영상"}};
    std::vector<std::pair<std::wstring, std::wstring>> v;
    for (auto& k : kf) {
        PWSTR p = nullptr;
        // 폴더가 실제로 있는지는 확인하지 않음 (OneDrive 등으로 옮겨진 경우도 윈도가 알려 준 경로 그대로)
        if (SUCCEEDED(SHGetKnownFolderPath(*k.id, KF_FLAG_DONT_VERIFY, nullptr, &p)) && p) {
            if (*p) v.push_back({k.name, p});
            CoTaskMemFree(p);
        }
    }
    return v;
}

// 내 PC의 폴더 항목 (즐겨찾기·자주 쓰는 폴더). 없어진 폴더는 보여 주지 않음
static void AddPlace(Listing& L, const std::wstring& name, const std::wstring& path, uint8_t place, int rank) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExW(util::LongPath(path).c_str(), GetFileExInfoStandard, &d) || !(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return;
    for (auto& e : L.items) if (util::PathEquals(e.drivePath, path)) return;   // 즐겨찾기와 자주 쓰는 폴더가 겹치면 한 번만
    Entry e;
    e.isDrive = true;
    e.place = place;
    e.rank = rank;
    e.drivePath = util::Normalize(path);
    e.name = name;
    e.attrs = FILE_ATTRIBUTE_DIRECTORY;
    e.mtime = d.ftLastWriteTime;
    L.items.push_back(std::move(e));
}

static Listing ReadDrives() {
    Listing L;
    L.path = kDrivesPath;
    UINT oldMode = SetErrorMode(SEM_FAILCRITICALERRORS);
    std::vector<std::wstring> favs;
    { std::lock_guard<std::mutex> lk(g_favMu); favs = g_favorites; }
    int rank = 0;
    for (auto& f : favs) {
        // 네트워크 경로는 응답이 없을 수 있어 확인 없이 이름만
        bool net = f.size() >= 2 && f[0] == L'\\' && f[1] == L'\\';
        if (net) {
            Entry e; e.isDrive = true; e.place = 1; e.rank = ++rank; e.drivePath = f; e.attrs = FILE_ATTRIBUTE_DIRECTORY;
            e.name = util::FileName(f).empty() ? f : util::FileName(f);
            L.items.push_back(std::move(e));
        } else AddPlace(L, DisplayName(f), f, 1, ++rank);
    }
    rank = 100;
    for (auto& k : KnownFolders()) AddPlace(L, k.first, k.second, 2, ++rank);
    SetErrorMode(oldMode);
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        Entry e;
        e.isDrive = true;
        e.drivePath = std::wstring(1, (wchar_t)(L'A' + i)) + L":\\";
        e.attrs = FILE_ATTRIBUTE_DIRECTORY;
        e.driveType = GetDriveTypeW(e.drivePath.c_str());
        wchar_t label[MAX_PATH] = {};
        // 이동식·CD 드라이브는 매체가 없을 때 오래 걸릴 수 있어 이름만 표시
        if (e.driveType == DRIVE_FIXED || e.driveType == DRIVE_REMOTE || e.driveType == DRIVE_RAMDISK) {
            UINT old = SetErrorMode(SEM_FAILCRITICALERRORS);
            GetVolumeInformationW(e.drivePath.c_str(), label, MAX_PATH, nullptr, nullptr, nullptr, nullptr, 0);
            ULARGE_INTEGER fr{}, tot{};
            if (GetDiskFreeSpaceExW(e.drivePath.c_str(), &fr, &tot, nullptr)) { e.free = fr.QuadPart; e.total = tot.QuadPart; }
            SetErrorMode(old);
        }
        std::wstring lab = label;
        if (lab.empty()) {
            switch (e.driveType) {
            case DRIVE_FIXED: lab = L"로컬 디스크"; break;
            case DRIVE_REMOVABLE: lab = L"이동식 디스크"; break;
            case DRIVE_REMOTE: lab = L"네트워크 드라이브"; break;
            case DRIVE_CDROM: lab = L"CD 드라이브"; break;
            default: lab = L"드라이브"; break;
            }
        }
        e.name = lab + L" (" + e.drivePath.substr(0, 2) + L")";
        e.size = e.total;
        e.rank = 1000 + i;
        L.items.push_back(std::move(e));
    }
    return L;
}

Listing ReadFolder(const std::wstring& path, bool showHidden) {
    if (IsDrivesPath(path)) return ReadDrives();
    Listing L;
    L.path = path;
    WIN32_FIND_DATAW fd;
    UINT old = SetErrorMode(SEM_FAILCRITICALERRORS);
    HANDLE h = FindFirstFileExW(util::LongPath(util::Join(path, L"*")).c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch,
                                nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        L.error = GetLastError();
        if (L.error == ERROR_FILE_NOT_FOUND) L.error = 0;
        SetErrorMode(old);
        return L;
    }
    L.items.reserve(256);
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (!showHidden && (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN)) continue;
        if (ops::IsTempPartName(fd.cFileName)) continue; // 복사 중인 임시 파일
        Entry e;
        e.name = fd.cFileName;
        e.attrs = fd.dwFileAttributes;
        e.size = util::ToU64(fd.nFileSizeHigh, fd.nFileSizeLow);
        e.mtime = fd.ftLastWriteTime;
        L.items.push_back(std::move(e));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    SetErrorMode(old);
    return L;
}

void SortEntries(std::vector<Entry>& v, int key, bool desc, int folderOrder) {
    std::stable_sort(v.begin(), v.end(), [&](const Entry& a, const Entry& b) {
        // 내 PC: 즐겨찾기 → 자주 쓰는 폴더 → 드라이브 순 (정렬 기준과 관계없이 고정)
        if (a.isDrive && b.isDrive) return a.rank != b.rank ? a.rank < b.rank : a.drivePath < b.drivePath;
        bool ad = a.isDir(), bd = b.isDir();
        if (ad != bd && folderOrder != 2) return folderOrder == 1 ? bd : ad;   // 폴더 먼저 / 파일 먼저 (오름·내림과 관계없이)
        int c = 0;
        switch (key) {
        case 1: {
            std::wstring ea = ad ? L"" : util::Lower(util::Extension(a.name)), eb = bd ? L"" : util::Lower(util::Extension(b.name));
            c = StrCmpLogicalW(ea.c_str(), eb.c_str());
            break;
        }
        case 2: {
            // 폴더는 크기가 없으므로 섞어서 정렬할 때는 가장 작은 것으로 봄
            if (ad || bd) c = ad == bd ? 0 : (ad ? -1 : 1);
            else c = a.size < b.size ? -1 : a.size > b.size ? 1 : 0;
            break;
        }
        case 3: c = CompareFileTime(&a.mtime, &b.mtime); break;
        case 4: c = (int)(a.attrs & 0xFF) - (int)(b.attrs & 0xFF); break;
        default: break;
        }
        if (c == 0) c = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
        return desc ? c > 0 : c < 0;
    });
}

std::wstring DisplayName(const std::wstring& path) {
    if (IsDrivesPath(path)) return L"내 PC";
    if (util::IsDriveRoot(path) && path.size() <= 3) {
        wchar_t label[MAX_PATH] = {};
        UINT t = GetDriveTypeW(path.c_str());
        if (t == DRIVE_FIXED) GetVolumeInformationW(path.c_str(), label, MAX_PATH, nullptr, nullptr, nullptr, nullptr, 0);
        std::wstring l = label;
        if (l.empty()) l = (t == DRIVE_REMOVABLE) ? L"이동식 디스크" : L"로컬 디스크";
        return l + L" (" + path.substr(0, 2) + L")";
    }
    return util::FileName(path);
}

void DirWatcher::Watch(const std::wstring& path, HWND notify, UINT msg, WPARAM tag) {
    if (util::PathEquals(path, path_) && stop_) return;
    Stop();
    path_ = path;
    if (IsDrivesPath(path)) return;
    stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stop_) return;
    // 감시 스레드는 자기 몫의 핸들을 따로 가짐 → 멈출 때 기다리지 않고 바로 놓아줄 수 있음
    // (응답 없는 네트워크 폴더에서 화면이 멈추지 않도록)
    HANDLE stopEvt = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), stop_, GetCurrentProcess(), &stopEvt, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        CloseHandle(stop_); stop_ = nullptr; return;
    }
    std::wstring p = path;
    std::thread([p, notify, msg, tag, stopEvt]() {
        HANDLE ch = FindFirstChangeNotificationW(util::LongPath(p).c_str(), FALSE,
            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE |
            FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_ATTRIBUTES);
        if (ch != INVALID_HANDLE_VALUE) {
            HANDLE hs[2] = {ch, stopEvt};
            for (;;) {
                DWORD r = WaitForMultipleObjects(2, hs, FALSE, INFINITE);
                if (r != WAIT_OBJECT_0) break;
                if (WaitForSingleObject(stopEvt, 0) == WAIT_OBJECT_0) break;
                PostMessageW(notify, msg, tag, 0);
                if (!FindNextChangeNotification(ch)) break;
            }
            FindCloseChangeNotification(ch);
        }
        CloseHandle(stopEvt);
    }).detach();
}

void DirWatcher::Stop() {
    if (stop_) { SetEvent(stop_); CloseHandle(stop_); stop_ = nullptr; }
    path_.clear();
}
