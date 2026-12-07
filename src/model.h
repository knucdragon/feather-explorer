// 폴더 목록 자료 — 읽기·정렬·변경 감시
#pragma once
#include "common.h"
#include <thread>

constexpr const wchar_t* kDrivesPath = L"::drives"; // 내 PC (드라이브 목록)

struct Entry {
    std::wstring name;
    DWORD attrs = 0;
    uint64_t size = 0;
    FILETIME mtime{};
    int icon = -1;          // 시스템 이미지 목록 번호
    bool iconExact = false; // 실제 파일 아이콘을 받아 왔는지
    bool selected = false;
    // 드라이브 항목
    bool isDrive = false;
    std::wstring drivePath; // "C:\"
    uint64_t total = 0, free = 0;
    UINT driveType = 0;

    bool isDir() const { return isDrive || (attrs & FILE_ATTRIBUTE_DIRECTORY); }
    bool isHidden() const { return (attrs & FILE_ATTRIBUTE_HIDDEN) != 0; }
    bool isLink() const { return (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0; }
};

struct Listing {
    std::wstring path;
    std::vector<Entry> items;
    DWORD error = 0;
    uint64_t generation = 0;
};

// 폴더 읽기 (작업 스레드에서 호출 가능)
Listing ReadFolder(const std::wstring& path, bool showHidden);
// 정렬: 폴더 먼저, 이름은 숫자 인식(파일2 < 파일10)
void SortEntries(std::vector<Entry>& v, int key, bool desc);
// 탭 제목 등에 쓰는 이름
std::wstring DisplayName(const std::wstring& path);
bool IsDrivesPath(const std::wstring& p);

// 폴더 변경 감시
class DirWatcher {
public:
    ~DirWatcher() { Stop(); }
    void Watch(const std::wstring& path, HWND notify, UINT msg, WPARAM tag);
    void Stop();
    const std::wstring& Path() const { return path_; }
private:
    std::thread th_;
    HANDLE stop_ = nullptr;
    std::wstring path_;
};
