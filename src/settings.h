// 설정 — %APPDATA%\FeatherExplorer\settings.ini (UTF-16)
#pragma once
#include "common.h"
#include <cstdlib>

struct PaneSettings {
    std::vector<std::wstring> tabs;
    int activeTab = 0;
    int viewMode = 1;   // 0 여러 열 목록, 1 자세히 (처음에는 윈도 탐색기처럼 자세히)
    int sortKey = 0;    // 0 이름 1 확장자 2 크기 3 날짜 4 속성
    bool sortDesc = false;
};

struct Settings {
    // 창
    int x = CW_USEDEFAULT, y = CW_USEDEFAULT, w = 1280, h = 800;
    bool maximized = false;
    bool dual = false;                // 처음에는 윈도 탐색기처럼 한 창 (Alt+F2로 두 창)
    float split = 0.5f;
    int activePane = 0;
    PaneSettings pane[2];
    // 표시
    bool showHidden = false;
    int layout = 0;                   // 화면 배치: 0 탐색기형(탐색 창·검색 상자·명령 줄), 1 간결형(목록을 가장 넓게)
    int folderOrder = 0;              // 정렬할 때 0 폴더 먼저, 1 파일 먼저, 2 폴더·파일 섞어서
    bool showNav = true;              // 탐색기형의 왼쪽 탐색 창
    int navW = 210;                   // 탐색 창 너비(DIP)
    int theme = 0;                    // 0 윈도 설정 따라가기, 1 밝게, 2 어둡게
    int zoom = 100;                   // 글자 크기(%) — kZoomLevels 중 하나
    std::wstring font;                // 본문 글꼴 (빈 문자열 = 기본 프리텐다드)
    int colExt = 64, colSize = 84, colDate = 124, colAttr = 52;  // 자세히 보기 열 너비(DIP)
    // 동작
    bool confirmMove = true;          // 끌어 놓아 이동할 때 확인
    bool winEHook = false;            // Win+E 대체
    UINT hotkeyMods = MOD_CONTROL | MOD_ALT;
    UINT hotkeyVk = 'E';
    bool trayTipShown = false;
    int tipVersion = 0;               // 새 기능 안내를 어디까지 보여 줬는지
    bool fresh = false;               // 설정 파일이 없었음 (처음 설치) — 저장하지 않음
    bool askedWinE = false;           // Win+E 연결을 한 번 물어봤음
    bool defaultExplorer = false;     // 기본 탐색기로 씀 (폴더 열기·Win+E·윈도 탐색기 창 가로채기)
    bool askedDefault = false;        // 기본 탐색기로 쓸지 한 번 물어봤음
    // 즐겨찾기 폴더 (내 PC 첫 화면 맨 위, 주소 줄 '내 PC' 목록에 표시)
    std::vector<std::wstring> favorites;
    bool IsFavorite(const std::wstring& path) const;
    bool ToggleFavorite(const std::wstring& path);   // 돌려주는 값: 추가했으면 true

    void Load();
    void Save() const;
    static std::wstring Dir();
};

Settings& Cfg();

// 고를 수 있는 글자 크기(%)
inline constexpr int kZoomLevels[] = {90, 100, 115, 130, 150, 175};
inline constexpr int kZoomLevelCount = (int)(sizeof(kZoomLevels) / sizeof(kZoomLevels[0]));
// 가장 가까운 단계로
inline int SnapZoom(int z) {
    int best = 100;
    for (int v : kZoomLevels) if (std::abs(v - z) < std::abs(best - z)) best = v;
    return best;
}
