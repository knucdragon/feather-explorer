// 깃털 탐색기 (FeatherExplorer) — 공통 헤더
#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <commctrl.h>
#include <objbase.h>

#include <string>
#include <vector>
#include <memory>
#include <functional>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <cstdint>

#define APP_NAME L"깃털 탐색기"
#define APP_ID L"FeatherExplorer"
// 빌드할 때 CMake가 FE_VERSION="0.2.N"을 넘겨줌
#ifndef FE_VERSION
#define FE_VERSION "0.0.0"
#endif
#define APP_VERSION L"" FE_VERSION

// 최소 COM 스마트 포인터 (MinGW·MSVC 공통)
template <class T>
class Com {
public:
    Com() = default;
    Com(T* p) : p_(p) {}
    Com(const Com& o) : p_(o.p_) { if (p_) p_->AddRef(); }
    Com(Com&& o) noexcept : p_(o.p_) { o.p_ = nullptr; }
    ~Com() { Reset(); }
    Com& operator=(const Com& o) { if (this != &o) { Reset(); p_ = o.p_; if (p_) p_->AddRef(); } return *this; }
    Com& operator=(Com&& o) noexcept { if (this != &o) { Reset(); p_ = o.p_; o.p_ = nullptr; } return *this; }
    void Reset() { if (p_) { p_->Release(); p_ = nullptr; } }
    T* Get() const { return p_; }
    T** Put() { Reset(); return &p_; }
    void** PutVoid() { Reset(); return reinterpret_cast<void**>(&p_); }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    T* Detach() { T* t = p_; p_ = nullptr; return t; }
    template <class U> HRESULT As(Com<U>& out) const { return p_ ? p_->QueryInterface(__uuidof(U), out.PutVoid()) : E_POINTER; }
private:
    T* p_ = nullptr;
};

// 글자 크기 배율 (설정 '글자 크기', 1.0 = 100%) — 모든 창의 그리기 배율에 곱해 글자·줄 높이·아이콘이 함께 커짐
inline float& UiZoom() { static float z = 1.f; return z; }

// DPI 배율 × 글자 크기 배율 (창 틀처럼 실제 DPI가 필요한 곳은 GetDpiForWindow를 직접 씀)
inline float DpiScale(HWND hwnd) {
    UINT dpi = hwnd ? GetDpiForWindow(hwnd) : 96;
    if (dpi == 0) dpi = 96;
    return dpi / 96.0f * UiZoom();
}
inline int Px(HWND hwnd, float dip) { return (int)(dip * DpiScale(hwnd) + 0.5f); }

// 사용자 정의 메시지
enum : UINT {
    WM_APP_TRAY = WM_APP + 1,
    WM_APP_DIRLOADED,        // 폴더 목록 로딩 완료 (wParam=generation)
    WM_APP_DIRCHANGED,       // 폴더 변경 감지
    WM_APP_ICONSREADY,       // 아이콘 지연 로딩 일부 완료
    WM_APP_OPS_CALL,         // 작업 스레드 → UI 스레드 동기 호출 (lParam=std::function*)
    WM_APP_OPS_DONE,         // 작업 완료
    WM_APP_NAVIGATE,         // 경로 이동 요청 (lParam = new std::wstring)
    WM_APP_FOCUSLIST,
    WM_APP_ENDEDIT,          // 입력 상자 초점 잃음 → 편집 끝내기 (늦춰서 처리)
    WM_APP_QV_LOADED,        // 미리보기 내용 읽기 끝 (wParam=generation, lParam=new qv::Loaded)
    WM_APP_QV_PDF,           // PDF 정보·쪽 그림 (lParam=new qv::PdfMsg)
    WM_APP_QV_HANDLER,       // 미리보기 처리기 결과 (wParam=generation, lParam=HRESULT)
    WM_APP_QM_DONE,          // 퀵메뉴 작업 끝 (lParam=new qm::OpResult)
    WM_APP_NAV_LOADED,       // 탐색 창 목록 읽기 끝 (wParam=generation, lParam=new Listing)
    WM_APP_ASK_WINE,         // 처음 한 번: 기본 탐색기로 쓸지 물음 (창이 그려진 뒤)
    WM_APP_EXPLORER_OPEN,    // 가로챈 윈도 탐색기 창의 폴더·파일을 열기 (lParam=new std::wstring)
};
