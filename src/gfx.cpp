#include "gfx.h"
#include "util.h"

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace gfx {

namespace {
Com<ID2D1Factory1> g_d2d;
Com<IDWriteFactory> g_dw;
Com<IWICImagingFactory> g_wic;
Com<IDWriteFontCollection> g_fonts; // 시스템 글꼴 + 동봉 글꼴
std::wstring g_body = L"Malgun Gothic", g_title, g_emoji = L"Segoe UI Emoji";
Palette g_pal;

std::wstring ExeDir() {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    return util::Parent(std::wstring(buf, n));
}

bool HasFamily(IDWriteFontCollection* col, const wchar_t* name) {
    if (!col) return false;
    UINT32 idx = 0; BOOL exists = FALSE;
    return SUCCEEDED(col->FindFamilyName(name, &idx, &exists)) && exists;
}

void LoadFonts() {
    // 프로그램 폴더의 fonts\ 안 글꼴 + 시스템 글꼴을 묶어 하나의 글꼴 모음으로 사용
    Com<IDWriteFactory5> f5;
    if (SUCCEEDED(g_dw.As(f5))) {
        Com<IDWriteFontSetBuilder1> builder;
        Com<IDWriteFontSet> sys;
        if (SUCCEEDED(f5->CreateFontSetBuilder(builder.Put())) && SUCCEEDED(f5->GetSystemFontSet(sys.Put()))) {
            builder->AddFontSet(sys.Get());
            std::wstring dir = util::Join(ExeDir(), L"fonts");
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileW(util::Join(dir, L"*.*").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    std::wstring ext = util::Lower(util::Extension(fd.cFileName));
                    if (ext != L"ttf" && ext != L"otf") continue;
                    Com<IDWriteFontFile> file;
                    if (SUCCEEDED(f5->CreateFontFileReference(util::Join(dir, fd.cFileName).c_str(), nullptr, file.Put())))
                        builder->AddFontFile(file.Get());
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            Com<IDWriteFontSet> set;
            Com<IDWriteFontCollection1> col1;
            if (SUCCEEDED(builder->CreateFontSet(set.Put())) &&
                SUCCEEDED(f5->CreateFontCollectionFromFontSet(set.Get(), col1.Put()))) {
                g_fonts = Com<IDWriteFontCollection>(col1.Detach());
            }
        }
    }
    if (!g_fonts) g_dw->GetSystemFontCollection(g_fonts.Put(), FALSE);

    if (HasFamily(g_fonts.Get(), L"Pretendard")) g_body = L"Pretendard";
    else if (HasFamily(g_fonts.Get(), L"Pretendard Variable")) g_body = L"Pretendard Variable";
    else if (HasFamily(g_fonts.Get(), L"Pretendard JP")) g_body = L"Pretendard JP";
    if (HasFamily(g_fonts.Get(), L"Paperlogy")) g_title = L"Paperlogy";
    else g_title = g_body;
    if (HasFamily(g_fonts.Get(), L"Tossface")) g_emoji = L"Tossface";
}
} // namespace

bool Init() {
    if (g_d2d) return true;
    D2D1_FACTORY_OPTIONS opt{};
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &opt, g_d2d.PutVoid()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(g_dw.Put())))) return false;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), g_wic.PutVoid());
    LoadFonts();
    return true;
}

void Shutdown() { g_fonts.Reset(); g_wic.Reset(); g_dw.Reset(); g_d2d.Reset(); }
ID2D1Factory1* D2D() { return g_d2d.Get(); }
IDWriteFactory* DW() { return g_dw.Get(); }
IWICImagingFactory* WIC() { return g_wic.Get(); }
const wchar_t* BodyFont() { return g_body.c_str(); }
const wchar_t* TitleFont() { return g_title.c_str(); }
const wchar_t* EmojiFont() { return g_emoji.c_str(); }
const Palette& C() { return g_pal; }

