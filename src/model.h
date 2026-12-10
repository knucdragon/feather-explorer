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
    // 내 PC 항목 (드라이브·자주 쓰는 폴더·즐겨찾기) — drivePath에 실제 경로
    bool isDrive = false;
    std::wstring drivePath; // "C:\" 또는 폴더 경로
    uint8_t place = 0;      // 0 드라이브, 1 즐겨찾기, 2 자주 쓰는 폴더 (내 PC에서만)
    int rank = 0;           // 내 PC 안에서의 순서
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
// folderOrder: 0 폴더 먼저, 1 파일 먼저, 2 폴더·파일 섞어서 (정렬 기준만으로)
void SortEntries(std::vector<Entry>& v, int key, bool desc, int folderOrder = 0);
// 탭 제목 등에 쓰는 이름
std::wstring DisplayName(const std::wstring& path);
bool IsDrivesPath(const std::wstring& p);
// 내 PC 첫 화면에 보여 줄 즐겨찾기 (설정이 바뀔 때 UI 스레드에서 넘겨줌 — 읽기 스레드와 안전하게 나눠 씀)
void SetFavoriteFolders(const std::vector<std::wstring>& paths);
// 자주 쓰는 폴더 (바탕 화면·다운로드·문서·사진·음악·동영상): {이름, 경로}
std::vector<std::pair<std::wstring, std::wstring>> KnownFolders();

// 폴더 변경 감시
class DirWatcher {
public:
    ~DirWatcher() { Stop(); }
    void Watch(const std::wstring& path, HWND notify, UINT msg, WPARAM tag);
    void Stop();
    const std::wstring& Path() const { return path_; }
private:
    HANDLE stop_ = nullptr;
    std::wstring path_;
};
