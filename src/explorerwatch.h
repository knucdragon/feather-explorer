// 윈도 탐색기 창 가로채기 — '기본 탐색기'를 켰을 때, 깃털 탐색기가 떠 있는 동안
// 다른 프로그램이 윈도 탐색기를 직접 띄워도(내려받기의 '폴더 열기', '파일 위치 열기' 등) 깃털 탐색기로 엶
//  - 새 탐색기 창이 열리면 그 폴더·선택한 파일을 읽어 notify 창에 WM_APP_EXPLORER_OPEN(lParam=new std::wstring)으로 알리고
//    탐색기 창은 닫음
//  - 파일 시스템 폴더·내 PC·홈만 가로챔. 제어판·휴지통·네트워크·라이브러리·ZIP 안·탭이 여러 개인 창은 그대로 둠
//  - 탐색기 쪽 호출이 멈춰도 화면이 굳지 않도록 따로 된 스레드에서 처리
#pragma once
#include "common.h"
#include <atomic>
#include <memory>

class ExplorerWatcher {
public:
    explicit ExplorerWatcher(HWND notify) : notify_(notify), bypassUntil_(std::make_shared<std::atomic<ULONGLONG>>(0)) {}
    ~ExplorerWatcher() { Stop(); }
    ExplorerWatcher(const ExplorerWatcher&) = delete;
    ExplorerWatcher& operator=(const ExplorerWatcher&) = delete;
    void Start();
    void Stop();
    bool Running() const { return thread_ != nullptr; }
    // 잠깐 가로채지 않음 (우리가 일부러 윈도 탐색기를 열 때)
    void Bypass(DWORD ms) { *bypassUntil_ = GetTickCount64() + ms; }

private:
    HWND notify_;
    std::shared_ptr<std::atomic<ULONGLONG>> bypassUntil_;
    HANDLE thread_ = nullptr;
    DWORD threadId_ = 0;
};