Com<IDWriteTextFormat> Format(float size, DWRITE_FONT_WEIGHT weight, const wchar_t* family, bool noWrap, bool ellipsis) {
    Com<IDWriteTextFormat> f;
    g_dw->CreateTextFormat(family ? family : g_body.c_str(), g_fonts.Get(), weight, DWRITE_FONT_STYLE_NORMAL,
                           DWRITE_FONT_STRETCH_NORMAL, size, L"ko-KR", f.Put());
    if (!f) return f;
    f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    if (noWrap) f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (ellipsis) {
        Com<IDWriteInlineObject> sign;
        g_dw->CreateEllipsisTrimmingSign(f.Get(), sign.Put());
        DWRITE_TRIMMING t{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        f->SetTrimming(&t, sign.Get());
    }
    return f;
}

float MeasureText(IDWriteTextFormat* fmt, const std::wstring& s, float maxW) {
    if (!fmt || s.empty()) return 0;
    Com<IDWriteTextLayout> lay;
    if (FAILED(g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), fmt, maxW, 100.f, lay.Put()))) return 0;
    DWRITE_TEXT_METRICS m{};
    lay->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace;
}

// ── D2DWindow ──
static const wchar_t* kClass = L"FeatherD2DWindow";

static void RegisterOnce() {
    static bool done = false;
    if (done) return;
    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    RegisterClassExW(&wc);
    done = true;
}

D2DWindow::~D2DWindow() {
    if (hwnd_) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        SetWindowLongPtrW(hwnd_, GWLP_WNDPROC, (LONG_PTR)DefWindowProcW);
        DestroyWindow(hwnd_);
    }
}

bool D2DWindow::CreateChild(HWND parent, int id, DWORD style, DWORD exStyle) {
    RegisterOnce();
    hwnd_ = CreateWindowExW(exStyle, kClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | style, 0, 0, 10, 10,
                            parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    if (!hwnd_) return false;
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, (LONG_PTR)this);
    SetWindowLongPtrW(hwnd_, GWLP_WNDPROC, (LONG_PTR)&D2DWindow::Proc);
    scale_ = DpiScale(hwnd_);
    return true;
}

bool D2DWindow::CreateTop(const wchar_t* title, DWORD style, DWORD exStyle, HWND owner, int x, int y, int w, int h) {
    RegisterOnce();
    hwnd_ = CreateWindowExW(exStyle, kClass, title, style, x, y, w, h, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!hwnd_) return false;
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, (LONG_PTR)this);
    SetWindowLongPtrW(hwnd_, GWLP_WNDPROC, (LONG_PTR)&D2DWindow::Proc);
    scale_ = DpiScale(hwnd_);
    return true;
}

float D2DWindow::ClientW() const { RECT r{}; GetClientRect(hwnd_, &r); return (r.right - r.left) / scale_; }
float D2DWindow::ClientH() const { RECT r{}; GetClientRect(hwnd_, &r); return (r.bottom - r.top) / scale_; }

bool D2DWindow::EnsureTarget() {
    if (rt_) return true;
    RECT rc; GetClientRect(hwnd_, &rc);
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.f * scale_, 96.f * scale_);
    D2D1_HWND_RENDER_TARGET_PROPERTIES hp = D2D1::HwndRenderTargetProperties(
        hwnd_, D2D1::SizeU(std::max<LONG>(1, rc.right), std::max<LONG>(1, rc.bottom)), D2D1_PRESENT_OPTIONS_NONE);
    if (FAILED(D2D()->CreateHwndRenderTarget(props, hp, rt_.Put()))) return false;
    rt_.As(dctx_);
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), brush_.Put());
    return true;
}

LRESULT CALLBACK D2DWindow::Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* self = reinterpret_cast<D2DWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!self) return DefWindowProcW(h, m, w, l);
    return self->OnMessage(m, w, l);
}

