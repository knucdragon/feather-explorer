// 빠른 미리보기 (스페이스) — 목록의 키보드 초점을 빼앗지 않는 창
//  - 직접 그림: 그림(EXIF 방향 반영)·SVG, 글·코드, PDF(윈도 내장 엔진), ZIP 안 목록, 폴더 요약
//  - 동영상·음악: 윈도 미디어 기능(MFPlay)
//  - 한글·오피스 등: PC에 설치된 미리보기 처리기(탐색기 미리보기 창과 같은 방식)를 별도 스레드에서 띄움
//  - 그 밖: 썸네일 + 파일 정보
#pragma once
#include "gfx.h"
#include "previewdata.h"
#include <thread>
#include <deque>
#include <condition_variable>

struct IMFPMediaPlayer;

namespace qv {

struct FolderItem {
    std::wstring name;
    bool dir = false;
    uint64_t size = 0;
};

enum class Kind { None, Image, Svg, Text, Pdf, Media, Zip, Folder, Handler, Info };

// 작업 스레드에서 읽은 결과
struct Loaded {
    uint64_t gen = 0;
    Kind kind = Kind::None;
    std::wstring path, error;
    Com<IWICBitmap> bitmap;          // 그림·썸네일
    UINT imgW = 0, imgH = 0;         // 원본 크기
    std::wstring text;               // 글
    bool truncated = false;
    std::wstring encoding;
    std::vector<ZipEntry> zip;       // ZIP
    uint64_t zipTotal = 0, zipPacked = 0;
    std::vector<FolderItem> folder;  // 폴더
    int folderDirs = 0, folderFiles = 0;
    uint64_t folderBytes = 0;
    std::wstring typeName;           // 파일 종류 이름 (정보 카드)
    uint64_t size = 0;
    FILETIME mtime{};
};

// PDF 엔진 → 화면
struct PdfMsg {
    uint64_t gen = 0;
    int page = -1;                   // -1: 문서 정보
    int pageCount = 0;
    float pageW = 0, pageH = 0;      // pt
    UINT width = 0;                  // 그린 폭(px)
    Com<IWICBitmap> bitmap;
    std::wstring error;
};

// 한 번에 하나만: 새 일이 들어오면 기다리던 일은 버림 (빠르게 넘길 때 쌓이지 않도록)
class LatestWorker {
public:
    explicit LatestWorker(bool mta);
    ~LatestWorker();
    void Post(std::function<void()> job);
private:
    struct State {
        std::mutex mu;
        std::condition_variable cv;
        std::function<void()> next;
        bool quit = false;
    };
    static void Loop(std::shared_ptr<State> st, bool mta, HANDLE done);
    std::shared_ptr<State> st_;
    std::thread th_;
    HANDLE done_ = nullptr;
};

// 미리보기 처리기(IPreviewHandler) 전용 스레드 — 무거운 문서를 열어도 탐색기는 멈추지 않음
class HandlerHost {
public:
    HandlerHost();
    ~HandlerHost();
    void Load(uint64_t gen, const CLSID& clsid, const std::wstring& path, HWND parent, RECT rc, COLORREF bg, COLORREF fg, HWND notify);
    void Resize(RECT rc);
    void Unload();
    void UnloadWait(DWORD ms);   // 파일을 놓을 때까지 기다림 (이름 바꾸기·지우기 전에)
private:
    struct Cmd {
        int op = 0;   // 1 열기 2 크기 3 닫기
        HANDLE done = nullptr;   // 닫기 끝나면 알림 (스레드가 닫음)
        uint64_t gen = 0;
        CLSID clsid{};
        std::wstring path;
        HWND parent = nullptr, notify = nullptr;
        RECT rc{};
        COLORREF bg = 0, fg = 0;
    };
    struct State {
        std::mutex mu;
        std::deque<Cmd> q;
        HANDLE evt = nullptr;
        bool quit = false;
    };
    static void Loop(std::shared_ptr<State> st, HANDLE done);
    void Push(Cmd c);
    std::shared_ptr<State> st_;
    std::thread th_;
    HANDLE done_ = nullptr;
};

class PdfEngine;   // PDF 쪽 그리기 (윈도 내장 엔진, 전용 스레드)

class QuickViewHost {
public:
    virtual ~QuickViewHost() = default;
    virtual void QuickViewClosed() = 0;
    virtual void QuickViewMenu(POINT screenPt) = 0;          // ⋯ 단추 → 퀵메뉴
    virtual void QuickViewOpen(const std::wstring& path) = 0; // 기본 앱으로 열기
    // 붙여 둘 자리(화면 좌표): 두 창 보기면 반대편 창, 한 창이면 오른쪽 절반 — 목록을 가리지 않도록
    virtual bool QuickViewDockRect(RECT& screen) = 0;
};

class QuickView : public gfx::D2DWindow {
public:
    explicit QuickView(QuickViewHost* host);
    ~QuickView() override;
    // 열려 있지 않으면 owner 위에 열고, 열려 있으면 다른 파일로 바꿈
    void Show(HWND owner, const std::wstring& path, bool isDir);
    // releaseFiles: 미리보기가 열어 둔 파일(처리기·동영상·PDF)을 다 놓을 때까지 잠깐 기다림
    void Close(bool releaseFiles = false);
    bool IsOpen() const { return hwnd_ && IsWindowVisible(hwnd_); }
    const std::wstring& Path() const { return path_; }
    void OnThemeChanged() override;
    POINT MenuAnchor();   // 퀵메뉴를 띄울 자리 (화면 좌표)
    void Redock();        // 붙어 있으면 자리를 다시 맞춤 (창 이동·크기·창 전환 때)

protected:
    void OnPaint(ID2D1DeviceContext* dc) override;
    LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp) override;
    void OnDeviceLost() override;
    void OnLookChanged() override;

private:
    void MakeFonts();
    float HeaderH() const { return 54.f; }
    float FooterH() const { return kind_ == Kind::Media ? 54.f : 0.f; }
    D2D1_RECT_F ContentRect() const;
    D2D1_RECT_F BtnOpen() const;
    D2D1_RECT_F BtnMenu() const;
    D2D1_RECT_F BtnClose() const;
    D2D1_RECT_F BtnDock() const;   // 창을 옮긴 뒤에만 보임: 제자리(반대편 창 자리)로
    RECT ContentPx() const;
    void Reset(bool releaseFiles = false);
    void StartLoad(bool isDir);
    void OnLoaded(Loaded* r);
    void OnPdf(PdfMsg* m);
    void LayoutChildren();
    void ScrollBy(float dy);
    void ClampScroll();
    std::wstring Subtitle() const;
    const wchar_t* KindEmoji() const;
    // 그리기
    void PaintImage(const D2D1_RECT_F& r);
    void PaintSvg(const D2D1_RECT_F& r);
    void PaintText(const D2D1_RECT_F& r);
    void PaintPdf(const D2D1_RECT_F& r);
    void PaintZip(const D2D1_RECT_F& r);
    void PaintFolder(const D2D1_RECT_F& r);
    void PaintInfo(const D2D1_RECT_F& r, const std::wstring& note);
    void PaintMediaBar();
    void PaintMessage(const D2D1_RECT_F& r, const wchar_t* emoji, const std::wstring& msg);
    // PDF
    void PdfLayout(float width);
    void PdfRequestVisible();
    // 동영상·음악
    void StartMedia();
    void StopMedia();
    void MediaToggle();
    void MediaSeek(float x);
    double MediaPos(double* dur);
    bool MediaHasVideo();

