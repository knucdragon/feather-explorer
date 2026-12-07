#include "quickmenu.h"
#include "previewdata.h"
#include "util.h"
#include <wincodec.h>
#include <thread>

namespace qm {

namespace {
std::wstring Ext(const std::wstring& p) { return util::Lower(util::Extension(util::FileName(p))); }
bool In(const std::wstring& e, std::initializer_list<const wchar_t*> l) { for (auto x : l) if (e == x) return true; return false; }
bool Exists(const std::wstring& p) { return GetFileAttributesW(util::LongPath(p).c_str()) != INVALID_FILE_ATTRIBUTES; }

std::wstring TempIn(const std::wstring& dir) {
    // 탐색기 목록에 보이지 않는 임시 이름 (~fx????????.fxpart) 으로 쓴 뒤 확정
    static std::atomic<unsigned> counter{0};
    unsigned v = (unsigned)GetTickCount64() ^ (GetCurrentProcessId() << 16) ^ (counter.fetch_add(1) * 2654435761u);
    wchar_t buf[32];
    swprintf(buf, 32, L"~fx%08x.fxpart", v);
    return util::Join(dir, buf);
}
}  // namespace

bool IsImage(const std::wstring& p) {
    return In(Ext(p), {L"jpg", L"jpeg", L"jpe", L"jfif", L"png", L"bmp", L"gif", L"tif", L"tiff", L"webp", L"heic", L"heif", L"avif", L"jxr"});
}
bool IsPdf(const std::wstring& p) { return Ext(p) == L"pdf"; }
bool IsZip(const std::wstring& p) { return In(Ext(p), {L"zip", L"jar", L"whl"}); }
bool IsArchive(const std::wstring& p) {
    return IsZip(p) || In(Ext(p), {L"7z", L"rar", L"egg", L"alz", L"fz", L"tar", L"gz", L"tgz", L"bz2", L"tbz", L"xz", L"txz", L"zst", L"tzst", L"lzh",
                                   L"lha", L"cab", L"iso", L"arj", L"001"});
}

std::wstring FeatherZipExe() {
    // 1) 깃털집 설치 프로그램이 적어 둔 설치 폴더  2) 기본 설치 위치
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD cb = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\FeatherZip", L"InstallDir", RRF_RT_REG_SZ, nullptr, buf, &cb) == ERROR_SUCCESS && buf[0]) {
        std::wstring p = util::Join(buf, L"FeatherZip.exe");
        if (Exists(p)) return p;
    }
    PWSTR base = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_UserProgramFiles, 0, nullptr, &base)) && base) {
        std::wstring p = util::Join(util::Join(base, L"FeatherZip"), L"FeatherZip.exe");
        CoTaskMemFree(base);
        if (Exists(p)) return p;
    }
    return L"";
}

bool RunFeatherZip(HWND owner, const std::wstring& verb, const std::vector<std::wstring>& files) {
    std::wstring exe = FeatherZipExe();
    if (exe.empty() || files.empty()) return false;
    std::wstring args = L"/do " + verb;
    for (auto& f : files) {
        if (args.size() + f.size() > 30000) break;  // 명령줄 길이 한도
        args += L" \"" + f + L"\"";
    }
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_ASYNCOK | SEE_MASK_NOASYNC;
    sei.hwnd = owner;
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.c_str();
    std::wstring dir = util::Parent(files[0]);
    sei.lpDirectory = dir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    AllowSetForegroundWindow(ASFW_ANY);
    return ShellExecuteExW(&sei) != FALSE;
}

std::wstring FeatherPdfExe() {
    // 1) 깃털 PDF가 등록한 문서 종류의 실행 파일  2) 기본 설치 위치
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD n = MAX_PATH * 2;
    if (SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, L"FeatherPDF.Document", L"open", buf, &n)) && buf[0] && Exists(buf))
        return buf;
    for (const KNOWNFOLDERID* id : {&FOLDERID_UserProgramFiles, &FOLDERID_ProgramFiles}) {
        PWSTR base = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*id, 0, nullptr, &base)) && base) {
            std::wstring p = util::Join(util::Join(base, L"FeatherPDF"), L"FeatherPDF.exe");
            CoTaskMemFree(base);
            if (Exists(p)) return p;
        }
    }
    return L"";
}

