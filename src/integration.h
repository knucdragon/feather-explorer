// 윈도 연동: Win+E 대체, 윈도 탐색기 열기
#pragma once
#include "common.h"

namespace integration {
// Win+E·작업 표시줄 탐색기 아이콘이 깃털 탐색기를 열도록 연결 (현재 사용자만, 관리자 권한 불필요)
bool SetWinEHook(bool on);
bool IsWinEHookOn();
// 기본 윈도 탐색기로 폴더 열기 (Win+E 대체를 켜 두었을 때의 예외 경로)
void OpenInWindowsExplorer(const std::wstring& path);
std::wstring ExePath();
// 윈도에 로그인할 때 트레이에 미리 띄우기 (현재 사용자 시작 프로그램)
bool SetAutoStart(bool on);
bool IsAutoStartOn();
}
