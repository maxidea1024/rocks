#pragma once

// Sculpt 도구 시험의 공용 틀이다(Docs/Design/Terrain 8.9.2절): 정해진 난수 높이와 원형 붓 값.
// TerrainSculptTests와 TerrainSculptFlattenTests가 쓴다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>
#include <Platform/Fatal.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/Brush/TerrainBrushValues.h>
#include <TerrainTools/Brush/TerrainCircleBrush.h>
#include <TerrainTools/Sculpt/TerrainHeightGrid.h>

namespace rocks::test::terrain_sculpt {

// 음수 자리에서 시작하는 격자다. 붓은 그 안쪽에 있다.
inline constexpr int32 SculptGridMinX = -5;
inline constexpr int32 SculptGridMinY = 3;
inline constexpr int32 SculptGridWidth = 23;
inline constexpr int32 SculptGridHeight = 18;
inline constexpr float SculptBrushRadius = 7.0f;
inline constexpr float SculptBrushFalloff = 0.6f;
inline constexpr uint32 SculptRandomStep = 1664525u;
inline constexpr uint32 SculptRandomAdd = 1013904223u;
inline constexpr uint32 SculptRandomShift = 16;

inline void SculptMust(bool isReady) noexcept {
    if (!isReady) {
        platform::Fatal("Terrain sculpt test data could not be created");
    }
}

inline TerrainHeightGrid SculptEmptyGrid() noexcept {
    TerrainHeightGrid grid;
    SculptMust(grid.Reset(IntRect(IntVec2(SculptGridMinX, SculptGridMinY),
                                  IntVec2(SculptGridMinX + SculptGridWidth,
                                          SculptGridMinY + SculptGridHeight)))
                   .IsOk());
    return grid;
}

// low부터 spread개의 값 가운데 하나씩인 높이다.
inline TerrainHeightGrid SculptRandomGrid(uint32 seed, uint32 low, uint32 spread) noexcept {
    TerrainHeightGrid grid = SculptEmptyGrid();
    uint32 state = seed;
    for (uint16& height : grid.heights) {
        state = state * SculptRandomStep + SculptRandomAdd;
        height = static_cast<uint16>(low + (state >> SculptRandomShift) % spread);
    }

    return grid;
}

// 격자 가운데의 원형 붓이다. 가장자리에 0인 정점이 있고 격자보다 사방 한 정점 넘게 작다.
inline TerrainBrushValues SculptRoundBrush() noexcept {
    TerrainCircleBrush circle;
    circle.radius = SculptBrushRadius;
    circle.falloff = SculptBrushFalloff;
    circle.shape = TerrainBrushShape::Smooth;
    TerrainHeightGrid grid = SculptEmptyGrid();
    const TerrainBrushPosition positions[] = {{Vec2d(6.3, 11.6), false}};
    TerrainBrushValues brush;
    SculptMust(circle.Evaluate(positions, grid.bounds, brush).IsOk() && !brush.IsEmpty() &&
               grid.Covers(brush.bounds, 1));
    return brush;
}

// 붓 밖 정점의 값이다(붓 사각형 밖은 0).
inline float SculptBrushAt(const TerrainBrushValues& brush, int32 x, int32 y) noexcept {
    const bool isInside = x >= brush.bounds.min.x && x < brush.bounds.max.x &&
                          y >= brush.bounds.min.y && y < brush.bounds.max.y;
    return isInside ? brush.At(x, y) : 0.0f;
}

// 정점마다 actual이 expected(x, y, 붓 값, 앞 높이)와 tolerance 안에서 같은지다. 붓 값이 0인 정점은
// 앞 높이 그대로여야 한다.
template <class Expected>
bool SculptMatches(const TerrainBrushValues& brush, const TerrainHeightGrid& before,
                   const TerrainHeightGrid& actual, int32 tolerance, Expected&& expected) noexcept {
    for (int32 y = before.bounds.min.y; y < before.bounds.max.y; ++y) {
        for (int32 x = before.bounds.min.x; x < before.bounds.max.x; ++x) {
            const float value = SculptBrushAt(brush, x, y);
            const int32 current = before.At(x, y);
            const int32 wanted = value > 0.0f ? expected(x, y, value, current) : current;
            const int32 allowed = value > 0.0f ? tolerance : 0;
            const int32 difference = static_cast<int32>(actual.At(x, y)) - wanted;
            if (difference > allowed || difference < -allowed) {
                return false;
            }
        }
    }

    return true;
}

inline bool SculptSameGrid(const TerrainHeightGrid& left, const TerrainHeightGrid& right) noexcept {
    if (!(left.bounds == right.bounds) || left.heights.Size() != right.heights.Size()) {
        return false;
    }

    for (usize index = 0; index < left.heights.Size(); ++index) {
        if (left.heights[index] != right.heights[index]) {
            return false;
        }
    }

    return true;
}

inline TerrainHeightGrid SculptCopy(const TerrainHeightGrid& grid) noexcept {
    TerrainHeightGrid copy = SculptEmptyGrid();
    for (usize index = 0; index < grid.heights.Size(); ++index) {
        copy.heights[index] = grid.heights[index];
    }

    return copy;
}

} // namespace rocks::test::terrain_sculpt

#endif // ROCKS_WITH_EDITOR_DATA