bool RunFeatherPdf(HWND owner, const std::wstring& verb, const std::vector<std::wstring>& files) {
    std::wstring exe = FeatherPdfExe();
    if (exe.empty() || files.empty()) return false;
    std::wstring args = verb.empty() ? L"" : L"--" + verb;
    for (auto& f : files) { if (!args.empty()) args += L" "; args += L"\"" + f + L"\""; }
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_ASYNCOK | SEE_MASK_NOASYNC;
    sei.hwnd = owner;
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.c_str();
    std::wstring dir = util::Parent(files[0]);
    sei.lpDirectory = dir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    AllowSetForegroundWindow(ASFW_ANY);
    return ShellExecuteExW(&sei) != FALSE;
}

// ── 그림 작업 ──
namespace {

bool ImageSize(IWICImagingFactory* f, const std::wstring& path, UINT& w, UINT& h) {
    Com<IWICBitmapDecoder> dec;
    Com<IWICBitmapFrameDecode> fr;
    if (FAILED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, dec.Put())) ||
        FAILED(dec->GetFrame(0, fr.Put())))
        return false;
    return SUCCEEDED(fr->GetSize(&w, &h));
}

// JPG로 저장할 때 투명한 곳은 흰 바탕으로 (검게 나오지 않도록)
Com<IWICBitmap> OnWhite(IWICImagingFactory* f, IWICBitmap* pbgra) {
    UINT w = 0, h = 0;
    pbgra->GetSize(&w, &h);
    Com<IWICBitmap> out;
    if (FAILED(f->CreateBitmapFromSource(pbgra, WICBitmapCacheOnLoad, out.Put()))) return out;
    WICRect rc{0, 0, (INT)w, (INT)h};
    Com<IWICBitmapLock> lk;
    if (SUCCEEDED(out->Lock(&rc, WICBitmapLockWrite | WICBitmapLockRead, lk.Put()))) {
        UINT stride = 0, size = 0;
        BYTE* p = nullptr;
        lk->GetStride(&stride);
        if (SUCCEEDED(lk->GetDataPointer(&size, &p)) && p) {
            for (UINT y = 0; y < h; ++y) {
                BYTE* row = p + (size_t)y * stride;
                for (UINT x = 0; x < w; ++x) {
                    BYTE* px = row + x * 4;
                    BYTE a = px[3];
                    if (a == 255) continue;
                    // 미리 곱한 알파: 색 + (255 - 알파) = 흰 바탕 위에 얹은 색
                    px[0] = (BYTE)std::min(255, px[0] + 255 - a);
                    px[1] = (BYTE)std::min(255, px[1] + 255 - a);
                    px[2] = (BYTE)std::min(255, px[2] + 255 - a);
                    px[3] = 255;
                }
            }
        }
    }
    return out;
}

