#include "quickview.h"
#include "util.h"
#include "settings.h"
#include <dwmapi.h>
#include <mfapi.h>
#include <mfplay.h>
#include <propvarutil.h>
#include <shobjidl.h>
#include <cmath>
#include <cfloat>

#if defined(_MSC_VER) && __has_include(<winrt/Windows.Data.Pdf.h>)
#define FE_HAS_PDF 1
#ifdef GetCurrentTime
#undef GetCurrentTime
#endif
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Data.Pdf.h>
#include <shcore.h>
#else
#define FE_HAS_PDF 0
#endif

using namespace gfx;

namespace qv {

// ════════════════ 파일 종류 ════════════════
namespace {

bool In(const std::wstring& e, std::initializer_list<const wchar_t*> l) {
    for (auto x : l) if (e == x) return true;
    return false;
}
std::wstring ExtOf(const std::wstring& path) { return util::Lower(util::Extension(util::FileName(path))); }

bool IsImageExt(const std::wstring& e) {
    return In(e, {L"jpg", L"jpeg", L"jpe", L"jfif", L"png", L"bmp", L"dib", L"gif", L"tif", L"tiff", L"ico", L"cur", L"webp",
                  L"heic", L"heif", L"avif", L"jxr", L"wdp", L"hdp", L"dds", L"jxl"});
}
bool IsMediaExt(const std::wstring& e) {
    return In(e, {L"mp4", L"m4v", L"mov", L"mkv", L"avi", L"wmv", L"webm", L"mpg", L"mpeg", L"ts", L"mts", L"m2ts", L"3gp", L"3g2",
                  L"asf", L"mp3", L"wav", L"wma", L"m4a", L"aac", L"flac", L"ogg", L"opus", L"amr", L"mid", L"midi", L"aif", L"aiff"});
}
bool IsAudioExt(const std::wstring& e) {
    return In(e, {L"mp3", L"wav", L"wma", L"m4a", L"aac", L"flac", L"ogg", L"opus", L"amr", L"mid", L"midi", L"aif", L"aiff"});
}
bool IsZipExt(const std::wstring& e) { return In(e, {L"zip", L"jar", L"whl", L"apk", L"nupkg", L"vsix", L"xpi"}); }
// 코드처럼 고정폭으로 보는 글
bool IsCodeExt(const std::wstring& e) {
    return In(e, {L"json", L"jsonc", L"xml", L"yaml", L"yml", L"toml", L"ini", L"cfg", L"conf", L"c", L"cc", L"cpp", L"cxx", L"h",
                  L"hh", L"hpp", L"hxx", L"cs", L"java", L"js", L"mjs", L"cjs", L"ts", L"tsx", L"jsx", L"py", L"pyw", L"rb", L"go",
                  L"rs", L"kt", L"kts", L"swift", L"php", L"html", L"htm", L"css", L"scss", L"sass", L"less", L"sql", L"sh",
                  L"bash", L"zsh", L"bat", L"cmd", L"ps1", L"psm1", L"reg", L"lua", L"r", L"m", L"mm", L"vb", L"vbs", L"pl",
                  L"pm", L"dart", L"gradle", L"properties", L"env", L"cmake", L"mk", L"diff", L"patch", L"csv", L"tsv", L"tex",
                  L"gitignore", L"gitattributes", L"editorconfig", L"dockerfile", L"makefile", L"svg"});
}
bool IsTextExt(const std::wstring& e) {
    return IsCodeExt(e) || In(e, {L"txt", L"text", L"md", L"markdown", L"log", L"srt", L"smi", L"vtt", L"nfo", L"rst", L"adoc", L"bib"});
}

bool PreviewHandlerFor(const std::wstring& ext, CLSID& out) {
    if (ext.empty()) return false;
    wchar_t buf[64] = {};
    DWORD n = 64;
    std::wstring dot = L"." + ext;
    if (FAILED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_SHELLEXTENSION, dot.c_str(), L"{8895b1c6-b41f-4c1c-a562-0d564250836f}", buf, &n)))
        return false;
    return SUCCEEDED(CLSIDFromString(buf, &out));
}

Com<IWICImagingFactory> NewWic() {
    Com<IWICImagingFactory> f;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), f.PutVoid());
    return f;
}

// 화면에 그릴 수 있는 형식(미리 곱한 알파 BGRA)으로 메모리에 풀어 둠
Com<IWICBitmap> ToPbgra(IWICImagingFactory* f, IWICBitmapSource* src) {
    Com<IWICBitmap> out;
    Com<IWICFormatConverter> conv;
    if (FAILED(f->CreateFormatConverter(conv.Put()))) return out;
    if (FAILED(conv->Initialize(src, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return out;
    f->CreateBitmapFromSource(conv.Get(), WICBitmapCacheOnLoad, out.Put());
    return out;
}

// EXIF 방향(휴대폰 사진) 읽기: 1 그대로 … 8
int Orientation(IWICBitmapFrameDecode* frame) {
    Com<IWICMetadataQueryReader> qr;
    if (FAILED(frame->GetMetadataQueryReader(qr.Put()))) return 1;
    for (const wchar_t* q : {L"/app1/ifd/{ushort=274}", L"/ifd/{ushort=274}"}) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(qr->GetMetadataByName(q, &v))) {
            int o = (v.vt == VT_UI2) ? v.uiVal : 1;
            PropVariantClear(&v);
            if (o >= 1 && o <= 8) return o;
        }
    }
    return 1;
}

WICBitmapTransformOptions OrientTransform(int o) {
    switch (o) {
    case 2: return WICBitmapTransformFlipHorizontal;
    case 3: return WICBitmapTransformRotate180;
    case 4: return WICBitmapTransformFlipVertical;
    case 5: return (WICBitmapTransformOptions)(WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal);
    case 6: return WICBitmapTransformRotate90;
    case 7: return (WICBitmapTransformOptions)(WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal);
    case 8: return WICBitmapTransformRotate270;
    default: return WICBitmapTransformRotate0;
    }
}

}  // namespace

// 그림 읽기 (긴 쪽이 maxSide보다 크면 줄여서, 방향 바로잡아서) — 퀵메뉴의 그림 작업도 같이 씀
Com<IWICBitmap> LoadImageOriented(IWICImagingFactory* f, const std::wstring& path, UINT maxSide, UINT* origW, UINT* origH) {
    Com<IWICBitmap> none;
    Com<IWICBitmapDecoder> dec;
    if (FAILED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, dec.Put()))) return none;
    Com<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, frame.Put()))) return none;
    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || !w || !h) return none;
    int o = Orientation(frame.Get());
    bool swap = o >= 5;
    if (origW) *origW = swap ? h : w;
    if (origH) *origH = swap ? w : h;
    Com<IWICBitmapSource> src;
    frame.As(src);
    if (maxSide && std::max(w, h) > maxSide) {
        double k = (double)maxSide / std::max(w, h);
        Com<IWICBitmapScaler> sc;
        if (SUCCEEDED(f->CreateBitmapScaler(sc.Put())) &&
            SUCCEEDED(sc->Initialize(frame.Get(), std::max(1u, (UINT)(w * k)), std::max(1u, (UINT)(h * k)), WICBitmapInterpolationModeFant)))
            sc.As(src);
    }
    if (o != 1) {
        Com<IWICBitmapFlipRotator> fr;
        if (SUCCEEDED(f->CreateBitmapFlipRotator(fr.Put())) && SUCCEEDED(fr->Initialize(src.Get(), OrientTransform(o)))) fr.As(src);
    }
    return ToPbgra(f, src.Get());
}

namespace {

// 썸네일 (윈도 탐색기와 같은 그림)
Com<IWICBitmap> Thumbnail(IWICImagingFactory* f, const std::wstring& path, int size) {
    Com<IWICBitmap> none;
    Com<IShellItemImageFactory> sf;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, __uuidof(IShellItemImageFactory), sf.PutVoid()))) return none;
    HBITMAP hb = nullptr;
    if (FAILED(sf->GetImage(SIZE{size, size}, SIIGBF_BIGGERSIZEOK, &hb)) || !hb) {
        if (FAILED(sf->GetImage(SIZE{size, size}, SIIGBF_ICONONLY, &hb)) || !hb) return none;
    }
    Com<IWICBitmap> b;
    HRESULT hr = f->CreateBitmapFromHBITMAP(hb, nullptr, WICBitmapUsePremultipliedAlpha, b.Put());
    DeleteObject(hb);
    if (FAILED(hr)) return none;
    return ToPbgra(f, b.Get());
}

// ── 글 읽기 (BOM, UTF-8, 아니면 한글 CP949) ──
std::wstring Widen(UINT cp, const char* p, size_t n, bool strict) {
    if (!n) return L"";
    int k = MultiByteToWideChar(cp, strict ? MB_ERR_INVALID_CHARS : 0, p, (int)n, nullptr, 0);
    if (k <= 0) return L"";
    std::wstring w(k, L'\0');
    MultiByteToWideChar(cp, strict ? MB_ERR_INVALID_CHARS : 0, p, (int)n, w.data(), k);
    return w;
}

