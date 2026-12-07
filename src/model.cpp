#include "model.h"
#include "util.h"
#include "fileops.h"

bool IsDrivesPath(const std::wstring& p) { return p == kDrivesPath; }

static Listing ReadDrives() {
    Listing L;
    L.path = kDrivesPath;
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

void SortEntries(std::vector<Entry>& v, int key, bool desc) {
    std::stable_sort(v.begin(), v.end(), [&](const Entry& a, const Entry& b) {
        if (a.isDrive && b.isDrive) return a.drivePath < b.drivePath;
        bool ad = a.isDir(), bd = b.isDir();
        if (ad != bd) return ad; // 폴더 먼저
        int c = 0;
        switch (key) {
        case 1: {
            std::wstring ea = ad ? L"" : util::Lower(util::Extension(a.name)), eb = bd ? L"" : util::Lower(util::Extension(b.name));
            c = StrCmpLogicalW(ea.c_str(), eb.c_str());
            break;
        }
        case 2: c = ad ? 0 : (a.size < b.size ? -1 : a.size > b.size ? 1 : 0); break;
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
