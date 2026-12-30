#pragma once

#include <Base/Types.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/RadiaCardLevel.h>

namespace rocks::render {

// atlas 안의 자리다(texel).
struct RadiaAtlasRect {
    uint32 x = 0;
    uint32 y = 0;
    uint32 width = 0;
    uint32 height = 0;

    bool operator==(const RadiaAtlasRect&) const noexcept = default;
};

// surface cache atlas의 자리를 준다(Docs/Design/Renderer 37.5f절 3.2 — UE
// FLumenSurfaceCacheAllocator). 물리 페이지 전체이거나, 페이지 하나를 같은 크기의 칸으로 나눈
// 자리다. 칸으로 나눈 페이지는 모든 칸을 놓으면 빈 페이지가 된다.
//
// 사용 예:
//   (void)atlas.Reset(32);                              // 한 변 32페이지
//   if (atlas.HasSpace(level, false)) {
//       for (...) { rect = atlas.Allocate(level.pageWidth, level.pageHeight); }
//   }
//   atlas.Free(rect);
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RadiaPageAllocator {
public:
    explicit RadiaPageAllocator(Allocator& allocator) noexcept
        : pages_(allocator), freeBits_(allocator) {
    }

    // 모두 놓고 한 변의 페이지 수를 바꾼다. 오류: 할당 실패(자리가 하나도 없는 상태가 된다).
    Result<void> Reset(uint32 pagesPerSide) noexcept;

    uint32 PagesPerSide() const noexcept {
        return pagesPerSide_;
    }

    uint32 FreePageCount() const noexcept {
        return freePages_;
    }

    // level의 페이지 모두(singlePage면 하나)를 줄 수 있는가다.
    bool HasSpace(const RadiaCardLevel& level, bool singlePage) const noexcept;

    // 자리를 준다. 한 변은 8–128인 2의 거듭제곱이고, HasSpace가 참이어야 한다.
    RadiaAtlasRect Allocate(uint32 width, uint32 height) noexcept;

    void Free(const RadiaAtlasRect& rect) noexcept;

private:
    static constexpr uint32 NoPage = NumericLimits<uint32>::Max();
    // 한 변의 크기 종류(8, 16, 32, 64, 128)다.
    static constexpr uint32 SizeCount = 5;
    static constexpr uint32 CellWords = 4;

    // 칸으로 나눈 페이지의 상태다. 빈 칸이 있으면 같은 크기의 목록에 든다.
    struct Page {
        uint64 cells[CellWords] = {};
        uint32 used = 0;
        uint32 previous = NoPage;
        uint32 next = NoPage;
    };

    static uint32 BinOf(uint32 width, uint32 height) noexcept;
    uint32 TakePage() noexcept;
    void ReleasePage(uint32 page) noexcept;
    void Link(uint32 bin, uint32 page) noexcept;
    void Unlink(uint32 bin, uint32 page) noexcept;

    Array<Page> pages_;
    // 빈 페이지의 bit이다.
    Array<uint64> freeBits_;
    uint32 bins_[SizeCount * SizeCount] = {};
    uint32 pagesPerSide_ = 0;
    uint32 freePages_ = 0;
    // 이보다 앞의 낱말에는 빈 페이지가 없다.
    uint32 firstFreeWord_ = 0;
};

} // namespace rocks::render
