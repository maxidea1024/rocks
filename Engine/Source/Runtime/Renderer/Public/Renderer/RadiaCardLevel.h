#pragma once

#include <Base/Types.h>

// Radia surface cache의 카드 단계 배치다(Docs/Design/Renderer 37.5f절 1 — UE FLumenMipMapDesc).
namespace rocks::render {

// 물리 페이지는 atlas에서 차지하는 texel, 가상 페이지는 카드 평면을 나누는 texel이다. 차이가
// 이중선형 표본의 겹침이다.
inline constexpr uint32 RadiaPhysicalPageSize = 128;
inline constexpr uint32 RadiaVirtualPageSize = 127;
// 단계는 카드의 긴 축 해상도의 log2다. 0은 단계가 없다는 뜻이다.
inline constexpr uint32 RadiaMinCardLevel = 3;
inline constexpr uint32 RadiaMaxCardLevel = 11;
inline constexpr uint32 RadiaCardLevelCount = RadiaMaxCardLevel - RadiaMinCardLevel + 1;
// 이 단계까지는 페이지 하나를 나눠 쓴다.
inline constexpr uint32 RadiaSharedPageLevel = 7;
// 가장 작은 자리의 한 변(texel)이다.
inline constexpr uint32 RadiaMinAllocationSize = 8;

// 가로세로 비 때문에 축마다 낮추는 단계 수다.
struct RadiaCardLevelBias {
    uint32 x = 0;
    uint32 y = 0;

    bool operator==(const RadiaCardLevelBias&) const noexcept = default;
};

// 카드 단계 하나가 쓰는 페이지다.
struct RadiaCardLevel {
    // 낮춤을 적용한 축마다의 단계다.
    uint32 levelX = 0;
    uint32 levelY = 0;
    // 페이지 수와, 페이지 하나가 atlas에서 차지하는 texel이다.
    uint32 pagesX = 0;
    uint32 pagesY = 0;
    uint32 pageWidth = 0;
    uint32 pageHeight = 0;

    constexpr uint32 PageCount() const noexcept {
        return pagesX * pagesY;
    }

    // 페이지 하나를 다른 카드와 나눠 쓰는가다.
    constexpr bool SharesPage() const noexcept {
        return pageWidth < RadiaPhysicalPageSize || pageHeight < RadiaPhysicalPageSize;
    }

    bool operator==(const RadiaCardLevel&) const noexcept = default;
};

// 카드 평면([0, 1]²)의 상자다.
struct RadiaCardRect {
    float minX = 0.0f;
    float minY = 0.0f;
    float maxX = 0.0f;
    float maxY = 0.0f;

    bool operator==(const RadiaCardRect&) const noexcept = default;
};

// 카드 평면의 반 크기로 짧은 축의 낮춤을 정한다.
ROCKS_RENDERER_API RadiaCardLevelBias RadiaCardLevelBiasOf(float halfWidth,
                                                           float halfHeight) noexcept;

// level(RadiaMinCardLevel–RadiaMaxCardLevel)의 배치다.
//
// 사용 예:
//   const RadiaCardLevel level = RadiaCardLevelOf(9, RadiaCardLevelBiasOf(halfX, halfY));
//   for (uint32 page = 0; page < level.PageCount(); ++page) {
//       const RadiaCardRect uv = RadiaCardPageRect(level, page);
//   }
ROCKS_RENDERER_API RadiaCardLevel RadiaCardLevelOf(uint32 level, RadiaCardLevelBias bias) noexcept;

// 단계의 page번(x가 빠르다) 페이지가 덮는 카드 평면이다. 안쪽 가장자리는 반 texel 넓다.
ROCKS_RENDERER_API RadiaCardRect RadiaCardPageRect(const RadiaCardLevel& level,
                                                   uint32 page) noexcept;

} // namespace rocks::render
