#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

// 칸을 페이지에 놓는다(Docs/Design/Font 16.6절). 정수 계산뿐이라 어디서나 결과가 같다.
namespace rocks::prebaked_font {

// FontCharacter::pageIndex가 uint8이다.
inline constexpr usize MaxPages = 256;

struct CellSize {
    int32 width = 0;
    int32 height = 0;
};

struct CellPlace {
    int32 page = 0;
    int32 x = 0;
    int32 y = 0;
};

struct PageLimits {
    // 4의 배수다.
    int32 width = 0;
    int32 maxHeight = 0;
    // 칸 사이와 페이지 가장자리에 비우는 화소다.
    int32 paddingX = 0;
    int32 paddingY = 0;
};

struct PageLayout {
    explicit PageLayout(Allocator& allocator) noexcept : places(allocator), pages(allocator) {
    }

    // 칸마다 하나다. 크기가 0인 칸은 (0, 0, 0)이고 자리를 쓰지 않는다.
    Array<CellPlace> places;
    Array<CellSize> pages;
};

// cells를 순서대로 왼쪽에서 오른쪽, 위에서 아래의 줄로 놓는다. 페이지의 높이는 쓴 만큼을 4의 배수로
// 올린 것이다. 오류: 칸이 페이지보다 큼 InvalidArgument(그 번호를 tooLarge에 둔다), MaxPages나 화소
// 합의 상한 MaxPagePixels를 넘음 CapacityExceeded, 할당 실패.
ROCKS_FONTTOOLS_API Result<void> LayOutPages(Span<const CellSize> cells, const PageLimits& limits,
                                             PageLayout& out, usize& tooLarge) noexcept;

} // namespace rocks::prebaked_font
