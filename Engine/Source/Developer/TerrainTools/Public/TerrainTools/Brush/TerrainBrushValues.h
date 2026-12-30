#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainSelection;

// 붓이 정점마다 얼마나 듣는지다(Docs/Design/Terrain 8.9.2절 — UE FLandscapeBrushData). 도구 식이
// 이 값만큼 높이를 바꾼다.
//
// 사용 예:
//   TerrainBrushValues brush;
//   if (auto made = circle.Evaluate(positions, extent, brush); made && !brush.IsEmpty()) {
//       TerrainSculpt::Erase(brush, strength, heights);
//   }
struct ROCKS_TERRAINTOOLS_API TerrainBrushValues {
    // 정점 사각형이다(max는 들지 않는다).
    IntRect bounds;
    // 0–1이고 행 우선(y 바깥)이다.
    Array<float> values{TerrainAllocator()};

    bool IsEmpty() const noexcept {
        return values.IsEmpty();
    }

    // bounds 안의 정점이어야 한다(계약).
    usize IndexOf(int32 x, int32 y) const noexcept {
        const usize width = static_cast<usize>(bounds.max.x - bounds.min.x);
        return static_cast<usize>(y - bounds.min.y) * width + static_cast<usize>(x - bounds.min.x);
    }

    float At(int32 x, int32 y) const noexcept {
        return values[IndexOf(x, y)];
    }

    // 사각형을 rect로 바꾸고 모두 0으로 채운다. 빈 rect면 비운다. 오류: 할당 실패(비어 있게 된다).
    Result<void> Reset(const IntRect& rect) noexcept;

    // 선택 영역의 mask를 곱한다. isInverted면 1 − mask를 곱한다(UE bUseNegativeMask). 영역에 값이
    // 하나도 없으면 그대로다. 오류: 할당 실패(값은 그대로다).
    Result<void> ApplyMask(const TerrainSelection& selection, bool isInverted) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