LRESULT D2DWindow::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd_, &ps);
        if (EnsureTarget()) {
            rt_->BeginDraw();
            rt_->SetTransform(D2D1::Matrix3x2F::Identity());
            rt_->Clear(Col(C().bg));
            dc_ = dctx_.Get();
            if (dc_) OnPaint(dc_);
            dc_ = nullptr;
            if (rt_->EndDraw() == (HRESULT)D2DERR_RECREATE_TARGET) { rt_.Reset(); dctx_.Reset(); brush_.Reset(); OnDeviceLost(); InvalidateRect(hwnd_, nullptr, FALSE); }
        }
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_SIZE:
        if (rt_) rt_->Resize(D2D1::SizeU(std::max(1, (int)LOWORD(lp)), std::max(1, (int)HIWORD(lp))));
        Invalidate();
        return 0;
    case WM_DPICHANGED_AFTERPARENT:
    case WM_DPICHANGED:
        scale_ = DpiScale(hwnd_);
        rt_.Reset(); dctx_.Reset(); brush_.Reset();
        OnDeviceLost();
        Invalidate();
        break;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

void D2DWindow::Fill(const D2D1_RECT_F& r, UINT32 rgb, float a) { brush_->SetColor(Col(rgb, a)); dc_->FillRectangle(r, brush_.Get()); }
void D2DWindow::FillRound(const D2D1_RECT_F& r, float rad, UINT32 rgb, float a) {
    brush_->SetColor(Col(rgb, a)); dc_->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), brush_.Get());
}
void D2DWindow::Stroke(const D2D1_RECT_F& r, UINT32 rgb, float w) { brush_->SetColor(Col(rgb)); dc_->DrawRectangle(r, brush_.Get(), w); }
void D2DWindow::StrokeRound(const D2D1_RECT_F& r, float rad, UINT32 rgb, float w) {
    brush_->SetColor(Col(rgb)); dc_->DrawRoundedRectangle(D2D1::RoundedRect(r, rad, rad), brush_.Get(), w);
}
void D2DWindow::LineH(float x1, float x2, float y, UINT32 rgb, float w) {
    brush_->SetColor(Col(rgb)); dc_->DrawLine({x1, y}, {x2, y}, brush_.Get(), w);
}
void D2DWindow::LineV(float x, float y1, float y2, UINT32 rgb, float w) {
    brush_->SetColor(Col(rgb)); dc_->DrawLine({x, y1}, {x, y2}, brush_.Get(), w);
}
void D2DWindow::Text(const std::wstring& s, IDWriteTextFormat* fmt, const D2D1_RECT_F& r, UINT32 rgb, DWRITE_TEXT_ALIGNMENT align, float a) {
    if (!fmt || s.empty()) return;
    fmt->SetTextAlignment(align);
    brush_->SetColor(Col(rgb, a));
    dc_->DrawText(s.c_str(), (UINT32)s.size(), fmt, r, brush_.Get(),
                  (D2D1_DRAW_TEXT_OPTIONS)(D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT));
}
void D2DWindow::Chevron(float cx, float cy, float s, int dir, UINT32 rgb, float w) {
    brush_->SetColor(Col(rgb));
    D2D1_POINT_2F a, b, c;
    float h = s / 2;
    switch (dir) {
    case 0: a = {cx - h / 2, cy - h}; b = {cx + h / 2, cy}; c = {cx - h / 2, cy + h}; break;
    case 1: a = {cx - h, cy - h / 2}; b = {cx, cy + h / 2}; c = {cx + h, cy - h / 2}; break;
    case 2: a = {cx + h / 2, cy - h}; b = {cx - h / 2, cy}; c = {cx + h / 2, cy + h}; break;
    default: a = {cx - h, cy + h / 2}; b = {cx, cy - h / 2}; c = {cx + h, cy + h / 2}; break;
    }
    dc_->DrawLine(a, b, brush_.Get(), w);
    dc_->DrawLine(b, c, brush_.Get(), w);
}
void D2DWindow::Cross(float cx, float cy, float s, UINT32 rgb, float w) {
    brush_->SetColor(Col(rgb));
    float h = s / 2;
    dc_->DrawLine({cx - h, cy - h}, {cx + h, cy + h}, brush_.Get(), w);
    dc_->DrawLine({cx - h, cy + h}, {cx + h, cy - h}, brush_.Get(), w);
}

} // namespace gfx
