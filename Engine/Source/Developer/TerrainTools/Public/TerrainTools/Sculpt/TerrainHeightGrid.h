#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 도구 식이 읽고 고치는 높이 사각형이다(Docs/Design/Terrain 8.9.2절). 값은 TerrainHeightCodec의 16
// bit 높이다. component의 경계를 모르므로 식은 이웃 정점을 그냥 읽는다.
//
// 사용 예:
//   TerrainHeightGrid grid;
//   (void)grid.Reset(IntRect{IntVec2(0, 0), IntVec2(64, 64)});
//   grid.At(3, 5) = 40000;
struct ROCKS_TERRAINTOOLS_API TerrainHeightGrid {
    // 정점 사각형이다(max는 들지 않는다).
    IntRect bounds;
    // 행 우선(y 바깥)이다.
    Array<uint16> heights{TerrainAllocator()};

    int32 Width() const noexcept {
        return bounds.max.x - bounds.min.x;
    }

    int32 Height() const noexcept {
        return bounds.max.y - bounds.min.y;
    }

    // bounds 안의 정점이어야 한다(계약).
    usize IndexOf(int32 x, int32 y) const noexcept {
        return static_cast<usize>(y - bounds.min.y) * static_cast<usize>(Width()) +
               static_cast<usize>(x - bounds.min.x);
    }

    uint16& At(int32 x, int32 y) noexcept {
        return heights[IndexOf(x, y)];
    }

    uint16 At(int32 x, int32 y) const noexcept {
        return heights[IndexOf(x, y)];
    }

    // rect를 margin만큼 넓힌 사각형이 모두 이 격자 안인지다.
    bool Covers(const IntRect& rect, int32 margin) const noexcept;

    // 사각형을 rect로 바꾸고 모두 높이 0(TerrainHeightCodec::DefaultHeight)으로 채운다. 오류: 빈
    // rect는 InvalidArgument, 할당 실패(비어 있게 된다).
    Result<void> Reset(const IntRect& rect) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