bool ReadHead(const std::wstring& path, size_t max, std::string& out, uint64_t& total) {
    HANDLE h = CreateFileW(util::LongPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    GetFileSizeEx(h, &sz);
    total = (uint64_t)sz.QuadPart;
    size_t n = (size_t)std::min<uint64_t>(total, max);
    out.assign(n, '\0');
    DWORD got = 0;
    BOOL ok = n == 0 || ReadFile(h, out.data(), (DWORD)n, &got, nullptr);
    CloseHandle(h);
    if (!ok) return false;
    out.resize(got);
    return true;
}

bool LooksBinary(const std::string& b) {
    if (b.size() >= 2 && (((unsigned char)b[0] == 0xFF && (unsigned char)b[1] == 0xFE) || ((unsigned char)b[0] == 0xFE && (unsigned char)b[1] == 0xFF)))
        return false;
    size_t n = std::min<size_t>(b.size(), 8192);
    for (size_t i = 0; i < n; ++i) if (b[i] == 0) return true;
    return false;
}

std::wstring DecodeText(std::string raw, bool cut, std::wstring& enc) {
    auto u8 = [](unsigned char c) { return c; };
    if (raw.size() >= 3 && u8(raw[0]) == 0xEF && u8(raw[1]) == 0xBB && u8(raw[2]) == 0xBF) {
        enc = L"UTF-8";
        return Widen(CP_UTF8, raw.data() + 3, raw.size() - 3, false);
    }
    if (raw.size() >= 2 && u8(raw[0]) == 0xFF && u8(raw[1]) == 0xFE) {
        enc = L"UTF-16";
        std::wstring w((raw.size() - 2) / 2, L'\0');
        memcpy(w.data(), raw.data() + 2, w.size() * 2);
        return w;
    }
    if (raw.size() >= 2 && u8(raw[0]) == 0xFE && u8(raw[1]) == 0xFF) {
        enc = L"UTF-16 BE";
        std::wstring w((raw.size() - 2) / 2, L'\0');
        for (size_t i = 0; i < w.size(); ++i) w[i] = (wchar_t)((u8(raw[2 + i * 2]) << 8) | u8(raw[3 + i * 2]));
        return w;
    }
    // 앞부분만 읽었으면 끝에서 잘린 UTF-8 글자를 떼고 판별
    if (cut) {
        size_t k = raw.size(), back = 0;
        while (k > 0 && back < 3 && (u8(raw[k - 1]) & 0xC0) == 0x80) { --k; ++back; }
        if (k > 0 && u8(raw[k - 1]) >= 0xC0) raw.resize(k - 1);
    }
    std::wstring w = Widen(CP_UTF8, raw.data(), raw.size(), true);
    if (!w.empty() || raw.empty()) { enc = L"UTF-8"; return w; }
    enc = L"한글(CP949)";
    return Widen(949, raw.data(), raw.size(), false);
}

// ── ZIP 안 목록 (풀지 않고 중앙 목록만 읽음) ──
uint16_t U16(const BYTE* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t U32(const BYTE* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
uint64_t U64(const BYTE* p) { return (uint64_t)U32(p) | ((uint64_t)U32(p + 4) << 32); }

bool ReadAt(HANDLE h, uint64_t off, void* buf, DWORD n) {
    LARGE_INTEGER li;
    li.QuadPart = (LONGLONG)off;
    if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN)) return false;
    DWORD got = 0;
    return ReadFile(h, buf, n, &got, nullptr) && got == n;
}

bool IsValidUtf8(const char* p, size_t n) { return n == 0 || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p, (int)n, nullptr, 0) > 0; }

bool ReadZip(const std::wstring& path, Loaded& r) {
    HANDLE h = CreateFileW(util::LongPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { r.error = util::ErrorText(GetLastError()); return false; }
    struct Closer { HANDLE h; ~Closer() { CloseHandle(h); } } closer{h};
    LARGE_INTEGER sz{};
    GetFileSizeEx(h, &sz);
    uint64_t fsize = (uint64_t)sz.QuadPart;
    if (fsize < 22) { r.error = L"ZIP 파일이 아니거나 손상됨"; return false; }
    DWORD tail = (DWORD)std::min<uint64_t>(fsize, 65557 + 20);
    std::vector<BYTE> t(tail);
    if (!ReadAt(h, fsize - tail, t.data(), tail)) { r.error = L"파일을 읽지 못함"; return false; }
    int eocd = -1;
    for (int i = (int)tail - 22; i >= 0; --i) if (U32(&t[i]) == 0x06054b50) { eocd = i; break; }
    if (eocd < 0) { r.error = L"ZIP 파일이 아니거나 손상됨"; return false; }
    uint64_t count = U16(&t[eocd + 10]), cdSize = U32(&t[eocd + 12]), cdOff = U32(&t[eocd + 16]);
    if ((count == 0xFFFF || cdSize == 0xFFFFFFFF || cdOff == 0xFFFFFFFF) && eocd >= 20 && U32(&t[eocd - 20]) == 0x07064b50) {
        uint64_t z64 = U64(&t[eocd - 20 + 8]);
        BYTE b[56];
        if (ReadAt(h, z64, b, 56) && U32(b) == 0x06064b50) { count = U64(b + 32); cdSize = U64(b + 40); cdOff = U64(b + 48); }
    }
    if (cdOff + cdSize > fsize || cdSize > 256ull * 1024 * 1024) { r.error = L"ZIP 목록을 읽지 못함 (손상됐거나 너무 큼)"; return false; }
    std::vector<BYTE> cd((size_t)cdSize);
    if (cdSize && !ReadAt(h, cdOff, cd.data(), (DWORD)cdSize)) { r.error = L"ZIP 목록을 읽지 못함"; return false; }
    size_t p = 0;
    while (p + 46 <= cd.size() && U32(&cd[p]) == 0x02014b50) {
        uint16_t flags = U16(&cd[p + 8]);
        uint16_t mtime = U16(&cd[p + 12]), mdate = U16(&cd[p + 14]);
        uint64_t csize = U32(&cd[p + 20]), usize = U32(&cd[p + 24]);
        uint16_t nlen = U16(&cd[p + 28]), xlen = U16(&cd[p + 30]), clen = U16(&cd[p + 32]);
        if (p + 46 + nlen + xlen + clen > cd.size()) break;
        const char* nm = (const char*)&cd[p + 46];
        // 이름: UTF-8 표시가 있거나 UTF-8로 읽히면 UTF-8, 아니면 한글 윈도 방식(CP949)
        bool utf8 = (flags & 0x800) || IsValidUtf8(nm, nlen);
        ZipEntry e;
        e.name = Widen(utf8 ? CP_UTF8 : 949, nm, nlen, false);
        for (auto& ch : e.name) if (ch == L'/') ch = L'\\';
        e.dir = !e.name.empty() && e.name.back() == L'\\';
        e.encrypted = (flags & 1) != 0;
        // ZIP64 크기
        const BYTE* x = &cd[p + 46 + nlen];
        for (size_t k = 0; k + 4 <= xlen;) {
            uint16_t id = U16(x + k), len = U16(x + k + 2);
            if (k + 4 + len > xlen) break;
            if (id == 0x0001) {
                size_t q = k + 4;
                if (usize == 0xFFFFFFFF && q + 8 <= k + 4 + len) { usize = U64(x + q); q += 8; }
                if (csize == 0xFFFFFFFF && q + 8 <= k + 4 + len) { csize = U64(x + q); q += 8; }
            }
            k += 4 + len;
        }
        e.size = usize;
        e.csize = csize;
        FILETIME lt{};
        if (DosDateTimeToFileTime(mdate, mtime, &lt)) LocalFileTimeToFileTime(&lt, &e.time);
        if (!e.dir) { r.zipTotal += usize; r.zipPacked += csize; }
        r.zip.push_back(std::move(e));
        p += 46 + nlen + xlen + clen;
        if (r.zip.size() >= 50000) { r.truncated = true; break; }
    }
    (void)count;
    return true;
}

void ReadFolderSummary(const std::wstring& path, bool showHidden, Loaded& r) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(util::LongPath(util::Join(path, L"*")).c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr,
                                FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e != ERROR_FILE_NOT_FOUND) r.error = util::ErrorText(e);
        return;
    }
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (!showHidden && (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN)) continue;
        bool dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        uint64_t s = util::ToU64(fd.nFileSizeHigh, fd.nFileSizeLow);
        if (dir) r.folderDirs++; else { r.folderFiles++; r.folderBytes += s; }
        if (r.folder.size() < 3000) r.folder.push_back({fd.cFileName, dir, s});
        if (r.folderDirs + r.folderFiles >= 200000) { r.truncated = true; break; }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(r.folder.begin(), r.folder.end(), [](const FolderItem& a, const FolderItem& b) {
        if (a.dir != b.dir) return a.dir;
        return StrCmpLogicalW(a.name.c_str(), b.name.c_str()) < 0;
    });
}

std::wstring Clock(double s) {
    if (s < 0 || !std::isfinite(s)) s = 0;
    long long t = (long long)s;
    wchar_t buf[32];
    if (t >= 3600) swprintf(buf, 32, L"%lld:%02lld:%02lld", t / 3600, (t / 60) % 60, t % 60);
    else swprintf(buf, 32, L"%lld:%02lld", t / 60, t % 60);
    return buf;
}

std::wstring Num(long long n) {
    std::wstring s = std::to_wstring(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, L",");
    return s;
}

}  // namespace

// ════════════════ LatestWorker ════════════════
LatestWorker::LatestWorker(bool mta) : st_(std::make_shared<State>()) {
    done_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE d = nullptr;
    DuplicateHandle(GetCurrentProcess(), done_, GetCurrentProcess(), &d, 0, FALSE, DUPLICATE_SAME_ACCESS);
    th_ = std::thread(&LatestWorker::Loop, st_, mta, d);
}

LatestWorker::~LatestWorker() {
    { std::lock_guard<std::mutex> g(st_->mu); st_->quit = true; st_->next = nullptr; }
    st_->cv.notify_all();
    // 일하는 중(느린 네트워크 파일 등)이면 기다리지 않고 놓아줌
    if (th_.joinable()) {
        if (!done_ || WaitForSingleObject(done_, 300) == WAIT_OBJECT_0) th_.join();
        else th_.detach();
    }
    if (done_) CloseHandle(done_);
}

void LatestWorker::Post(std::function<void()> job) {
    { std::lock_guard<std::mutex> g(st_->mu); st_->next = std::move(job); }
    st_->cv.notify_one();
}

void LatestWorker::Loop(std::shared_ptr<State> st, bool mta, HANDLE done) {
    CoInitializeEx(nullptr, (mta ? COINIT_MULTITHREADED : COINIT_APARTMENTTHREADED) | COINIT_DISABLE_OLE1DDE);
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lk(st->mu);
            st->cv.wait(lk, [&] { return st->quit || st->next; });
            if (st->quit) break;
            job = std::move(st->next);
            st->next = nullptr;
        }
        if (job) job();
    }
    CoUninitialize();
    if (done) { SetEvent(done); CloseHandle(done); }
}

// ════════════════ HandlerHost ════════════════
HandlerHost::HandlerHost() : st_(std::make_shared<State>()) {
    st_->evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    done_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE d = nullptr;
    DuplicateHandle(GetCurrentProcess(), done_, GetCurrentProcess(), &d, 0, FALSE, DUPLICATE_SAME_ACCESS);
    th_ = std::thread(&HandlerHost::Loop, st_, d);
}

HandlerHost::~HandlerHost() {
    { std::lock_guard<std::mutex> g(st_->mu); st_->quit = true; }
    SetEvent(st_->evt);
    if (th_.joinable()) {
        if (!done_ || WaitForSingleObject(done_, 1500) == WAIT_OBJECT_0) th_.join();
        else th_.detach();   // 처리기가 응답하지 않음 — 스레드가 상태를 함께 쥐고 있어 안전
    }
    if (done_) CloseHandle(done_);
}

void HandlerHost::Push(Cmd c) {
    { std::lock_guard<std::mutex> g(st_->mu); st_->q.push_back(std::move(c)); }
    SetEvent(st_->evt);
}

