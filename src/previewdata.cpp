#include "previewdata.h"
#include "util.h"
#include <propvarutil.h>

namespace qv {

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

namespace {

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
// ── 글 읽기 (BOM, UTF-8, 아니면 한글 CP949) ──
std::wstring Widen(UINT cp, const char* p, size_t n, bool strict) {
    if (!n) return L"";
    int k = MultiByteToWideChar(cp, strict ? MB_ERR_INVALID_CHARS : 0, p, (int)n, nullptr, 0);
    if (k <= 0) return L"";
    std::wstring w(k, L'\0');
    MultiByteToWideChar(cp, strict ? MB_ERR_INVALID_CHARS : 0, p, (int)n, w.data(), k);
    return w;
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

}  // namespace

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

bool ReadZip(const std::wstring& path, ZipList& r) {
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
        if (!e.dir) { r.total += usize; r.packed += csize; }
        r.entries.push_back(std::move(e));
        p += 46 + nlen + xlen + clen;
        if (r.entries.size() >= 50000) { r.truncated = true; break; }
    }
    (void)count;
    return true;
}


} // namespace qv
