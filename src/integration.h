// 윈도 연동: Win+E 대체, 윈도 탐색기 열기
#pragma once
#include "common.h"

namespace integration {
// Win+E·작업 표시줄 탐색기 아이콘이 깃털 탐색기를 열도록 연결 (현재 사용자만, 관리자 권한 불필요)
bool SetWinEHook(bool on);
bool IsWinEHookOn();
// 폴더 열기(바탕 화면 폴더 두 번 누르기 · 다른 프로그램이 폴더를 열 때)를 깃털 탐색기로
// HKCU\Software\Classes\Directory·Drive\shell 의 기본 동작을 우리 것으로 (현재 사용자만, 끄면 윈도 기본 '열기'로)
bool SetFolderHook(bool on);
bool IsFolderHookOn();
// 기본 윈도 탐색기로 폴더 열기 (기본 탐색기를 바꿔 두었을 때의 예외 경로 — 'explore' 동작이라 우리 연결을 타지 않음)
void OpenInWindowsExplorer(const std::wstring& path);
std::wstring ExePath();
// 윈도에 로그인할 때 트레이에 미리 띄우기 (현재 사용자 시작 프로그램)
bool SetAutoStart(bool on);
bool IsAutoStartOn();
}
