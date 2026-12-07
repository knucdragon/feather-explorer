// 미리보기에 쓰는 파일 읽기 (화면과 떨어져 있어 자동 시험 가능)
//  - 글: BOM·UTF-8·한글 CP949 판별
//  - ZIP: 풀지 않고 중앙 목록만 읽음 (UTF-8 표시·한글 윈도 이름 모두)
//  - 그림: 휴대폰 사진 EXIF 방향 바로잡기, 큰 그림은 줄여서
#pragma once
#include "common.h"
#include <wincodec.h>

namespace qv {

struct ZipEntry {
    std::wstring name;
    uint64_t size = 0, csize = 0;
    FILETIME time{};
    bool dir = false, encrypted = false;
};

struct ZipList {
    std::vector<ZipEntry> entries;
    uint64_t total = 0, packed = 0;   // 원래 크기 합, 압축된 크기 합
    bool truncated = false;
    std::wstring error;
};

// 앞부분만 읽기 (max 바이트까지). total = 파일 전체 크기
bool ReadHead(const std::wstring& path, size_t max, std::string& out, uint64_t& total);
// 글이 아닌(바이너리) 파일인지 — 앞 8KB에 0 바이트가 있으면
bool LooksBinary(const std::string& bytes);
// 글 바이트 → 유니코드. cut = 파일 앞부분만 읽었음(끝의 잘린 UTF-8 글자 무시). enc = 판별한 인코딩 이름
std::wstring DecodeText(std::string raw, bool cut, std::wstring& enc);
bool ReadZip(const std::wstring& path, ZipList& out);

Com<IWICImagingFactory> NewWic();
Com<IWICBitmap> ToPbgra(IWICImagingFactory* f, IWICBitmapSource* src);
// 그림 읽기: EXIF 방향을 바로잡고, 긴 쪽이 maxSide보다 크면 줄임(0이면 그대로)
Com<IWICBitmap> LoadImageOriented(IWICImagingFactory* f, const std::wstring& path, UINT maxSide, UINT* origW, UINT* origH);

} // namespace qv
