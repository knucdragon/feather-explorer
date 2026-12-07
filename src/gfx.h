// 그래픽 공통: Direct2D·DirectWrite·WIC, 글꼴(프리텐다드·페이퍼로지·토스페이스), 색, 사용자 그리기 창 기본형
#pragma once
#include "common.h"
#include <d2d1_1.h>
#include <dwrite_3.h>
#include <wincodec.h>

namespace gfx {

bool Init();
void Shutdown();
ID2D1Factory1* D2D();
IDWriteFactory* DW();
IWICImagingFactory* WIC();

const wchar_t* BodyFont();   // 프리텐다드 (없으면 맑은 고딕)
const wchar_t* TitleFont();  // 페이퍼로지 (없으면 본문 글꼴)
const wchar_t* EmojiFont();  // 토스페이스 (없으면 Segoe UI Emoji)

Com<IDWriteTextFormat> Format(float sizeDip, DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL,
                              const wchar_t* family = nullptr, bool noWrap = true, bool ellipsis = true);

// 색 (0xRRGGBB)
struct Palette {
    UINT32 bg = 0xFFFFFF;
    UINT32 bgSub = 0xF9FAFB;      // 패널 배경
    UINT32 bgBar = 0xF2F4F6;      // 탭·상태 줄
    UINT32 line = 0xE5E8EB;
    UINT32 text = 0x191F28;
    UINT32 text2 = 0x4E5968;
    UINT32 text3 = 0x8B95A1;
    UINT32 accent = 0x3182F6;
    UINT32 accentSoft = 0xE8F3FF;
    UINT32 select = 0xCFE3FF;     // 활성 창 선택
    UINT32 selectIdle = 0xE9EDF2; // 비활성 창 선택
    UINT32 hover = 0xF2F4F6;
    UINT32 danger = 0xF04452;
    UINT32 dirText = 0x191F28;
    UINT32 hiddenText = 0x9AA3AE;
};
const Palette& C();

inline D2D1_COLOR_F Col(UINT32 rgb, float a = 1.0f) {
    return D2D1::ColorF(((rgb >> 16) & 0xFF) / 255.f, ((rgb >> 8) & 0xFF) / 255.f, (rgb & 0xFF) / 255.f, a);
}

// 텍스트 폭 측정 (DIP)
float MeasureText(IDWriteTextFormat* fmt, const std::wstring& s, float maxW = 10000.f);

// Direct2D로 그리는 사용자 창 기본형
class D2DWindow {
public:
    virtual ~D2DWindow();
    HWND hwnd() const { return hwnd_; }
    bool CreateChild(HWND parent, int id = 0, DWORD style = 0, DWORD exStyle = 0);
    bool CreateTop(const wchar_t* title, DWORD style, DWORD exStyle, HWND owner, int x, int y, int w, int h);
    void Invalidate() { if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE); }
    float Scale() const { return scale_; }
    float ClientW() const;  // DIP
    float ClientH() const;  // DIP
    void Move(int x, int y, int w, int h) { if (hwnd_) MoveWindow(hwnd_, x, y, w, h, TRUE); }

protected:
    virtual void OnPaint(ID2D1DeviceContext* dc) = 0;
    virtual LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp);
    virtual void OnDeviceLost() {}

    // 그리기 도우미 (DIP)
    void Fill(const D2D1_RECT_F& r, UINT32 rgb, float a = 1.f);
    void FillRound(const D2D1_RECT_F& r, float radius, UINT32 rgb, float a = 1.f);
    void Stroke(const D2D1_RECT_F& r, UINT32 rgb, float w = 1.f);
    void StrokeRound(const D2D1_RECT_F& r, float radius, UINT32 rgb, float w = 1.f);
    void LineH(float x1, float x2, float y, UINT32 rgb, float w = 1.f);
    void LineV(float x, float y1, float y2, UINT32 rgb, float w = 1.f);
    void Text(const std::wstring& s, IDWriteTextFormat* fmt, const D2D1_RECT_F& r, UINT32 rgb,
              DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING, float a = 1.f);
    void Chevron(float cx, float cy, float size, int dir, UINT32 rgb, float w = 1.4f); // dir 0→ 1↓ 2← 3↑
    void Cross(float cx, float cy, float size, UINT32 rgb, float w = 1.4f);
    float Dip(int px) const { return px / scale_; }
    int PxI(float dip) const { return (int)(dip * scale_ + 0.5f); }
    ID2D1DeviceContext* dc_ = nullptr; // 그리기 중에만 유효
    HWND hwnd_ = nullptr;
    float scale_ = 1.f;

private:
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
    bool EnsureTarget();
    Com<ID2D1HwndRenderTarget> rt_;
    Com<ID2D1DeviceContext> dctx_;
    Com<ID2D1SolidColorBrush> brush_;
};

} // namespace gfx