bool Save(IWICImagingFactory* f, IWICBitmap* src, const std::wstring& outPath, const std::wstring& ext, std::wstring& err) {
    GUID container = GUID_ContainerFormatJpeg;
    bool jpeg = true;
    if (ext == L"png") { container = GUID_ContainerFormatPng; jpeg = false; }
    else if (ext == L"bmp") { container = GUID_ContainerFormatBmp; jpeg = false; }
    else if (ext == L"tif" || ext == L"tiff") { container = GUID_ContainerFormatTiff; jpeg = false; }
    Com<IWICBitmap> use(src);
    if (src) src->AddRef();
    if (jpeg) use = OnWhite(f, src);
    if (!use) { err = L"그림을 준비하지 못함"; return false; }
    UINT w = 0, h = 0;
    use->GetSize(&w, &h);
    std::wstring tmp = TempIn(util::Parent(outPath));
    HRESULT hr;
    {
        Com<IWICStream> ws;
        Com<IWICBitmapEncoder> enc;
        Com<IWICBitmapFrameEncode> fr;
        Com<IPropertyBag2> props;
        hr = f->CreateStream(ws.Put());
        if (SUCCEEDED(hr)) hr = ws->InitializeFromFilename(tmp.c_str(), GENERIC_WRITE);
        if (SUCCEEDED(hr)) hr = f->CreateEncoder(container, nullptr, enc.Put());
        if (SUCCEEDED(hr)) hr = enc->Initialize(ws.Get(), WICBitmapEncoderNoCache);
        if (SUCCEEDED(hr)) hr = enc->CreateNewFrame(fr.Put(), props.Put());
        if (SUCCEEDED(hr) && jpeg && props) {
            PROPBAG2 opt{};
            opt.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
            VARIANT v;
            VariantInit(&v);
            v.vt = VT_R4;
            v.fltVal = 0.92f;
            props->Write(1, &opt, &v);
        }
        if (SUCCEEDED(hr)) hr = fr->Initialize(props.Get());
        if (SUCCEEDED(hr)) hr = fr->SetSize(w, h);
        WICPixelFormatGUID fmt = jpeg ? GUID_WICPixelFormat24bppBGR : GUID_WICPixelFormat32bppBGRA;
        if (SUCCEEDED(hr)) hr = fr->SetPixelFormat(&fmt);
        Com<IWICFormatConverter> conv;
        if (SUCCEEDED(hr)) hr = f->CreateFormatConverter(conv.Put());
        if (SUCCEEDED(hr)) hr = conv->Initialize(use.Get(), fmt, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
        if (SUCCEEDED(hr)) hr = fr->WriteSource(conv.Get(), nullptr);
        if (SUCCEEDED(hr)) hr = fr->Commit();
        if (SUCCEEDED(hr)) hr = enc->Commit();
    }
    if (FAILED(hr)) {
        DeleteFileW(tmp.c_str());
        err = L"저장하지 못함 — " + util::ErrorText(HRESULT_CODE(hr));
        return false;
    }
    // 같은 이름이 생겼으면 덮어쓰지 않음 (그사이 생긴 경우)
    if (!MoveFileExW(util::LongPath(tmp).c_str(), util::LongPath(outPath).c_str(), MOVEFILE_WRITE_THROUGH)) {
        DWORD e = GetLastError();
        DeleteFileW(util::LongPath(tmp).c_str());
        err = L"저장하지 못함 — " + util::ErrorText(e);
        return false;
    }
    return true;
}

}  // namespace

OpResult* RunImageOp(ImgOp op, const std::vector<std::wstring>& files) {
    auto* r = new OpResult;
    {
        Com<IWICImagingFactory> f;
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), f.PutVoid());
        for (auto& src : files) {
            if (!f) { r->failures.push_back({src, L"그림 기능을 불러오지 못함"}); continue; }
            std::wstring ext = Ext(src);
            UINT w = 0, h = 0;
            if (!ImageSize(f.Get(), src, w, h)) { r->failures.push_back({src, L"그림을 열지 못함"}); continue; }
            UINT maxSide = 0;
            std::wstring suffix, outExt = In(ext, {L"jpg", L"jpeg", L"png", L"bmp", L"tif", L"tiff"}) ? ext : L"jpg";
            switch (op) {
            case ImgOp::Shrink1920:
                if (std::max(w, h) <= 1920) { r->skipped++; continue; }   // 이미 작음
                maxSide = 1920; suffix = L"_1920px"; break;
            case ImgOp::Half: maxSide = std::max(1u, std::max(w, h) / 2); suffix = L"_절반"; break;
            case ImgOp::ToJpg: outExt = L"jpg"; if (ext == L"jpg" || ext == L"jpeg") suffix = L"_변환"; break;
            case ImgOp::ToPng: outExt = L"png"; if (ext == L"png") suffix = L"_변환"; break;
            case ImgOp::RotateLeft: case ImgOp::RotateRight: suffix = L"_회전"; break;
            }
            Com<IWICBitmap> bmp = qv::LoadImageOriented(f.Get(), src, maxSide, nullptr, nullptr);
            if (!bmp) { r->failures.push_back({src, L"그림을 풀지 못함"}); continue; }
            if (op == ImgOp::RotateLeft || op == ImgOp::RotateRight) {
                Com<IWICBitmapFlipRotator> fr;
                Com<IWICBitmap> rot;
                if (SUCCEEDED(f->CreateBitmapFlipRotator(fr.Put())) &&
                    SUCCEEDED(fr->Initialize(bmp.Get(), op == ImgOp::RotateLeft ? WICBitmapTransformRotate270 : WICBitmapTransformRotate90)) &&
                    SUCCEEDED(f->CreateBitmapFromSource(fr.Get(), WICBitmapCacheOnLoad, rot.Put())))
                    bmp = rot;
            }
            std::wstring dir = util::Parent(src);
            std::wstring name = util::StripExtension(util::FileName(src)) + suffix + L"." + outExt;
            if (Exists(util::Join(dir, name))) name = util::UniqueName(dir, name, false);
            std::wstring out = util::Join(dir, name), err;
            if (Save(f.Get(), bmp.Get(), out, outExt, err)) r->created.push_back({src, out});
            else r->failures.push_back({src, err});
        }
    }
    const wchar_t* what = op == ImgOp::Shrink1920 || op == ImgOp::Half ? L"크기를 줄인" : op == ImgOp::ToJpg ? L"JPG로 바꾼"
                        : op == ImgOp::ToPng ? L"PNG로 바꾼" : L"돌린";
    r->done = std::wstring(what) + L" 그림 " + std::to_wstring(r->created.size()) + L"개를 새로 만듦 (원본은 그대로)";
    if (r->skipped) r->done += L" · 이미 작은 " + std::to_wstring(r->skipped) + L"개는 건너뜀";
    return r;
}