void HandlerHost::Load(uint64_t gen, const CLSID& clsid, const std::wstring& path, HWND parent, RECT rc, COLORREF bg, COLORREF fg, HWND notify) {
    Cmd c;
    c.op = 1; c.gen = gen; c.clsid = clsid; c.path = path; c.parent = parent; c.rc = rc; c.bg = bg; c.fg = fg; c.notify = notify;
    Push(std::move(c));
}
void HandlerHost::Resize(RECT rc) { Cmd c; c.op = 2; c.rc = rc; Push(std::move(c)); }
void HandlerHost::Unload() { Cmd c; c.op = 3; Push(std::move(c)); }
void HandlerHost::UnloadWait(DWORD ms) {
    HANDLE evt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE dup = nullptr;
    if (!evt || !DuplicateHandle(GetCurrentProcess(), evt, GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        if (evt) CloseHandle(evt);
        Unload();
        return;
    }
    Cmd c;
    c.op = 3;
    c.done = dup;
    Push(std::move(c));
    WaitForSingleObject(evt, ms);
    CloseHandle(evt);
}

void HandlerHost::Loop(std::shared_ptr<State> st, HANDLE done) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    Com<IPreviewHandler> ph;
    auto unload = [&]() { if (ph) { ph->Unload(); ph.Reset(); } };
    for (;;) {
        // 처리기가 이 스레드에 창을 만들 수 있으므로 메시지도 돌려 줌
        DWORD w = MsgWaitForMultipleObjects(1, &st->evt, FALSE, INFINITE, QS_ALLINPUT);
        if (w == WAIT_OBJECT_0 + 1) {
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
            continue;
        }
        std::deque<Cmd> cmds;
        bool quit;
        { std::lock_guard<std::mutex> g(st->mu); cmds.swap(st->q); quit = st->quit; }
        if (quit) {
            for (auto& c : cmds) if (c.done) { SetEvent(c.done); CloseHandle(c.done); }
            break;
        }
        // 빠르게 넘기면 여는 명령이 쌓임 → 마지막 것만
        int lastLoad = -1;
        for (int i = 0; i < (int)cmds.size(); ++i) if (cmds[i].op == 1) lastLoad = i;
        for (int i = 0; i < (int)cmds.size(); ++i) {
            Cmd& c = cmds[i];
            if (c.op == 1 && i != lastLoad) continue;
            if (c.op == 3) { unload(); if (c.done) { SetEvent(c.done); CloseHandle(c.done); } continue; }
            if (c.op == 2) { if (ph) ph->SetRect(&c.rc); continue; }
            unload();
            // 다른 프로세스(윈도 미리보기 대리 실행)에서 먼저 띄움 — 처리기가 죽어도 탐색기는 안전
            HRESULT hr = CoCreateInstance(c.clsid, nullptr, CLSCTX_LOCAL_SERVER, __uuidof(IPreviewHandler), ph.PutVoid());
            if (FAILED(hr)) hr = CoCreateInstance(c.clsid, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IPreviewHandler), ph.PutVoid());
            if (SUCCEEDED(hr)) {
                hr = E_NOINTERFACE;
                Com<IInitializeWithStream> is;
                Com<IInitializeWithItem> ii;
                Com<IInitializeWithFile> ifl;
                if (SUCCEEDED(ph->QueryInterface(__uuidof(IInitializeWithStream), is.PutVoid()))) {
                    Com<IStream> stm;
                    hr = SHCreateStreamOnFileEx(c.path.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, stm.Put());
                    if (SUCCEEDED(hr)) hr = is->Initialize(stm.Get(), STGM_READ);
                }
                if (FAILED(hr) && SUCCEEDED(ph->QueryInterface(__uuidof(IInitializeWithItem), ii.PutVoid()))) {
                    Com<IShellItem> item;
                    hr = SHCreateItemFromParsingName(c.path.c_str(), nullptr, __uuidof(IShellItem), item.PutVoid());
                    if (SUCCEEDED(hr)) hr = ii->Initialize(item.Get(), STGM_READ);
                }
                if (FAILED(hr) && SUCCEEDED(ph->QueryInterface(__uuidof(IInitializeWithFile), ifl.PutVoid())))
                    hr = ifl->Initialize(c.path.c_str(), STGM_READ);
            }
            if (SUCCEEDED(hr)) {
                Com<IPreviewHandlerVisuals> vis;
                if (SUCCEEDED(ph->QueryInterface(__uuidof(IPreviewHandlerVisuals), vis.PutVoid()))) {
                    vis->SetBackgroundColor(c.bg);
                    vis->SetTextColor(c.fg);
                }
                hr = ph->SetWindow(c.parent, &c.rc);
                if (SUCCEEDED(hr)) hr = ph->DoPreview();
            }
            if (FAILED(hr)) unload();
            PostMessageW(c.notify, WM_APP_QV_HANDLER, (WPARAM)c.gen, (LPARAM)hr);
        }
    }
    unload();
    CoUninitialize();
    if (done) { SetEvent(done); CloseHandle(done); }
}

// ════════════════ PdfEngine ════════════════
#if FE_HAS_PDF
class PdfEngine {
public:
    explicit PdfEngine(HWND notify) : st_(std::make_shared<State>()) {
        done_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE d = nullptr;
        DuplicateHandle(GetCurrentProcess(), done_, GetCurrentProcess(), &d, 0, FALSE, DUPLICATE_SAME_ACCESS);
        th_ = std::thread(&PdfEngine::Loop, st_, notify, d);
    }
    ~PdfEngine() {
        { std::lock_guard<std::mutex> g(st_->mu); st_->quit = true; }
        st_->cv.notify_all();
        if (th_.joinable()) {
            if (!done_ || WaitForSingleObject(done_, 800) == WAIT_OBJECT_0) th_.join();
            else th_.detach();
        }
        if (done_) CloseHandle(done_);
    }
    void Open(uint64_t gen, const std::wstring& path) {
        { std::lock_guard<std::mutex> g(st_->mu); st_->openGen = gen; st_->openPath = path; st_->openPending = true; st_->want.clear(); }
        st_->cv.notify_one();
    }
    // 열어 둔 문서를 닫음 (파일을 놓음). ms만큼 끝나기를 기다림
    void CloseDoc(DWORD ms) {
        HANDLE evt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE dup = nullptr;
        if (evt) DuplicateHandle(GetCurrentProcess(), evt, GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS);
        {
            std::lock_guard<std::mutex> g(st_->mu);
            st_->openGen = 0; st_->openPath.clear(); st_->openPending = true; st_->want.clear();
            if (st_->closed) CloseHandle(st_->closed);
            st_->closed = dup;
        }
        st_->cv.notify_one();
        if (evt) { if (ms) WaitForSingleObject(evt, ms); CloseHandle(evt); }
    }
    // 지금 보이는 쪽만 그림 (기다리던 요청은 바꿈)
    void Want(uint64_t gen, UINT width, const std::vector<int>& pages) {
        { std::lock_guard<std::mutex> g(st_->mu); st_->wantGen = gen; st_->wantW = width; st_->want.assign(pages.begin(), pages.end()); }
        st_->cv.notify_one();
    }

private:
    struct State {
        std::mutex mu;
        std::condition_variable cv;
        bool quit = false, openPending = false;
        uint64_t openGen = 0, wantGen = 0;
        std::wstring openPath;
        UINT wantW = 0;
        std::deque<int> want;
        HANDLE closed = nullptr;   // 닫기 끝 알림
    };
    static void Loop(std::shared_ptr<State> st, HWND notify, HANDLE done) {
        using namespace winrt::Windows::Data::Pdf;
        using namespace winrt::Windows::Storage;
        using namespace winrt::Windows::Storage::Streams;
        try { winrt::init_apartment(winrt::apartment_type::multi_threaded); } catch (...) {}
        Com<IWICImagingFactory> wic = NewWic();
        PdfDocument doc{nullptr};
        uint64_t docGen = 0;
        for (;;) {
            bool open = false;
            std::wstring path;
            uint64_t gen = 0;
            int page = -1;
            UINT width = 0;
            {
                std::unique_lock<std::mutex> lk(st->mu);
                st->cv.wait(lk, [&] { return st->quit || st->openPending || !st->want.empty(); });
                if (st->quit) break;
                if (st->openPending) { open = true; path = st->openPath; gen = st->openGen; st->openPending = false; }
                else { page = st->want.front(); st->want.pop_front(); gen = st->wantGen; width = st->wantW; }
            }
            if (open) {
                doc = nullptr;
                docGen = gen;
                if (path.empty()) {
                    // 닫기만
                    HANDLE c = nullptr;
                    { std::lock_guard<std::mutex> g(st->mu); c = st->closed; st->closed = nullptr; }
                    if (c) { SetEvent(c); CloseHandle(c); }
                    continue;
                }
                auto* m = new PdfMsg;
                m->gen = gen;
                try {
                    StorageFile file = StorageFile::GetFileFromPathAsync(winrt::hstring(path)).get();
                    doc = PdfDocument::LoadFromFileAsync(file).get();
                    m->pageCount = (int)doc.PageCount();
                    if (m->pageCount > 0) {
                        auto sz = doc.GetPage(0).Size();
                        m->pageW = sz.Width;
                        m->pageH = sz.Height;
                    }
                } catch (...) {
                    doc = nullptr;
                    m->error = L"PDF를 열지 못함 (암호가 걸렸거나 손상된 파일일 수 있음)";
                }
                if (!PostMessageW(notify, WM_APP_QV_PDF, 0, (LPARAM)m)) delete m;
                continue;
            }
            if (!doc || gen != docGen || page < 0 || page >= (int)doc.PageCount() || !wic) continue;
            try {
                PdfPage pg = doc.GetPage((uint32_t)page);
                auto sz = pg.Size();
                InMemoryRandomAccessStream ras;
                PdfPageRenderOptions opt;
                opt.DestinationWidth(width);
                pg.RenderToStreamAsync(ras, opt).get();
                ras.Seek(0);
                Com<IStream> stm;
                if (FAILED(CreateStreamOverRandomAccessStream(winrt::get_unknown(ras), __uuidof(IStream), stm.PutVoid()))) continue;
                Com<IWICBitmapDecoder> dec;
                Com<IWICBitmapFrameDecode> fr;
                if (FAILED(wic->CreateDecoderFromStream(stm.Get(), nullptr, WICDecodeMetadataCacheOnDemand, dec.Put())) ||
                    FAILED(dec->GetFrame(0, fr.Put())))
                    continue;
                auto* m = new PdfMsg;
                m->gen = gen;
                m->page = page;
                m->pageW = sz.Width;
                m->pageH = sz.Height;
                m->width = width;
                m->bitmap = ToPbgra(wic.Get(), fr.Get());
                if (!PostMessageW(notify, WM_APP_QV_PDF, 0, (LPARAM)m)) delete m;
            } catch (...) {
            }
        }
        doc = nullptr;
        wic.Reset();
        { std::lock_guard<std::mutex> g(st->mu); if (st->closed) { SetEvent(st->closed); CloseHandle(st->closed); st->closed = nullptr; } }
        try { winrt::uninit_apartment(); } catch (...) {}
        if (done) { SetEvent(done); CloseHandle(done); }
    }
    std::shared_ptr<State> st_;
    std::thread th_;
    HANDLE done_ = nullptr;
};
#else
// 이 컴파일러에는 윈도 내장 PDF 엔진 헤더가 없음 → PDF는 미리보기 처리기로
class PdfEngine {
public:
    explicit PdfEngine(HWND) {}
    void Open(uint64_t, const std::wstring&) {}
    void CloseDoc(DWORD) {}
    void Want(uint64_t, UINT, const std::vector<int>&) {}
};
#endif