    QuickViewHost* host_;
    std::wstring path_;
    uint64_t gen_ = 0;
    Kind kind_ = Kind::None;
    bool loading_ = false;
    std::unique_ptr<Loaded> data_;
    std::wstring handlerNote_;   // 처리기가 실패했을 때 안내
    Com<IDWriteTextFormat> fTitle_, fSub_, fBtn_, fBody_, fMono_, fSmall_, fBig_;
    // 그림
    Com<ID2D1Bitmap> d2dBmp_;
    float zoom_ = 0;             // 0 = 창에 맞춤
    D2D1_POINT_2F pan_{0, 0};
    bool panning_ = false;
    POINT panStart_{};
    D2D1_POINT_2F panBase_{};
#if FE_HAS_SVG
    Com<ID2D1SvgDocument> svg_;
#endif
    // 글
    Com<IDWriteTextLayout> layout_;
    float layoutW_ = 0, layoutH_ = 0;
    float scroll_ = 0;
    // PDF
    std::unique_ptr<PdfEngine> pdf_;
    int pdfPages_ = 0;
    float pdfAspect_ = 1.414f;
    std::vector<float> pdfAspects_;          // 쪽마다 (모르면 0)
    std::vector<float> pdfTops_;
    float pdfPageW_ = 0, pdfTotalH_ = 0;
    struct PdfBmp { UINT width = 0; Com<IWICBitmap> wic; Com<ID2D1Bitmap> d2d; };
    std::map<int, PdfBmp> pdfBmps_;
    std::wstring pdfError_;
    // 미디어
    IMFPMediaPlayer* player_ = nullptr;
    HWND video_ = nullptr;
    bool mediaHover_ = false;
    // 처리기
    HWND hostWnd_ = nullptr;
    std::unique_ptr<HandlerHost> handler_;
    bool handlerShown_ = false;
    // 작업
    std::unique_ptr<LatestWorker> worker_;
    int hoverBtn_ = -1, pressBtn_ = -1;   // 0 열기 1 퀵메뉴 2 닫기 3 재생 4 막대 5 제자리
    RECT lastRect_{};
    bool haveRect_ = false;
    bool docked_ = true;      // 주 창에 붙어 있음 (직접 옮기거나 크기를 바꾸면 떨어짐, 머리글 두 번 누르면 다시 붙음)
    bool userSizing_ = false;
    RECT sizeStart_{};
    // 파일 정보 (머리글)
    uint64_t fileSize_ = 0;
    FILETIME fileTime_{};
    std::wstring typeName_;
    bool mono_ = false;                   // 코드: 고정폭 글꼴
    CLSID handlerClsid_{};
    Com<ID2D1SolidColorBrush> brush2_;
    std::vector<int> pdfLastWant_;
    UINT pdfLastWidth_ = 0;
    void ShowHandler();
    void LoadInfo(const std::wstring& note);
    int TextLines() const;
};

} // namespace qv
