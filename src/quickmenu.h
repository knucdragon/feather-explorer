// 퀵메뉴 (미리보기 중 Shift, 또는 ⚡ 단추·오른쪽 클릭)
//  - PDF: 설치된 깃털 PDF에 맡김 (합치기·그림으로·용량 줄이기·그림으로 PDF 만들기) — 탐색기에 PDF 엔진을 넣지 않아 가벼움
//  - 그림: 크기 줄이기·형식 바꾸기·돌리기 — 원본은 그대로 두고 새 파일로 저장
//  - 압축: 깃털집이 있으면 깃털집에 맡김(알아서 풀기·ZIP으로 바꾸기·백신 검사·압축), 없으면 ZIP만 윈도 압축 폴더 기능으로 풂
#pragma once
#include "common.h"
#include "fileops.h"

namespace qm {

bool IsImage(const std::wstring& path);   // 그림 작업을 할 수 있는 형식
bool IsPdf(const std::wstring& path);
bool IsZip(const std::wstring& path);
bool IsArchive(const std::wstring& path);  // 깃털집으로 열 수 있는 압축 파일 (ZIP·7Z·RAR·EGG·ALZ 등)

std::wstring FeatherZipExe();             // 깃털집이 없으면 빈 문자열
// verb: smart here folder tozip scan zip each hash — 깃털집에 파일을 한 번에 넘김
bool RunFeatherZip(HWND owner, const std::wstring& verb, const std::vector<std::wstring>& files);

std::wstring FeatherPdfExe();             // 설치되어 있지 않으면 빈 문자열
// verb: L"merge" L"toimage" L"compress" L"topdf", 빈 문자열이면 그냥 열기
bool RunFeatherPdf(HWND owner, const std::wstring& verb, const std::vector<std::wstring>& files);

enum class ImgOp { Shrink1920, Half, ToJpg, ToPng, RotateLeft, RotateRight };

struct OpResult {
    std::wstring done;                                            // 끝났을 때 알림 글
    std::vector<std::pair<std::wstring, std::wstring>> created;   // (원본, 새로 만든 것)
    std::vector<ops::Failure> failures;
    int skipped = 0;
    bool aborted = false;
};

// 지금 스레드에서 바로 실행 (COM 초기화된 스레드, 자동 시험용) — 돌려받은 것은 delete
OpResult* RunImageOp(ImgOp op, const std::vector<std::wstring>& files);
// 작업 스레드에서 실행하고 끝나면 notify 창에 WM_APP_QM_DONE (lParam = new OpResult)
void StartImageOp(HWND notify, ImgOp op, std::vector<std::wstring> files);
void StartUnzip(HWND notify, std::vector<std::wstring> zips, bool intoFolder);

} // namespace qm