// ════════════════ 자식 창 (처리기 자리·동영상 자리) ════════════════
namespace {

LRESULT CALLBACK HostProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(h, &rc);
        COLORREF c = (COLORREF)GetWindowLongPtrW(h, GWLP_USERDATA);
        HBRUSH b = CreateSolidBrush(c);
        FillRect((HDC)w, &rc, b);
        DeleteObject(b);
        return 1;
    }
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return DefWindowProcW(h, m, w, l);
}

LRESULT CALLBACK VideoProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        auto* p = reinterpret_cast<IMFPMediaPlayer*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (p) p->UpdateVideo();
        else FillRect(dc, &ps.rcPaint, (HBRUSH)GetStockObject(BLACK_BRUSH));
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_LBUTTONUP: PostMessageW(GetParent(h), WM_COMMAND, 0x5150, 0); return 0;  // 누르면 재생·일시 중지
    }
    return DefWindowProcW(h, m, w, l);
}

HWND MakeChild(HWND parent, const wchar_t* cls, WNDPROC proc) {
    WNDCLASSEXW wc{sizeof(wc)};
    if (!GetClassInfoExW(GetModuleHandleW(nullptr), cls, &wc)) {
        wc = {sizeof(wc)};
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        RegisterClassExW(&wc);
    }
    return CreateWindowExW(0, cls, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 10, 10, parent, nullptr,
                           GetModuleHandleW(nullptr), nullptr);
}

COLORREF Ref(UINT32 rgb) { return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF); }

}  // namespace

// ════════════════ QuickView ════════════════
QuickView::QuickView(QuickViewHost* host) : host_(host) {}

QuickView::~QuickView() {
    StopMedia();
    handler_.reset();
    pdf_.reset();
    worker_.reset();
    if (hwnd_) DestroyWindow(hwnd_);
}

void QuickView::OnThemeChanged() {
    if (!hwnd_) return;
    ApplyFrame(hwnd_);
    if (hostWnd_) { SetWindowLongPtrW(hostWnd_, GWLP_USERDATA, (LONG_PTR)Ref(C().bg)); InvalidateRect(hostWnd_, nullptr, TRUE); }
    if (player_) player_->SetBorderColor(Ref(C().bgSub));
    brush2_.Reset();
}

void QuickView::OnDeviceLost() {
    d2dBmp_.Reset();
#if FE_HAS_SVG
    svg_.Reset();
#endif
    brush2_.Reset();
    for (auto& [k, b] : pdfBmps_) b.d2d.Reset();
}

D2D1_RECT_F QuickView::ContentRect() const { return D2D1::RectF(0, HeaderH(), ClientW(), ClientH() - FooterH()); }
D2D1_RECT_F QuickView::BtnClose() const { float W = ClientW(); return D2D1::RectF(W - 10 - 36, 9, W - 10, 45); }
D2D1_RECT_F QuickView::BtnMenu() const { D2D1_RECT_F c = BtnClose(); return D2D1::RectF(c.left - 6 - 92, 11, c.left - 6, 43); }
D2D1_RECT_F QuickView::BtnOpen() const { D2D1_RECT_F m = BtnMenu(); return D2D1::RectF(m.left - 6 - 64, 11, m.left - 6, 43); }

RECT QuickView::ContentPx() const {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    rc.top = PxI(HeaderH());
    rc.bottom = std::max(rc.top, rc.bottom - PxI(FooterH()));
    return rc;
}

POINT QuickView::MenuAnchor() {
    D2D1_RECT_F m = BtnMenu();
    POINT pt{PxI(m.left), PxI(m.bottom + 4)};
    ClientToScreen(hwnd_, &pt);
    return pt;
}

void QuickView::Show(HWND owner, const std::wstring& path, bool isDir) {
    if (!hwnd_) {
        RECT orc{};
        GetWindowRect(owner, &orc);
        if (!CreateTop(L"미리보기", WS_POPUP | WS_THICKFRAME | WS_CLIPCHILDREN, WS_EX_NOACTIVATE, owner, orc.left, orc.top, 100, 100)) return;
        MARGINS mg{1, 1, 1, 1};
        DwmExtendFrameIntoClientArea(hwnd_, &mg);
        fTitle_ = Format(15.f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fSub_ = Format(12.f);
        fBtn_ = Format(13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fSmall_ = Format(12.f);
        fBig_ = Format(17.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, TitleFont());
        fBody_ = Format(13.5f, DWRITE_FONT_WEIGHT_NORMAL, nullptr, false, false);
        // 코드용 고정폭: D2Coding이 있으면 그것, 없으면 Consolas (한글은 윈도가 알아서 채움)
        const wchar_t* mono = L"Consolas";
        {
            Com<IDWriteFontCollection> sys;
            UINT32 idx = 0;
            BOOL has = FALSE;
            if (SUCCEEDED(DW()->GetSystemFontCollection(sys.Put(), FALSE)) && SUCCEEDED(sys->FindFamilyName(L"D2Coding", &idx, &has)) && has)
                mono = L"D2Coding";
        }
        fMono_ = Format(13.f, DWRITE_FONT_WEIGHT_NORMAL, mono, false, false);
        if (fMono_) fMono_->SetIncrementalTabStop(13.f * 0.55f * 4);
        hostWnd_ = MakeChild(hwnd_, L"FeatherQvHost", HostProc);
        SetWindowLongPtrW(hostWnd_, GWLP_USERDATA, (LONG_PTR)Ref(C().bg));
        worker_ = std::make_unique<LatestWorker>(false);
    }
    if (!IsOpen()) {
        RECT r = lastRect_;
        if (!haveRect_) {
            // 처음: 주 창 가운데, 주 창의 62% × 78% (작업 영역 안으로)
            RECT orc{};
            GetWindowRect(owner, &orc);
            MONITORINFO mi{sizeof(mi)};
            GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &mi);
            int ow = orc.right - orc.left, oh = orc.bottom - orc.top;
            int ww = mi.rcWork.right - mi.rcWork.left, wh = mi.rcWork.bottom - mi.rcWork.top;
            int w = std::min(std::max((int)(ow * 0.62), PxI(640)), ww);
            int h = std::min(std::max((int)(oh * 0.78), PxI(460)), wh);
            int x = orc.left + (ow - w) / 2, y = orc.top + (oh - h) / 2;
            x = std::clamp(x, (int)mi.rcWork.left, std::max((int)mi.rcWork.left, (int)mi.rcWork.right - w));
            y = std::clamp(y, (int)mi.rcWork.top, std::max((int)mi.rcWork.top, (int)mi.rcWork.bottom - h));
            r = {x, y, x + w, y + h};
        }
        SetWindowPos(hwnd_, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE | SWP_FRAMECHANGED);
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    } else if (util::PathEquals(path, path_)) {
        return;
    }
    Reset();
    path_ = path;
    ++gen_;
    // 머리글에 쓸 파일 정보 (빠른 것만)
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (GetFileAttributesExW(util::LongPath(path).c_str(), GetFileExInfoStandard, &d)) {
        fileSize_ = util::ToU64(d.nFileSizeHigh, d.nFileSizeLow);
        fileTime_ = d.ftLastWriteTime;
    }
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(path.c_str(), isDir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi), SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES))
        typeName_ = sfi.szTypeName;
    StartLoad(isDir);
    Invalidate();
}

void QuickView::Close(bool releaseFiles) {
    if (!hwnd_) return;
    if (IsOpen()) {
        GetWindowRect(hwnd_, &lastRect_);
        haveRect_ = true;
    }
    Reset(releaseFiles);
    path_.clear();
    ShowWindow(hwnd_, SW_HIDE);
    host_->QuickViewClosed();
}

void QuickView::Reset(bool releaseFiles) {
    StopMedia();   // 동영상은 바로 놓음
    if (handlerShown_) {
        if (handler_) { if (releaseFiles) handler_->UnloadWait(2000); else handler_->Unload(); }
        ShowWindow(hostWnd_, SW_HIDE);
        handlerShown_ = false;
    }
    if (pdf_) { if (kind_ == Kind::Pdf) pdf_->CloseDoc(releaseFiles ? 1500 : 0); else pdf_->Want(0, 0, {}); }
    d2dBmp_.Reset();
#if FE_HAS_SVG
    svg_.Reset();
#endif
    layout_.Reset();
    layoutW_ = layoutH_ = 0;
    data_.reset();
    pdfPages_ = 0;
    pdfAspects_.clear();
    pdfTops_.clear();
    pdfBmps_.clear();
    pdfError_.clear();
    pdfPageW_ = pdfTotalH_ = 0;
    pdfLastWant_.clear();
    pdfLastWidth_ = 0;
    scroll_ = 0;
    zoom_ = 0;
    pan_ = {0, 0};
    panning_ = false;
    kind_ = Kind::None;
    loading_ = false;
    handlerNote_.clear();
    fileSize_ = 0;
    fileTime_ = {};
    typeName_.clear();
    mono_ = false;
}

