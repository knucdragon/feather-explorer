# 깃털 탐색기 (FeatherExplorer)

깃털x 포트폴리오의 탭·두 창 윈도 파일 탐색기. 레퍼런스는 Nexus File.

## 대원칙
- 빠르게 열릴 것 — 트레이 상주 + 미리 만든 창 다시 표시, 가상 목록, 아이콘 지연 로딩
- 파일 손실이 없을 것 — 임시 이름으로 쓰고 확인 후 확정, 안전한 이동, 링크 안전 처리, 긴 경로, 실패 목록 보고
- Win+E 또는 별도 단축키(Ctrl+Alt+E)로 열릴 것
- 메뉴로 화면이 줄지 않을 것 — 메뉴 줄 없음, 탭·주소·상태 줄만
- 디자인 — 프리텐다드(동봉), 페이퍼로지·토스페이스(설치된 경우 사용)

## 단축키 (윈도 탐색기 방식)
| 기능 | 단축키 |
|---|---|
| 불러오기·숨기기 (어디서든) | Ctrl+Alt+E |
| 새 탭 / 탭 닫기 / 다음 탭 | Ctrl+T / Ctrl+W / Ctrl+Tab |
| 왼쪽·오른쪽 창 전환 | Tab |
| 두 창 보기 켜고 끄기 | Alt+F2 |
| 뒤로 / 앞으로 / 상위 폴더 | Backspace·Alt+← / Alt+→ / Alt+↑ |
| 주소 입력 | Ctrl+L, Alt+D, F4 |
| 새로 고침 | F5 |
| 이름 바꾸기 | F2 |
| 휴지통으로 / 영구 삭제 | Delete / Shift+Delete |
| 복사·잘라내기·붙여넣기 | Ctrl+C / Ctrl+X / Ctrl+V |
| 경로 복사 | Ctrl+Shift+C |
| 반대편 창으로 복사 / 이동 | F7 / F8 |
| 폴더 골라 복사 / 이동 | Ctrl+Shift+F7 / Ctrl+Shift+F8 |
| 새 폴더 | Ctrl+Shift+N |
| 전체 선택 / 선택 반전 | Ctrl+A / Ctrl+Shift+I |
| 하나 선택하고 다음 줄로 | Space (Ctrl+Space는 이동 없이 선택) |
| 여러 열 목록 / 자세히 | Ctrl+Shift+5 / Ctrl+Shift+6 |
| 숨김 파일 보기 | Ctrl+H |
| 속성 | Alt+Enter |
| 앱 메뉴 | Alt, 또는 상태 줄 왼쪽 ☰ |

## 빌드
- GitHub Actions(windows-latest)에서 MSVC로 빌드 → 파일 작업 자동 시험 → WiX로 MSI 생성
- 로컬: `cmake -S . -B build -G "Visual Studio 17 2022" -A x64 && cmake --build build --config Release`

## 글꼴 라이선스
- Pretendard: SIL Open Font License 1.1 (`fonts/Pretendard-LICENSE.txt`)
- Paperlogy: SIL OFL — 설치되어 있으면 제목 글꼴로 사용
- Tossface: 토스팀 저작물 — 설치되어 있으면 이모지 글꼴로 사용 (출처: 토스팀에서 제공한 토스페이스)
