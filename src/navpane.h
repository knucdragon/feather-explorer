// 탐색 창 (탐색기형 배치의 왼쪽): 자주 쓰는 폴더 → 즐겨찾기 → 내 PC와 드라이브
// 윈도 탐색기의 왼쪽 창과 같은 자리·같은 아이콘이라 처음 쓰는 사람도 바로 알아봄. 직접 그려 가볍게 유지
#pragma once
#include "gfx.h"
#include "model.h"
#include "shell.h"
#include <map>

class NavHost {
public:
    virtual ~NavHost() = default;
    virtual void NavOpen(const std::wstring& path, int how) = 0;   // 0 지금 창, 1 새 탭, 2 반대편 창
    virtual std::wstring NavCurrentPath() = 0;
    virtual void NavDrop(const std::vector<std::wstring>& files, const std::wstring& target, DWORD effect) = 0;
    virtual void NavMenu(const std::wstring& path, bool favorite, POINT screenPt) = 0;
    virtual void NavResized() = 0;                                  // 너비를 끌어 바꿈 (설정 navW)
};

class NavPane : public gfx::D2DWindow {
public:
    explicit NavPane(NavHost* h) : host_(h) {}
    ~NavPane() override;
    bool Create(HWND parent);
    void Reload();   // 즐겨찾기·드라이브가 바뀌면 다시 읽음 (작업 스레드 — 응답 없는 드라이브에도 멈추지 않음)

protected:
    void OnPaint(ID2D1DeviceContext*) override;
    LRESULT OnMessage(UINT, WPARAM, LPARAM) override;
    void OnDeviceLost() override { bmps_.clear(); }
    void OnLookChanged() override { f_ = gfx::Format(13.f); }

private:
    enum Kind { kPlace, kFavorite, kPC, kDrive };
    struct Item {
        std::wstring name, path;
        Kind kind = kPlace;
        int icon = -1;
        float y = 0;
    };
    float RowH() const { return 30.f; }
    void LayoutRows();
    int HitItem(float x, float y) const;
    bool OnSizer(float x) const { return x >= ClientW() - 5; }
    ID2D1Bitmap* IconBitmap(int index);
    void ClampScroll();
    void OnLoaded(Listing* L);

    NavHost* host_;
    std::vector<Item> items_;
    float contentH_ = 0, scroll_ = 0;
    uint64_t gen_ = 0;
    shell::IconLoader icons_;
    std::map<int, Com<ID2D1Bitmap>> bmps_;
    Com<IDWriteTextFormat> f_;
    int hover_ = -1, press_ = -1, dropHi_ = -1;
    bool sizing_ = false, hoverSizer_ = false;
    float sizeStartX_ = 0;
    int sizeStartW_ = 0;
    shell::DropTarget* drop_ = nullptr;
    int pcIcon_ = -1;
};