void QuickView::StartLoad(bool isDir) {
    std::wstring ext = ExtOf(path_);
    std::wstring path = path_;
    uint64_t gen = gen_;
    HWND notify = hwnd_;
    auto post = [notify](Loaded* r) { if (!PostMessageW(notify, WM_APP_QV_LOADED, (WPARAM)r->gen, (LPARAM)r)) delete r; };
    loading_ = true;
    if (isDir) {
        kind_ = Kind::Folder;
        bool hidden = Cfg().showHidden;   // 숨김 파일 보기 설정을 따름
        worker_->Post([=]() {
            auto* r = new Loaded;
            r->gen = gen; r->kind = Kind::Folder; r->path = path;
            ReadFolderSummary(path, hidden, *r);
            post(r);
        });
        return;
    }
    if (ext == L"pdf" && FE_HAS_PDF) {
        kind_ = Kind::Pdf;
        if (!pdf_) pdf_ = std::make_unique<PdfEngine>(hwnd_);
        pdf_->Open(gen_, path_);
        return;
    }
    if (IsImageExt(ext)) {
        kind_ = Kind::Image;
        UINT maxSide = 4096;
        worker_->Post([=]() {
            auto* r = new Loaded;
            r->gen = gen; r->path = path; r->kind = Kind::Image;
            Com<IWICImagingFactory> f = NewWic();
            if (f) r->bitmap = LoadImageOriented(f.Get(), path, maxSide, &r->imgW, &r->imgH);
            if (!r->bitmap) {
                // 이 PC에서 풀 수 없는 그림(코덱 없음·손상) → 썸네일과 정보
                r->kind = Kind::Info;
                r->error = L"이 그림 형식을 풀 수 없음 (윈도에 코덱이 없거나 손상된 파일)";
                if (f) r->bitmap = Thumbnail(f.Get(), path, 256);
            }
            post(r);
        });
        return;
    }
#if FE_HAS_SVG
    if (ext == L"svg") { kind_ = Kind::Svg; loading_ = false; return; }
#endif
    if (IsMediaExt(ext)) { kind_ = Kind::Media; loading_ = false; StartMedia(); return; }
    if (IsZipExt(ext)) {
        kind_ = Kind::Zip;
        worker_->Post([=]() {
            auto* r = new Loaded;
            r->gen = gen; r->path = path; r->kind = Kind::Zip;
            ReadZip(path, *r);
            post(r);
        });
        return;
    }
    bool known = IsTextExt(ext);
    CLSID clsid{};
    if (!known && PreviewHandlerFor(ext, clsid)) {
        kind_ = Kind::Handler;
        handlerClsid_ = clsid;
        ShowHandler();
        return;
    }
    // 글(아는 확장자), 또는 모르는 파일은 앞부분을 보고 글인지 판단
    kind_ = Kind::Text;
    mono_ = IsCodeExt(ext);
    worker_->Post([=]() {
        auto* r = new Loaded;
        r->gen = gen; r->path = path; r->kind = Kind::Text;
        std::string raw;
        uint64_t total = 0;
        const size_t cap = 1536 * 1024;
        if (!ReadHead(path, cap, raw, total)) {
            r->kind = Kind::Info;
            r->error = L"파일을 읽지 못함";
        } else if (!known && (LooksBinary(raw) || total > 8ull * 1024 * 1024)) {
            r->kind = Kind::Info;
            Com<IWICImagingFactory> f = NewWic();
            if (f) r->bitmap = Thumbnail(f.Get(), path, 256);
        } else {
            r->truncated = total > raw.size();
            r->text = DecodeText(std::move(raw), r->truncated, r->encoding);
            if (r->text.size() > 300000) { r->text.resize(300000); r->truncated = true; }
        }
        post(r);
    });
}

void QuickView::LoadInfo(const std::wstring& note) {
    kind_ = Kind::Info;
    loading_ = true;
    handlerNote_ = note;
    std::wstring path = path_;
    uint64_t gen = gen_;
    HWND notify = hwnd_;
    worker_->Post([=]() {
        auto* r = new Loaded;
        r->gen = gen; r->path = path; r->kind = Kind::Info;
        Com<IWICImagingFactory> f = NewWic();
        if (f) r->bitmap = Thumbnail(f.Get(), path, 256);
        if (!PostMessageW(notify, WM_APP_QV_LOADED, (WPARAM)gen, (LPARAM)r)) delete r;
    });
}

void QuickView::ShowHandler() {
    if (!handler_) handler_ = std::make_unique<HandlerHost>();
    RECT rc = ContentPx();
    SetWindowLongPtrW(hostWnd_, GWLP_USERDATA, (LONG_PTR)Ref(C().bg));
    MoveWindow(hostWnd_, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, TRUE);
    ShowWindow(hostWnd_, SW_SHOWNA);
    handlerShown_ = true;
    loading_ = true;
    RECT inner{0, 0, rc.right - rc.left, rc.bottom - rc.top};
    handler_->Load(gen_, handlerClsid_, path_, hostWnd_, inner, Ref(C().bg), Ref(C().text), hwnd_);
}

void QuickView::OnLoaded(Loaded* r) {
    if (r->gen != gen_) { delete r; return; }
    data_.reset(r);
    kind_ = r->kind;
    loading_ = false;
    d2dBmp_.Reset();
    layout_.Reset();
    if (kind_ == Kind::Info && handlerNote_.empty()) handlerNote_ = r->error;
    Invalidate();
}

int QuickView::TextLines() const {
    if (!data_) return 0;
    int n = 1;
    for (wchar_t c : data_->text) if (c == L'\n') ++n;
    return n;
}

// ── 머리글 ──
const wchar_t* QuickView::KindEmoji() const {
    switch (kind_) {
    case Kind::Image: case Kind::Svg: return L"1F5BC";
    case Kind::Text: return mono_ ? L"1F4C3" : L"1F4DD";
    case Kind::Pdf: return L"1F4D5";
    case Kind::Media: return IsAudioExt(ExtOf(path_)) ? L"1F3B5" : L"1F3AC";
    case Kind::Zip: return L"1F5DC";
    case Kind::Folder: return L"1F4C1";
    default: return L"1F4C4";
    }
}

std::wstring QuickView::Subtitle() const {
    std::wstring size = fileSize_ ? util::FormatSize(fileSize_) : L"";
    auto join = [](std::initializer_list<std::wstring> parts) {
        std::wstring s;
        for (auto& p : parts) if (!p.empty()) { if (!s.empty()) s += L" · "; s += p; }
        return s;
    };
    if (loading_ && kind_ != Kind::Handler) return L"불러오는 중…";
    switch (kind_) {
    case Kind::Image:
        if (!data_ || !data_->bitmap) return size;
        return join({std::to_wstring(data_->imgW) + L" × " + std::to_wstring(data_->imgH), size, util::Upper(ExtOf(path_)),
                     zoom_ > 0 ? std::to_wstring((int)std::lround(zoom_ * 100)) + L"%" : L""});
    case Kind::Svg: return join({L"SVG 그림", size});
    case Kind::Text:
        if (!data_) return size;
        return join({Num(TextLines()) + L"줄", data_->encoding, size, data_->truncated ? L"앞부분만 보여 줌" : L""});
    case Kind::Pdf: {
        if (!pdfError_.empty()) return join({L"PDF", size});
        int cur = 1;
        float view = ClientH() - HeaderH();
        for (int i = 0; i < (int)pdfTops_.size(); ++i) if (pdfTops_[i] <= scroll_ + view / 3) cur = i + 1;
        return join({L"PDF", pdfPages_ ? std::to_wstring(cur) + L" / " + std::to_wstring(pdfPages_) + L"쪽" : L"", size});
    }
    case Kind::Media: {
        double dur = 0;
        const_cast<QuickView*>(this)->MediaPos(&dur);
        return join({IsAudioExt(ExtOf(path_)) ? L"음악" : L"동영상", dur > 0 ? Clock(dur) : L"", size});
    }
    case Kind::Zip:
        if (!data_) return size;
        if (!data_->error.empty()) return join({L"압축 파일", size});
        {
            int files = 0;
            for (auto& e : data_->zip) if (!e.dir) ++files;
            return join({L"압축 파일 " + Num(files) + L"개", util::FormatSize(data_->zipTotal) + L" → " + util::FormatSize(data_->zipPacked)});
        }
    case Kind::Folder:
        if (!data_) return L"폴더";
        return join({L"폴더 " + Num(data_->folderDirs), L"파일 " + Num(data_->folderFiles), data_->folderFiles ? util::FormatSize(data_->folderBytes) : L""});
    case Kind::Handler: return join({typeName_, size, loading_ ? L"불러오는 중…" : L""});
    default: return join({typeName_, size, util::FormatTime(fileTime_)});
    }
}