void StartImageOp(HWND notify, ImgOp op, std::vector<std::wstring> files) {
    std::thread([notify, op, files]() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        OpResult* r = RunImageOp(op, files);
        CoUninitialize();
        if (!PostMessageW(notify, WM_APP_QM_DONE, 0, (LPARAM)r)) delete r;
    }).detach();
}

// ── 압축 풀기 (윈도 압축 폴더 기능, 같은 이름은 덮어쓰지 않고 이름을 바꿈) ──
void StartUnzip(HWND notify, std::vector<std::wstring> zips, bool intoFolder) {
    std::thread([notify, zips, intoFolder]() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        auto* r = new OpResult;
        int ok = 0;
        for (auto& zip : zips) {
            std::wstring dir = util::Parent(zip), dest = dir;
            bool made = false;
            if (intoFolder) {
                std::wstring name = util::StripExtension(util::FileName(zip));
                if (Exists(util::Join(dir, name))) name = util::UniqueName(dir, name, true);
                dest = util::Join(dir, name);
                if (!CreateDirectoryW(util::LongPath(dest).c_str(), nullptr)) {
                    r->failures.push_back({zip, L"풀 폴더를 만들지 못함 — " + util::ErrorText(GetLastError())});
                    continue;
                }
                made = true;
            }
            HRESULT hr;
            Com<IShellItem> zipItem, destItem;
            Com<IEnumShellItems> items;
            Com<IFileOperation> fo;
            hr = SHCreateItemFromParsingName(zip.c_str(), nullptr, __uuidof(IShellItem), zipItem.PutVoid());
            if (SUCCEEDED(hr)) hr = zipItem->BindToHandler(nullptr, BHID_EnumItems, __uuidof(IEnumShellItems), items.PutVoid());
            if (SUCCEEDED(hr)) hr = SHCreateItemFromParsingName(dest.c_str(), nullptr, __uuidof(IShellItem), destItem.PutVoid());
            if (SUCCEEDED(hr)) hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, __uuidof(IFileOperation), fo.PutVoid());
            if (SUCCEEDED(hr)) {
                fo->SetOwnerWindow(notify);
                fo->SetOperationFlags(FOF_NOCONFIRMMKDIR | FOF_RENAMEONCOLLISION | FOF_NOCONFIRMATION | FOF_NOERRORUI);
                hr = fo->CopyItems(items.Get(), destItem.Get());
            }
            if (SUCCEEDED(hr)) hr = fo->PerformOperations();
            BOOL aborted = FALSE;
            if (fo) fo->GetAnyOperationsAborted(&aborted);
            if (aborted) r->aborted = true;
            if (FAILED(hr)) {
                r->failures.push_back({zip, L"압축을 풀지 못함 — " + util::ErrorText(HRESULT_CODE(hr))});
                if (made) RemoveDirectoryW(util::LongPath(dest).c_str());   // 비어 있을 때만 지워짐
                continue;
            }
            ++ok;
            if (made) r->created.push_back({zip, dest});
        }
        r->done = std::to_wstring(ok) + L"개 압축 파일을 " + (intoFolder ? L"새 폴더에 풀었음" : L"여기에 풀었음");
        CoUninitialize();
        if (!PostMessageW(notify, WM_APP_QM_DONE, 0, (LPARAM)r)) delete r;
    }).detach();
}

} // namespace qm
