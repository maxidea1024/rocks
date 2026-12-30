#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <TerrainTools/Brush/TerrainBrushValues.h>
#include <TerrainTools/Sculpt/TerrainHeightGrid.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::terrain_sculpt_math {

inline constexpr int32 SculptMaxHeight = 65535;

inline uint16 SculptClamp(int32 value) noexcept {
    return static_cast<uint16>(math::Clamp(value, 0, SculptMaxHeight));
}

// 실수 높이를 16 bit 범위로 자른다. 정수로 바꾸다 넘치지 않는다.
inline float SculptClampHeight(float value) noexcept {
    return math::Clamp(value, 0.0f, static_cast<float>(SculptMaxHeight));
}

// UE FMath::Lerp의 식이다(math::Lerp와 연산 순서가 다르다).
inline float SculptLerp(float from, float to, float amount) noexcept {
    return from + amount * (to - from);
}

// current를 target 쪽으로 옮긴다. 위에서 오면 버리고 아래에서 오면 올린다: 약한 세기로도 끝에
// 닿는다.
inline uint16 SculptPull(uint16 current, float target, float amount) noexcept {
    const float from = static_cast<float>(current);
    const float moved = SculptClampHeight(SculptLerp(from, target, amount));
    return static_cast<uint16>(from > target ? math::Floor(moved) : math::Ceil(moved));
}

// 붓 값이 0보다 큰 정점마다 change(x, y, 붓 값, 높이)를 부른다.
template <typename Change>
void SculptForEach(const TerrainBrushValues& brush, TerrainHeightGrid& grid,
                   Change&& change) noexcept {
    if (brush.IsEmpty()) {
        return;
    }

    for (int32 y = brush.bounds.min.y; y < brush.bounds.max.y; ++y) {
        const float* value = brush.values.Data() + brush.IndexOf(brush.bounds.min.x, y);
        uint16* height = grid.heights.Data() + grid.IndexOf(brush.bounds.min.x, y);
        for (int32 x = brush.bounds.min.x; x < brush.bounds.max.x; ++x, ++value, ++height) {
            if (*value > 0.0f) {
                change(x, y, *value, *height);
            }
        }
    }
}

} // namespace rocks::terrain_sculpt_math

#endif // ROCKS_WITH_EDITOR_DATA