// ── 그리기 ──
void QuickView::OnPaint(ID2D1DeviceContext*) {
    const auto& c = C();
    float W = ClientW();
    if (!brush2_) dc_->CreateSolidColorBrush(Col(c.text), brush2_.Put());
    // 머리글
    Fill(D2D1::RectF(0, 0, W, HeaderH()), c.bgBar);
    LineH(0, W, HeaderH() - 0.5f, c.line);
    Emoji(KindEmoji(), D2D1::RectF(16, 15, 40, 39));
    D2D1_RECT_F bo = BtnOpen(), bm = BtnMenu(), bc = BtnClose();
    std::wstring name = util::FileName(path_);
    Text(name, fTitle_.Get(), D2D1::RectF(52, 7, bo.left - 12, 30), c.text);
    Text(Subtitle(), fSub_.Get(), D2D1::RectF(52, 29, bo.left - 12, 48), c.text3);
    FillRound(bo, 9, hoverBtn_ == 0 ? c.accentHover : c.accent);
    Text(L"열기", fBtn_.Get(), bo, c.onAccent, DWRITE_TEXT_ALIGNMENT_CENTER);
    FillRound(bm, 9, hoverBtn_ == 1 ? c.hoverStrong : c.bg);
    StrokeRound(D2D1::RectF(bm.left + 0.5f, bm.top + 0.5f, bm.right - 0.5f, bm.bottom - 0.5f), 9, c.line, 1);
    Emoji(L"26A1", D2D1::RectF(bm.left + 10, bm.top + 7, bm.left + 28, bm.top + 25));
    Text(L"퀵메뉴", fBtn_.Get(), D2D1::RectF(bm.left + 32, bm.top, bm.right - 6, bm.bottom), c.text);
    if (hoverBtn_ == 2) FillRound(bc, 9, c.hoverStrong);
    Cross((bc.left + bc.right) / 2, (bc.top + bc.bottom) / 2, 11, c.text2, 1.4f);

    D2D1_RECT_F r = ContentRect();
    bool sub = kind_ == Kind::Image || kind_ == Kind::Svg || kind_ == Kind::Pdf || (kind_ == Kind::Media && !MediaHasVideo());
    Fill(r, sub ? c.bgSub : c.bg);
    if (loading_ && kind_ != Kind::Handler && kind_ != Kind::Pdf) {
        PaintMessage(r, L"23F3", L"불러오는 중…");
    } else {
        switch (kind_) {
        case Kind::Image: PaintImage(r); break;
        case Kind::Svg: PaintSvg(r); break;
        case Kind::Text: PaintText(r); break;
        case Kind::Pdf: PaintPdf(r); break;
        case Kind::Zip: PaintZip(r); break;
        case Kind::Folder: PaintFolder(r); break;
        case Kind::Media:
            if (!player_) PaintMessage(r, L"26A0", L"이 파일은 재생할 수 없음 (윈도에 코덱이 없을 수 있음)");
            else if (!MediaHasVideo()) {
                float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
                Emoji(L"1F3B5", D2D1::RectF(cx - 48, cy - 80, cx + 48, cy + 16));
                Text(util::StripExtension(name), fBig_.Get(), D2D1::RectF(r.left + 24, cy + 28, r.right - 24, cy + 56), c.text, DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            break;
        case Kind::Handler: break;   // 처리기 창이 덮음
        case Kind::Info: PaintInfo(r, handlerNote_); break;
        default: break;
        }
    }
    if (kind_ == Kind::Media) PaintMediaBar();
}

void QuickView::PaintMessage(const D2D1_RECT_F& r, const wchar_t* emoji, const std::wstring& msg) {
    float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    Emoji(emoji, D2D1::RectF(cx - 22, cy - 56, cx + 22, cy - 12), 0.9f);
    if (!fBody_) return;
    TextTop(msg, fBody_.Get(), D2D1::RectF(r.left + 32, cy, r.right - 32, cy + 60), C().text3, DWRITE_TEXT_ALIGNMENT_CENTER);
}

void QuickView::PaintImage(const D2D1_RECT_F& r) {
    if (!data_ || !data_->bitmap) return;
    if (!d2dBmp_) dc_->CreateBitmapFromWicBitmap(data_->bitmap.Get(), nullptr, d2dBmp_.Put());
    if (!d2dBmp_) return;
    float rw = r.right - r.left, rh = r.bottom - r.top;
    // 원본 1픽셀 = 화면 1픽셀 크기(DIP)
    float natW = data_->imgW / scale_, natH = data_->imgH / scale_;
    float fit = std::min({1.f, (rw - 32) / natW, (rh - 32) / natH});
    float z = zoom_ > 0 ? zoom_ : fit;
    float dw = natW * z, dh = natH * z;
    float x = r.left + (rw - dw) / 2 + pan_.x, y = r.top + (rh - dh) / 2 + pan_.y;
    dc_->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);
    // 많이 확대하면 픽셀이 또렷하게 보이도록
    float mag = z * (float)data_->imgW / std::max(1u, d2dBmp_->GetPixelSize().width);
    D2D1_INTERPOLATION_MODE mode = mag >= 3.f ? D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR : D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC;
    D2D1_RECT_F dst = D2D1::RectF(x, y, x + dw, y + dh);
    dc_->DrawBitmap(d2dBmp_.Get(), &dst, 1.f, mode, nullptr, nullptr);
    dc_->PopAxisAlignedClip();
}

void QuickView::PaintSvg(const D2D1_RECT_F& r) {
#if FE_HAS_SVG
    Com<ID2D1DeviceContext5> d5;
    if (FAILED(dc_->QueryInterface(__uuidof(ID2D1DeviceContext5), d5.PutVoid()))) return;
    float rw = r.right - r.left - 48, rh = r.bottom - r.top - 48;
    if (rw < 10 || rh < 10) return;
    if (!svg_) {
        Com<IStream> st;
        if (SUCCEEDED(SHCreateStreamOnFileEx(path_.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, st.Put())))
            d5->CreateSvgDocument(st.Get(), D2D1::SizeF(rw, rh), svg_.Put());
        if (!svg_) { PaintMessage(r, L"26A0", L"SVG를 그리지 못함"); return; }
    }
    svg_->SetViewportSize(D2D1::SizeF(rw, rh));
    D2D1_MATRIX_3X2_F old;
    dc_->GetTransform(&old);
    dc_->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);
    dc_->SetTransform(D2D1::Matrix3x2F::Translation(r.left + 24, r.top + 24) * *D2D1::Matrix3x2F::ReinterpretBaseType(&old));
    d5->DrawSvgDocument(svg_.Get());
    dc_->SetTransform(old);
    dc_->PopAxisAlignedClip();
#else
    (void)r;
#endif
}

void QuickView::PaintText(const D2D1_RECT_F& r) {
    if (!data_) return;
    const auto& c = C();
    if (data_->text.empty()) { PaintMessage(r, L"1F4C4", L"빈 파일"); return; }
    float pad = 22;
    float tw = std::max(50.f, r.right - r.left - pad * 2 - 8);
    IDWriteTextFormat* fmt = mono_ ? fMono_.Get() : fBody_.Get();
    if (!layout_ || std::fabs(layoutW_ - tw) > 0.5f) {
        layout_.Reset();
        DW()->CreateTextLayout(data_->text.c_str(), (UINT32)data_->text.size(), fmt, tw, 1e7f, layout_.Put());
        // 글꼴 형식은 한 줄 가운데 정렬이라, 긴 글은 위에서부터 놓이게 바꿈
        if (layout_) {
            layout_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            layout_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        }
        layoutW_ = tw;
        DWRITE_TEXT_METRICS m{};
        if (layout_ && SUCCEEDED(layout_->GetMetrics(&m))) layoutH_ = m.height;
        ClampScroll();
    }
    if (!layout_) return;
    brush2_->SetColor(Col(c.text));
    dc_->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);
    dc_->DrawTextLayout(D2D1::Point2F(r.left + pad, r.top + pad - scroll_), layout_.Get(), brush2_.Get(), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    dc_->PopAxisAlignedClip();
    // 스크롤 위치
    float view = r.bottom - r.top, total = layoutH_ + pad * 2;
    if (total > view) {
        float th = std::max(28.f, view * view / total);
        float ty = r.top + 4 + (view - 8 - th) * (scroll_ / (total - view));
        FillRound(D2D1::RectF(r.right - 7, ty, r.right - 3, ty + th), 2, c.text3, 0.45f);
    }
}

void QuickView::PdfLayout(float width) {
    pdfPageW_ = width;
    pdfTops_.resize(pdfPages_);
    float y = 0;
    for (int i = 0; i < pdfPages_; ++i) {
        pdfTops_[i] = y;
        float a = (i < (int)pdfAspects_.size() && pdfAspects_[i] > 0) ? pdfAspects_[i] : pdfAspect_;
        y += width * a + 16;
    }
    pdfTotalH_ = y + 16;
    ClampScroll();
}

void QuickView::PdfRequestVisible() {
    if (!pdf_ || !pdfPages_ || pdfPageW_ <= 0) return;
    float view = ClientH() - HeaderH() - FooterH();
    int first = -1, last = -1;
    for (int i = 0; i < pdfPages_; ++i) {
        float a = (i < (int)pdfAspects_.size() && pdfAspects_[i] > 0) ? pdfAspects_[i] : pdfAspect_;
        float top = 16 + pdfTops_[i], bot = top + pdfPageW_ * a;
        if (bot >= scroll_ && top <= scroll_ + view) { if (first < 0) first = i; last = i; }
    }
    if (first < 0) return;
    int from = std::max(0, first - 1), to = std::min(pdfPages_ - 1, last + 1);
    UINT width = (UINT)std::clamp(PxI(pdfPageW_), 64, 2400);
    std::vector<int> need;
    for (int i = first; i <= to; ++i) { auto it = pdfBmps_.find(i); if (it == pdfBmps_.end() || it->second.width != width) need.push_back(i); }
    if (from < first) { auto it = pdfBmps_.find(from); if (it == pdfBmps_.end() || it->second.width != width) need.push_back(from); }
    // 멀리 있는 쪽 그림은 내려놓음 (메모리)
    for (auto it = pdfBmps_.begin(); it != pdfBmps_.end();) {
        if (it->first < first - 4 || it->first > last + 4) it = pdfBmps_.erase(it); else ++it;
    }
    if (need == pdfLastWant_ && width == pdfLastWidth_) return;
    pdfLastWant_ = need;
    pdfLastWidth_ = width;
    pdf_->Want(gen_, width, need);
}

