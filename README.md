# 깃털 탐색기 (FeatherExplorer)

깃털x 포트폴리오의 탭·두 창 윈도 파일 탐색기. 레퍼런스는 Nexus File.

## 대원칙
- 빠르게 열릴 것 — 트레이 상주 + 미리 만든 창 다시 표시, 가상 목록, 아이콘 지연 로딩
- 파일 손실이 없을 것 — 임시 이름으로 쓰고 확인 후 확정, 안전한 이동, 링크 안전 처리, 긴 경로, 실패 목록 보고
- Win+E 또는 별도 단축키(Ctrl+Alt+E)로 열릴 것
- 메뉴로 화면이 줄지 않을 것 — 메뉴 줄·제목 표시줄 없음(탭이 제목 표시줄 자리), 탭·주소·상태 줄만
- 디자인 — 제목 페이퍼로지, 본문 프리텐다드(둘 다 동봉), 아이콘 토스페이스(원본 SVG를 실행 파일에 넣어 Direct2D로 그림)

## 디자인
- 깃털x 아이콘 가족 '깃털이' — 노란 깃털 + 탭 달린 폴더 소품 (`tools/make_icons.py`, 가족 미리 보기 `res/icons/family-preview.png`)
- 대화 상자·메뉴·진행 창·설치 화면 모두 우리 스타일로 직접 그림 (윈도 기본 대화 상자·메뉴 대신)
- 밝은·어두운 테마: 윈도 설정을 따라가거나 앱 메뉴에서 고정
- 파일 목록 아이콘은 종류를 정확히 알 수 있도록 윈도 시스템 아이콘을 그대로 씀

## 설치 프로그램
- `FeatherExplorerSetup-*.exe` 하나로 설치·업데이트·다시 설치·지우기 (사용자별 설치, 관리자 권한 불필요)
- 설치할 때 고르기: 윈도 시작할 때 트레이에 띄우기 · Win+E로 열기 · 바탕 화면 바로 가기
- 안에 MSI를 넣어 화면 없이 실행하고 진행만 받아 보여 줌 → 업그레이드·제거는 윈도 설치 관리자가 안전하게 처리
- '앱 및 기능'의 제거 단추도 같은 화면으로 열림 (`%LOCALAPPDATA%\FeatherExplorer\Setup`에 보관)
- 명령줄: `/quiet`(화면 없이 설치), `/uninstall [/quiet]`

## 편하게 쓰는 기능
- 되돌리기(Ctrl+Z) — 이름 바꾸기·새 폴더·복사·옮기기·휴지통으로 보내기를 되돌림. 휴지통으로 보낸 것은 원래 자리로 되살림(같은 이름이 있으면 덮어쓰지 않음). 복사 되돌리기는 확인 후 휴지통으로
- 닫은 탭 다시 열기(Ctrl+Shift+T), 뒤로·앞으로 단추 오른쪽 클릭으로 지나온 폴더 목록에서 바로 이동
- 내 PC 첫 화면에 즐겨찾기 → 자주 쓰는 폴더(바탕 화면·다운로드·문서·사진·음악·동영상) → 드라이브 순으로 표시. 즐겨찾기는 Ctrl+D 또는 오른쪽 클릭 메뉴로 넣고 빼며, 내 PC에서 Delete를 누르면 즐겨찾기에서만 빠짐(폴더는 그대로)
- 빠른 거르기 — 치는 대로 바로 거름. 초성(`ㅅㅇ` → 사업계획서), 와일드카드(`*.jpg`), 띄어 쓴 여러 낱말(모두 들어간 것) 모두 됨. 거르는 중에는 주소 줄 오른쪽에 표시, ✕로 그만둠
- 탭 위·주소의 폴더 이름 위에 파일을 끌어 놓으면 그 폴더로 복사·이동 (탭 위에 잠시 머물면 그 탭이 열림)
- 탭을 끌어 순서 바꾸기
- 열 경계를 끌어 너비 조절 (두 번 누르면 처음 너비), 너비는 기억함
- 복사·이동·삭제·잘라내기가 끝나면 상태 줄에 결과를 잠깐 알려 줌
- 여러 작업을 동시에 하면 진행 창이 겹치지 않게 비켜 뜸

## 단축키 (윈도 탐색기 방식)
| 기능 | 단축키 |
|---|---|
| 불러오기·숨기기 (어디서든) | Ctrl+Alt+E |
| 새 탭 / 탭 닫기 / 다음 탭 | Ctrl+T / Ctrl+W / Ctrl+Tab |
| 닫은 탭 다시 열기 | Ctrl+Shift+T |
| 되돌리기 | Ctrl+Z |
| 지금 폴더를 즐겨찾기에 넣기·빼기 | Ctrl+D |
| 왼쪽·오른쪽 창 전환 | Tab |
| 두 창 보기 켜고 끄기 | Alt+F2 |
| 뒤로 / 앞으로 / 상위 폴더 | Backspace·Alt+← / Alt+→ / Alt+↑ |
| 주소 입력 | Ctrl+L, Alt+D, F4 |
| 새로 고침 | F5 |
| 이 폴더에서 빠르게 거르기 (초성·`*.jpg`·여러 낱말) / 그만두기 | Ctrl+F, F3 / Esc |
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
| 앱 메뉴 (보기·테마·윈도 연동·정보) | Alt, 또는 상태 줄 왼쪽 ☰ |

## 빌드
- GitHub Actions(windows-latest)에서 MSVC로 빌드 → 파일 작업 자동 시험 → 화면 그림 → WiX로 MSI → 설치 프로그램 → 설치·지우기 시험 → 릴리스
- 로컬: `cmake -S . -B build -G "Visual Studio 17 2022" -A x64 && cmake --build build --config Release`

## 글꼴·아이콘 라이선스
- Pretendard: SIL Open Font License 1.1 (`fonts/Pretendard-LICENSE.txt`)
- Paperlogy(페이퍼로지): SIL Open Font License 1.1 (`fonts/Paperlogy-LICENSE.txt`, freesentation.blog/paperlogy)
- Tossface(토스페이스): 토스팀 제공 — 원본 SVG를 고치지 않고 함께 배포 (`res/tossface/LICENSE.txt`, toss.im/tossface/copyright)
- 설치 화면용 작은 글꼴은 OFL 글꼴에서 쓰는 글자만 남겨 만듦 (`tools/subset_setup_fonts.py`)