void QuickView::PaintPdf(const D2D1_RECT_F& r) {
    const auto& c = C();
    if (!pdfError_.empty()) { PaintMessage(r, L"26A0", pdfError_); return; }
    if (pdfPages_ == 0) { PaintMessage(r, L"23F3", L"PDF를 여는 중…"); return; }
    float rw = r.right - r.left;
    float pw = std::min(rw - 48, 980.f);
    if (pw < 40) return;
    if (std::fabs(pw - pdfPageW_) > 0.5f || (int)pdfTops_.size() != pdfPages_) PdfLayout(pw);
    float x = r.left + (rw - pw) / 2;
    float view = r.bottom - r.top;
    dc_->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);
    for (int i = 0; i < pdfPages_; ++i) {
        float a = (i < (int)pdfAspects_.size() && pdfAspects_[i] > 0) ? pdfAspects_[i] : pdfAspect_;
        float top = 16 + pdfTops_[i], h = pw * a;
        if (top + h < scroll_ || top > scroll_ + view) continue;
        float y = r.top + top - scroll_;
        D2D1_RECT_F pr = D2D1::RectF(x, y, x + pw, y + h);
        FillRound(D2D1::RectF(pr.left - 1, pr.top - 1, pr.right + 1, pr.bottom + 2), 3, c.line, 0.8f);
        Fill(pr, 0xFFFFFF);
        auto it = pdfBmps_.find(i);
        if (it != pdfBmps_.end() && it->second.wic) {
            if (!it->second.d2d) dc_->CreateBitmapFromWicBitmap(it->second.wic.Get(), nullptr, it->second.d2d.Put());
            if (it->second.d2d) dc_->DrawBitmap(it->second.d2d.Get(), &pr, 1.f, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, nullptr, nullptr);
        } else {
            Text(std::to_wstring(i + 1) + L"쪽", fSmall_.Get(), pr, 0x8B95A1, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
    dc_->PopAxisAlignedClip();
    float total = pdfTotalH_;
    if (total > view) {
        float th = std::max(28.f, view * view / total);
        float ty = r.top + 4 + (view - 8 - th) * (scroll_ / (total - view));
        FillRound(D2D1::RectF(r.right - 7, ty, r.right - 3, ty + th), 2, c.text3, 0.45f);
    }
    PdfRequestVisible();
}

void QuickView::PaintZip(const D2D1_RECT_F& r) {
    const auto& c = C();
    if (!data_) return;
    if (!data_->error.empty()) { PaintMessage(r, L"26A0", data_->error); return; }
    if (data_->zip.empty()) { PaintMessage(r, L"1F5DC", L"빈 압축 파일"); return; }
    const float rowH = 28;
    float W = r.right - r.left;
    float xDate = r.right - 132, xSize = xDate - 96;
    dc_->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);
    int first = std::max(0, (int)(scroll_ / rowH) - 1);
    for (int i = first; i < (int)data_->zip.size(); ++i) {
        float y = r.top + 10 + i * rowH - scroll_;
        if (y > r.bottom) break;
        const ZipEntry& e = data_->zip[i];
        // 폴더 깊이만큼 들여 씀
        int depth = 0;
        for (size_t k = 0; k + 1 < e.name.size(); ++k) if (e.name[k] == L'\\') ++depth;
        std::wstring shown = util::FileName(e.dir ? e.name.substr(0, e.name.size() - 1) : e.name);
        float x = r.left + 20 + std::min(depth, 8) * 18.f;
        Emoji(e.dir ? L"1F4C1" : L"1F4C4", D2D1::RectF(x, y + 5, x + 18, y + 23));
        Text(shown + (e.encrypted ? L"  🔒" : L""), fSmall_.Get(), D2D1::RectF(x + 26, y, xSize - 10, y + rowH), c.text);
        if (!e.dir) Text(util::FormatSize(e.size), fSmall_.Get(), D2D1::RectF(xSize, y, xDate - 14, y + rowH), c.text2, DWRITE_TEXT_ALIGNMENT_TRAILING);
        Text(util::FormatTime(e.time), fSmall_.Get(), D2D1::RectF(xDate, y, r.right - 14, y + rowH), c.text3);
    }
    dc_->PopAxisAlignedClip();
    (void)W;
}

void QuickView::PaintFolder(const D2D1_RECT_F& r) {
    const auto& c = C();
    if (!data_) return;
    if (!data_->error.empty()) { PaintMessage(r, L"1F6AB", L"폴더를 열 수 없음\n" + data_->error); return; }
    if (data_->folder.empty()) { PaintMessage(r, L"1F4C2", L"빈 폴더"); return; }
    const float rowH = 28;
    float xSize = r.right - 120;
    dc_->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);
    int first = std::max(0, (int)(scroll_ / rowH) - 1);
    for (int i = first; i < (int)data_->folder.size(); ++i) {
        float y = r.top + 10 + i * rowH - scroll_;
        if (y > r.bottom) break;
        const FolderItem& e = data_->folder[i];
        Emoji(e.dir ? L"1F4C1" : L"1F4C4", D2D1::RectF(r.left + 20, y + 5, r.left + 38, y + 23));
        Text(e.name, fSmall_.Get(), D2D1::RectF(r.left + 46, y, xSize - 10, y + rowH), c.text);
        if (!e.dir) Text(util::FormatSize(e.size), fSmall_.Get(), D2D1::RectF(xSize, y, r.right - 16, y + rowH), c.text2, DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
    dc_->PopAxisAlignedClip();
}

void QuickView::PaintInfo(const D2D1_RECT_F& r, const std::wstring& note) {
    const auto& c = C();
    float cx = (r.left + r.right) / 2;
    float top = r.top + std::max(24.f, (r.bottom - r.top - 380) / 2);
    float box = 200;
    if (data_ && data_->bitmap) {
        if (!d2dBmp_) dc_->CreateBitmapFromWicBitmap(data_->bitmap.Get(), nullptr, d2dBmp_.Put());
        if (d2dBmp_) {
            D2D1_SIZE_U px = d2dBmp_->GetPixelSize();
            float k = std::min(box / std::max(1u, px.width), box / std::max(1u, px.height));
            k = std::min(k, 1.5f);
            float w = px.width * k, h = px.height * k;
            D2D1_RECT_F dst = D2D1::RectF(cx - w / 2, top + (box - h) / 2, cx + w / 2, top + (box + h) / 2);
            dc_->DrawBitmap(d2dBmp_.Get(), &dst, 1.f, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC, nullptr, nullptr);
        }
    } else {
        Emoji(KindEmoji(), D2D1::RectF(cx - 48, top + 52, cx + 48, top + 148));
    }
    float y = top + box + 18;
    Text(util::FileName(path_), fBig_.Get(), D2D1::RectF(r.left + 32, y, r.right - 32, y + 28), c.text, DWRITE_TEXT_ALIGNMENT_CENTER);
    y += 34;
    std::wstring info = typeName_;
    if (fileSize_) info += (info.empty() ? L"" : L" · ") + util::FormatSize(fileSize_);
    if (fileTime_.dwHighDateTime || fileTime_.dwLowDateTime) info += L" · 수정 " + util::FormatTime(fileTime_);
    Text(info, fSmall_.Get(), D2D1::RectF(r.left + 32, y, r.right - 32, y + 20), c.text2, DWRITE_TEXT_ALIGNMENT_CENTER);
    y += 30;
    std::wstring n = note.empty() ? L"미리보기를 지원하지 않는 형식 — Enter 또는 [열기]로 기본 앱에서 열기" : note;
    TextTop(n, fBody_.Get(), D2D1::RectF(r.left + 40, y, r.right - 40, y + 60), c.text3, DWRITE_TEXT_ALIGNMENT_CENTER);
}

// ── 동영상·음악 (윈도 미디어 기능) ──
void QuickView::StartMedia() {
    StopMedia();
    static bool mfStarted = false;
    if (!mfStarted) { MFStartup(MF_VERSION, MFSTARTUP_LITE); mfStarted = true; }
    if (!video_) video_ = MakeChild(hwnd_, L"FeatherQvVideo", VideoProc);
    // 화면 크기를 먼저 맞춰 둠 (첫 장면이 바로 제자리에)
    RECT rc = ContentPx();
    MoveWindow(video_, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, FALSE);
    HRESULT hr = MFPCreateMediaPlayer(path_.c_str(), TRUE, 0, nullptr, video_, &player_);
    if (FAILED(hr) || !player_) {
        if (player_) { player_->Release(); player_ = nullptr; }
        LoadInfo(L"이 파일은 재생할 수 없음 (윈도에 코덱이 없을 수 있음) — [열기]로 다른 플레이어에서 열기");
        return;
    }
    SetWindowLongPtrW(video_, GWLP_USERDATA, (LONG_PTR)player_);
    player_->SetBorderColor(Ref(C().bgSub));
    SetTimer(hwnd_, 7, 250, nullptr);
    LayoutChildren();
}

void QuickView::StopMedia() {
    if (hwnd_) KillTimer(hwnd_, 7);
    if (video_) { SetWindowLongPtrW(video_, GWLP_USERDATA, 0); ShowWindow(video_, SW_HIDE); }
    if (player_) { player_->Shutdown(); player_->Release(); player_ = nullptr; }
}

bool QuickView::MediaHasVideo() {
    if (!player_) return false;
    Com<IMFPMediaItem> item;
    if (FAILED(player_->GetMediaItem(item.Put())) || !item) return false;
    BOOL has = FALSE, sel = FALSE;
    if (FAILED(item->HasVideo(&has, &sel))) return false;
    return has && sel;
}

double QuickView::MediaPos(double* dur) {
    if (dur) *dur = 0;
    if (!player_) return 0;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    double pos = 0;
    if (SUCCEEDED(player_->GetPosition(MFP_POSITIONTYPE_100NS, &pv)) && pv.vt == VT_I8) pos = pv.hVal.QuadPart / 1e7;
    PropVariantClear(&pv);
    if (dur) {
        PropVariantInit(&pv);
        if (SUCCEEDED(player_->GetDuration(MFP_POSITIONTYPE_100NS, &pv)) && pv.vt == VT_I8) *dur = pv.hVal.QuadPart / 1e7;
        PropVariantClear(&pv);
    }
    return pos;
}

void QuickView::MediaToggle() {
    if (!player_) return;
    MFP_MEDIAPLAYER_STATE s = MFP_MEDIAPLAYER_STATE_EMPTY;
    player_->GetState(&s);
    if (s == MFP_MEDIAPLAYER_STATE_PLAYING) player_->Pause();
    else player_->Play();
    Invalidate();
}

void QuickView::MediaSeek(float x) {
    if (!player_) return;
    double dur = 0;
    MediaPos(&dur);
    if (dur <= 0) return;
    float left = 190, right = ClientW() - 24;
    double frac = std::clamp((double)((x - left) / std::max(1.f, right - left)), 0.0, 1.0);
    PROPVARIANT pv;
    PropVariantInit(&pv);
    pv.vt = VT_I8;
    pv.hVal.QuadPart = (LONGLONG)(frac * dur * 1e7);
    player_->SetPosition(MFP_POSITIONTYPE_100NS, &pv);
    PropVariantClear(&pv);
    Invalidate();
}

void QuickView::PaintMediaBar() {
    const auto& c = C();
    float W = ClientW(), H = ClientH(), top = H - FooterH();
    Fill(D2D1::RectF(0, top, W, H), c.bgBar);
    LineH(0, W, top + 0.5f, c.line);
    if (!player_) return;
    MFP_MEDIAPLAYER_STATE s = MFP_MEDIAPLAYER_STATE_EMPTY;
    player_->GetState(&s);
    bool playing = s == MFP_MEDIAPLAYER_STATE_PLAYING;
    D2D1_RECT_F pb = D2D1::RectF(16, top + 9, 52, top + 45);
    FillRound(pb, 18, hoverBtn_ == 3 ? c.accentHover : c.accent);
    if (playing) {
        Fill(D2D1::RectF(pb.left + 12.5f, pb.top + 11, pb.left + 16, pb.bottom - 11), c.onAccent);
        Fill(D2D1::RectF(pb.left + 20, pb.top + 11, pb.left + 23.5f, pb.bottom - 11), c.onAccent);
    } else {
        // 재생 삼각형
        Com<ID2D1PathGeometry> g;
        if (SUCCEEDED(D2D()->CreatePathGeometry(g.Put()))) {
            Com<ID2D1GeometrySink> sk;
            if (SUCCEEDED(g->Open(sk.Put()))) {
                float cx = (pb.left + pb.right) / 2 + 1.5f, cy = (pb.top + pb.bottom) / 2;
                sk->BeginFigure(D2D1::Point2F(cx - 5, cy - 7), D2D1_FIGURE_BEGIN_FILLED);
                sk->AddLine(D2D1::Point2F(cx + 7, cy));
                sk->AddLine(D2D1::Point2F(cx - 5, cy + 7));
                sk->EndFigure(D2D1_FIGURE_END_CLOSED);
                sk->Close();
                brush2_->SetColor(Col(c.onAccent));
                dc_->FillGeometry(g.Get(), brush2_.Get());
            }
        }
    }
    double dur = 0, pos = MediaPos(&dur);
    Text(Clock(pos) + L" / " + Clock(dur), fSmall_.Get(), D2D1::RectF(64, top, 186, H), c.text2);
    float left = 190, right = W - 24, cy = top + 27;
    FillRound(D2D1::RectF(left, cy - 2, right, cy + 2), 2, c.line);
    float frac = dur > 0 ? (float)std::clamp(pos / dur, 0.0, 1.0) : 0.f;
    float kx = left + (right - left) * frac;
    FillRound(D2D1::RectF(left, cy - 2, kx, cy + 2), 2, c.accent);
    FillRound(D2D1::RectF(kx - 6, cy - 6, kx + 6, cy + 6), 6, hoverBtn_ == 4 ? c.accentHover : c.accent);
}

// ── 배치·스크롤 ──
void QuickView::LayoutChildren() {
    if (!hwnd_) return;
    RECT rc = ContentPx();
    if (handlerShown_ && hostWnd_) {
        MoveWindow(hostWnd_, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, TRUE);
        if (handler_) handler_->Resize(RECT{0, 0, rc.right - rc.left, rc.bottom - rc.top});
    }
    if (video_ && player_) {
        if (MediaHasVideo()) {
            MoveWindow(video_, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, TRUE);
            if (!IsWindowVisible(video_)) ShowWindow(video_, SW_SHOWNA);
            player_->UpdateVideo();
        } else if (IsWindowVisible(video_)) {
            ShowWindow(video_, SW_HIDE);
        }
    }
}

void QuickView::ClampScroll() {
    float view = ClientH() - HeaderH() - FooterH();
    float total = 0;
    if (kind_ == Kind::Text) total = layoutH_ + 44;
    else if (kind_ == Kind::Pdf) total = pdfTotalH_;
    else if (kind_ == Kind::Zip && data_) total = data_->zip.size() * 28.f + 20;
    else if (kind_ == Kind::Folder && data_) total = data_->folder.size() * 28.f + 20;
    scroll_ = std::clamp(scroll_, 0.f, std::max(0.f, total - view));
}

void QuickView::ScrollBy(float dy) {
    scroll_ += dy;
    ClampScroll();
    Invalidate();
}

LRESULT QuickView::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    auto in = [](const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; };
    switch (msg) {
    case WM_NCCALCSIZE: if (wp) return 0; break;
    case WM_NCACTIVATE: return DefWindowProcW(hwnd_, msg, wp, -1);
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_NCHITTEST: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd_, &p);
        RECT rc;
        GetClientRect(hwnd_, &rc);
        int b = PxI(6);
        bool L = p.x < b, R = p.x >= rc.right - b, T = p.y < b, B = p.y >= rc.bottom - b;
        if (T && L) return HTTOPLEFT;
        if (T && R) return HTTOPRIGHT;
        if (B && L) return HTBOTTOMLEFT;
        if (B && R) return HTBOTTOMRIGHT;
        if (L) return HTLEFT;
        if (R) return HTRIGHT;
        if (T) return HTTOP;
        if (B) return HTBOTTOM;
        float x = Dip(p.x), y = Dip(p.y);
        if (y < HeaderH() && !in(BtnOpen(), x, y) && !in(BtnMenu(), x, y) && !in(BtnClose(), x, y)) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_DPICHANGED: {
        RECT* r = reinterpret_cast<RECT*>(lp);
        SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        break;
    }
    case WM_SIZE:
        D2DWindow::OnMessage(msg, wp, lp);
        LayoutChildren();
        ClampScroll();
        return 0;
    case WM_MOUSEMOVE: {
        float x = Dip(GET_X_LPARAM(lp)), y = Dip(GET_Y_LPARAM(lp));
        if (panning_) {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            pan_.x = panBase_.x + Dip(p.x - panStart_.x);
            pan_.y = panBase_.y + Dip(p.y - panStart_.y);
            Invalidate();
            return 0;
        }
        int h = in(BtnOpen(), x, y) ? 0 : in(BtnMenu(), x, y) ? 1 : in(BtnClose(), x, y) ? 2 : -1;
        if (kind_ == Kind::Media && y >= ClientH() - FooterH()) {
            if (x >= 16 && x < 52) h = 3;
            else if (x >= 182 && x < ClientW() - 16) h = 4;
        }
        if (h != hoverBtn_) { hoverBtn_ = h; Invalidate(); }
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&tme);
        if (kind_ == Kind::Image && zoom_ > 0) SetCursor(LoadCursor(nullptr, IDC_SIZEALL));
        return 0;
    }
    case WM_MOUSELEAVE: if (hoverBtn_ != -1) { hoverBtn_ = -1; Invalidate(); } return 0;
    case WM_LBUTTONDOWN: {
        float x = Dip(GET_X_LPARAM(lp)), y = Dip(GET_Y_LPARAM(lp));
        pressBtn_ = hoverBtn_;
        if (pressBtn_ == 4) { MediaSeek(x); SetCapture(hwnd_); return 0; }
        if (pressBtn_ < 0 && kind_ == Kind::Image && zoom_ > 0 && y >= HeaderH()) {
            panning_ = true;
            panStart_ = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            panBase_ = pan_;
            SetCapture(hwnd_);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        if (panning_) { panning_ = false; ReleaseCapture(); return 0; }
        if (pressBtn_ == 4) { ReleaseCapture(); pressBtn_ = -1; return 0; }
        int b = pressBtn_;
        pressBtn_ = -1;
        if (b < 0 || b != hoverBtn_) {
            // 음악: 화면을 누르면 재생·일시 중지
            if (b < 0 && kind_ == Kind::Media && !MediaHasVideo() && Dip(GET_Y_LPARAM(lp)) > HeaderH()) MediaToggle();
            return 0;
        }
        if (b == 0) host_->QuickViewOpen(path_);
        else if (b == 1) host_->QuickViewMenu(MenuAnchor());
        else if (b == 2) Close();
        else if (b == 3) MediaToggle();
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        // 그림: 맞춤 ↔ 원래 크기 (누른 곳을 가운데로)
        float x = Dip(GET_X_LPARAM(lp)), y = Dip(GET_Y_LPARAM(lp));
        if (kind_ == Kind::Image && y >= HeaderH() && data_ && data_->bitmap) {
            if (zoom_ > 0) { zoom_ = 0; pan_ = {0, 0}; }
            else {
                D2D1_RECT_F r = ContentRect();
                float rw = r.right - r.left, rh = r.bottom - r.top;
                float natW = data_->imgW / scale_, natH = data_->imgH / scale_;
                float fit = std::min({1.f, (rw - 32) / natW, (rh - 32) / natH});
                float cx = r.left + rw / 2, cy = r.top + rh / 2;
                zoom_ = 1.f;
                pan_.x = (x - cx) - (x - cx) * (zoom_ / fit);
                pan_.y = (y - cy) - (y - cy) * (zoom_ / fit);
            }
            Invalidate();
        }
        return 0;
    }
    case WM_CAPTURECHANGED: if ((HWND)lp != hwnd_) { panning_ = false; pressBtn_ = -1; } return 0;
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (kind_ == Kind::Image && data_ && data_->bitmap) {
            // 그림: 휠로 확대·축소 (마우스 자리를 기준으로)
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd_, &p);
            D2D1_RECT_F r = ContentRect();
            float rw = r.right - r.left, rh = r.bottom - r.top;
            float natW = data_->imgW / scale_, natH = data_->imgH / scale_;
            float fit = std::min({1.f, (rw - 32) / natW, (rh - 32) / natH});
            float z = zoom_ > 0 ? zoom_ : fit;
            float nz = std::clamp(z * (float)std::pow(1.2, delta / 120.0), 0.02f, 32.f);
            float cx = r.left + rw / 2, cy = r.top + rh / 2;
            float mx = Dip(p.x), my = Dip(p.y);
            float ox = mx - cx - pan_.x, oy = my - cy - pan_.y;
            pan_.x = mx - cx - ox * (nz / z);
            pan_.y = my - cy - oy * (nz / z);
            zoom_ = nz;
            if (std::fabs(nz - fit) < 0.01f) { zoom_ = 0; pan_ = {0, 0}; }
            Invalidate();
            return 0;
        }
        ScrollBy(-delta / 120.f * 90.f);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == 0x5150) { MediaToggle(); return 0; }
        break;
    case WM_TIMER:
        if (wp == 7) {
            // 동영상 화면이 생기거나 없어졌을 때만 자리 다시 잡기
            if (video_ && MediaHasVideo() != (IsWindowVisible(video_) != FALSE)) LayoutChildren();
            if (kind_ == Kind::Media) {
                // 머리글(길이)과 재생 막대만 다시 그림
                RECT rc;
                GetClientRect(hwnd_, &rc);
                RECT bar{0, rc.bottom - PxI(FooterH()), rc.right, rc.bottom};
                RECT head{0, 0, rc.right, PxI(HeaderH())};
                InvalidateRect(hwnd_, &bar, FALSE);
                InvalidateRect(hwnd_, &head, FALSE);
                if (!MediaHasVideo()) Invalidate();
            }
        }
        return 0;
    case WM_APP_QV_LOADED: OnLoaded(reinterpret_cast<Loaded*>(lp)); return 0;
    case WM_APP_QV_PDF: OnPdf(reinterpret_cast<PdfMsg*>(lp)); return 0;
    case WM_APP_QV_HANDLER:
        if ((uint64_t)wp == gen_ && kind_ == Kind::Handler) {
            if (FAILED((HRESULT)lp)) {
                handlerShown_ = false;
                ShowWindow(hostWnd_, SW_HIDE);
                LoadInfo(L"이 파일의 미리보기 프로그램이 내용을 보여 주지 못함 — [열기]로 기본 앱에서 열기");
            } else {
                loading_ = false;
            }
            Invalidate();
        }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE || wp == VK_SPACE) { Close(); return 0; }
        break;
    case WM_CLOSE: Close(); return 0;
    case WM_DESTROY:
        StopMedia();
        break;
    }
    return D2DWindow::OnMessage(msg, wp, lp);
}

void QuickView::OnPdf(PdfMsg* m) {
    std::unique_ptr<PdfMsg> g(m);
    if (m->gen != gen_ || kind_ != Kind::Pdf) return;
    if (m->page < 0) {
        loading_ = false;
        pdfError_ = m->error;
        pdfPages_ = m->pageCount;
        if (m->pageW > 0 && m->pageH > 0) pdfAspect_ = m->pageH / m->pageW;
        pdfAspects_.assign(pdfPages_, 0.f);
        pdfPageW_ = 0;
        if (!pdfError_.empty()) {
            // 윈도 PDF 엔진이 못 열면 설치된 미리보기 처리기로
            CLSID clsid{};
            if (PreviewHandlerFor(L"pdf", clsid)) { kind_ = Kind::Handler; handlerClsid_ = clsid; ShowHandler(); }
        }
        Invalidate();
        return;
    }
    if (m->page >= pdfPages_) return;
    if (m->pageW > 0 && m->pageH > 0) {
        float a = m->pageH / m->pageW;
        if (std::fabs(pdfAspects_[m->page] - a) > 0.001f) { pdfAspects_[m->page] = a; pdfPageW_ = 0; }
    }
    PdfBmp& b = pdfBmps_[m->page];
    b.width = m->width;
    b.wic = m->bitmap;
    b.d2d.Reset();
    // 받은 쪽은 다음 요청에서 빠지도록
    pdfLastWant_.clear();
    Invalidate();
}

}  // namespace qv
