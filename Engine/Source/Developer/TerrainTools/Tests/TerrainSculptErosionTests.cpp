// 침식 식의 시험이다(Docs/Design/Terrain 8.9.5절 — 에디터 데이터 빌드): UE 식을 그대로 옮긴 참조와
// 비교, 높이 끝에서 자르기, 붓 바깥 한 정점, 무름, 비의 방식, 일찍 끝내기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Sculpt/TerrainErosionRule.h>
#include <TerrainTools/Sculpt/TerrainRainRule.h>
#include <TerrainTools/Sculpt/TerrainSculpt.h>
#include <TestSupport/Test.h>

#include "TerrainSculptTestSupport.h"

namespace rocks::test::terrain_sculpt::sculpt_erosion_tests_file {

namespace {

constexpr uint32 ErosionSeed = 11;
constexpr int32 ErosionForever = 2147483647;
constexpr int32 ErosionCenterX = 6;
constexpr int32 ErosionCenterY = 11;

// 정점 (ErosionCenterX, ErosionCenterY) 하나뿐인 붓이다.
TerrainBrushValues ErosionPointBrush(float value) noexcept {
    TerrainBrushValues brush;
    SculptMust(brush
                   .Reset(IntRect(IntVec2(ErosionCenterX, ErosionCenterY),
                                  IntVec2(ErosionCenterX + 1, ErosionCenterY + 1)))
                   .IsOk());
    brush.values[0] = value;
    return brush;
}

void ErosionFill(TerrainHeightGrid& grid, uint16 height) noexcept {
    for (uint16& value : grid.heights) {
        value = height;
    }
}

// UE FLandscapeToolStrokeErosion::Apply의 열 침식이다(높이만 —
// LandscapeEdModeErosionTools.cpp:150). 값이 0과 65535에 닿지 않는 입력에만 쓴다.
void ErosionReference(const TerrainBrushValues& brush, const TerrainErosionRule& rule,
                      Span<const float> softness, TerrainHeightGrid& grid) noexcept {
    const uint16 threshold = static_cast<uint16>(rule.threshold);
    for (int32 pass = 0; pass < rule.iterations; ++pass) {
        for (int32 y = brush.bounds.min.y; y < brush.bounds.max.y; ++y) {
            for (int32 x = brush.bounds.min.x; x < brush.bounds.max.x; ++x) {
                const float value = brush.At(x, y);
                const float soft = softness.IsEmpty() ? 1.0f : softness[brush.IndexOf(x, y)];
                if (!(value > 0.0f)) {
                    continue;
                }

                uint16& center = grid.At(x, y);
                uint16* sides[] = {&grid.At(x - 1, y), &grid.At(x + 1, y), &grid.At(x, y - 1),
                                   &grid.At(x, y + 1)};
                uint32 total = 0;
                uint16 steepest = threshold;
                for (const uint16* side : sides) {
                    if (center > *side) {
                        const uint16 slope = static_cast<uint16>(center - *side);
                        if (static_cast<float>(slope) * value > static_cast<float>(threshold)) {
                            total += slope;
                            steepest = math::Max(steepest, slope);
                        }
                    }
                }

                if (total == 0 || soft <= 0.0f) {
                    continue;
                }

                float lost = 0.0f;
                for (uint16* side : sides) {
                    if (center > *side) {
                        const uint16 slope = static_cast<uint16>(center - *side);
                        if (slope > threshold) {
                            const float share =
                                soft * rule.strength *
                                (static_cast<float>(slope) / static_cast<float>(total)) * value;
                            const float moved = static_cast<float>(steepest - threshold) * share;
                            *side = static_cast<uint16>(*side + static_cast<uint16>(moved));
                            lost += moved;
                        }
                    }
                }

                center = static_cast<uint16>(center - static_cast<uint16>(lost));
            }
        }
    }
}

// UE FLandscapeToolStrokeHydraErosion::Apply의 비와 흐름이다(같은 파일 :375). detail 필터는 없다.
void RainReference(const TerrainBrushValues& brush, const TerrainRainRule& rule,
                   TerrainHeightGrid& grid) noexcept {
    constexpr usize Neighbors = 8;
    Array<uint16> water(TerrainAllocator());
    Array<uint16> soil(TerrainAllocator());
    SculptMust(water.TryResize(grid.heights.Size()).IsOk() &&
               soil.TryResize(grid.heights.Size()).IsOk());
    for (int32 y = brush.bounds.min.y; y < brush.bounds.max.y; ++y) {
        for (int32 x = brush.bounds.min.x; x < brush.bounds.max.x; ++x) {
            if (brush.At(x, y) >= 1.0f) {
                float rain = TerrainSculpt::SampleNoise(x, y, rule.noiseScale) * rule.amount;
                rain += rule.mode == TerrainRainMode::Everywhere ? rule.amount : 0.0f;
                if (rain > 0.0f) {
                    water[grid.IndexOf(x, y)] = static_cast<uint16>(rain);
                }
            }
        }
    }

    const float dissolveRatio = 0.07f * rule.strength;
    const float capacity = 0.10f * rule.sedimentCapacity;
    for (int32 pass = 0; pass < rule.iterations; ++pass) {
        bool hasWater = false;
        for (int32 y = brush.bounds.min.y; y < brush.bounds.max.y; ++y) {
            for (int32 x = brush.bounds.min.x; x < brush.bounds.max.x; ++x) {
                const float value = brush.At(x, y);
                if (!(value > 0.0f)) {
                    continue;
                }

                const usize center = grid.IndexOf(x, y);
                const usize sides[Neighbors] = {
                    grid.IndexOf(x - 1, y),     grid.IndexOf(x + 1, y),
                    grid.IndexOf(x, y - 1),     grid.IndexOf(x, y + 1),
                    grid.IndexOf(x - 1, y - 1), grid.IndexOf(x + 1, y + 1),
                    grid.IndexOf(x + 1, y - 1), grid.IndexOf(x - 1, y + 1)};
                Array<uint16>& heights = grid.heights;
                const float dissolved = dissolveRatio * static_cast<float>(water[center]) * value;
                if (dissolved > 0.0f && static_cast<float>(heights[center]) >= dissolved) {
                    heights[center] =
                        static_cast<uint16>(heights[center] - static_cast<uint16>(dissolved));
                    soil[center] =
                        static_cast<uint16>(soil[center] + static_cast<uint16>(dissolved));
                }

                const uint32 surface = static_cast<uint32>(heights[center]) + water[center];
                uint32 drops[Neighbors] = {};
                uint32 totalDrop = 0;
                uint32 heightDrop = 0;
                uint32 lower = 0;
                float average = 0.0f;
                for (usize side = 0; side < Neighbors; ++side) {
                    const uint32 other =
                        static_cast<uint32>(heights[sides[side]]) + water[sides[side]];
                    if (surface > other) {
                        drops[side] = surface - other;
                        totalDrop += drops[side];
                        ++lower;
                        average += static_cast<float>(other);
                        if (heights[center] > heights[sides[side]]) {
                            heightDrop +=
                                static_cast<uint32>(heights[center] - heights[sides[side]]);
                        }
                    }
                }

                if (lower > 0) {
                    average /= static_cast<float>(lower);
                    if (heightDrop > 0) {
                        average *=
                            static_cast<float>(1.0 - 0.1 * static_cast<double>(rule.strength));
                    }

                    const uint32 gap = surface - static_cast<uint32>(average);
                    const uint32 moved = static_cast<uint32>(
                        static_cast<float>(math::Min(static_cast<uint32>(water[center]), gap)) *
                        value);
                    uint32 sentWater = 0;
                    uint32 sentSoil = 0;
                    for (usize side = 0; side < Neighbors; ++side) {
                        if (drops[side] > 0) {
                            const uint32 waterShare = static_cast<uint32>(
                                static_cast<float>(moved) * static_cast<float>(drops[side]) /
                                static_cast<float>(totalDrop));
                            const uint32 soilShare =
                                water[center] > 0
                                    ? static_cast<uint32>(static_cast<float>(soil[center]) *
                                                          static_cast<float>(waterShare) /
                                                          static_cast<float>(water[center]))
                                    : 0u;
                            water[sides[side]] =
                                static_cast<uint16>(water[sides[side]] + waterShare);
                            soil[sides[side]] = static_cast<uint16>(soil[sides[side]] + soilShare);
                            sentWater += waterShare;
                            sentSoil += soilShare;
                        }
                    }

                    water[center] = static_cast<uint16>(water[center] - sentWater);
                    soil[center] = static_cast<uint16>(soil[center] - sentSoil);
                }

                if (water[center] > 0) {
                    hasWater = true;
                    water[center] = static_cast<uint16>(static_cast<float>(water[center]) * 0.5f);
                    const float left = static_cast<float>(soil[center]) -
                                       capacity * static_cast<float>(water[center]);
                    if (left > 0.0f) {
                        soil[center] =
                            static_cast<uint16>(soil[center] - static_cast<uint16>(left));
                        heights[center] =
                            static_cast<uint16>(static_cast<float>(heights[center]) + left);
                    }
                }
            }
        }

        if (!hasWater) {
            break;
        }
    }
}

// 달라진 정점이 모두 붓 값이 0보다 큰 정점이거나 그 이웃인지다.
bool ErosionStaysNear(const TerrainBrushValues& brush, const TerrainHeightGrid& before,
                      const TerrainHeightGrid& after, bool allowsDiagonal) noexcept {
    for (int32 y = before.bounds.min.y; y < before.bounds.max.y; ++y) {
        for (int32 x = before.bounds.min.x; x < before.bounds.max.x; ++x) {
            if (before.At(x, y) == after.At(x, y)) {
                continue;
            }

            bool isNear = false;
            for (int32 offsetY = -1; offsetY <= 1; ++offsetY) {
                for (int32 offsetX = -1; offsetX <= 1; ++offsetX) {
                    const bool isSide = offsetX == 0 || offsetY == 0;
                    isNear = isNear || ((isSide || allowsDiagonal) &&
                                        SculptBrushAt(brush, x + offsetX, y + offsetY) > 0.0f);
                }
            }

            if (!isNear) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

// 손으로 계산한 정점 하나다. 낙차 1000이 셋, 문턱보다 완만한 50이 하나다.
TEST(Terrain_ErodeOneVertex) {
    TerrainHeightGrid before = SculptEmptyGrid();
    ErosionFill(before, 32000);
    before.At(ErosionCenterX, ErosionCenterY) = 33000;
    before.At(ErosionCenterX + 1, ErosionCenterY) = 32950;
    TerrainErosionRule rule;
    rule.strength = 0.5f;
    rule.threshold = 64;
    rule.iterations = 1;
    const TerrainBrushValues brush = ErosionPointBrush(1.0f);
    struct Case {
        float softness;
        uint16 center;
        uint16 side;
    };

    // 이웃마다 (1000 − 64)·0.5·무름 / 3이다.
    const Case cases[] = {
        {1.0f, 32532, 32156}, {0.5f, 32766, 32078}, {0.0f, 33000, 32000}, {-0.5f, 33000, 32000}};
    for (const Case& entry : cases) {
        TerrainHeightGrid eroded = SculptCopy(before);
        const float softness[] = {entry.softness};
        TerrainSculpt::Erode(brush, rule, softness, eroded);
        CHECK(eroded.At(ErosionCenterX, ErosionCenterY) == entry.center);
        CHECK(eroded.At(ErosionCenterX - 1, ErosionCenterY) == entry.side);
        CHECK(eroded.At(ErosionCenterX, ErosionCenterY - 1) == entry.side);
        CHECK(eroded.At(ErosionCenterX, ErosionCenterY + 1) == entry.side);
        CHECK(eroded.At(ErosionCenterX + 1, ErosionCenterY) == 32950);
        CHECK(eroded.At(ErosionCenterX + 1, ErosionCenterY + 1) == 32000);
    }

    // 붓 값을 곱한 낙차도 문턱을 넘어야 한다.
    TerrainHeightGrid weak = SculptCopy(before);
    TerrainSculpt::Erode(ErosionPointBrush(0.05f), rule, {}, weak);
    CHECK(SculptSameGrid(weak, before));
}

TEST(Terrain_ErodeMatchesReference) {
    const TerrainBrushValues brush = SculptRoundBrush();
    const TerrainHeightGrid before = SculptRandomGrid(ErosionSeed, 30000, 1500);
    Array<float> softness(TerrainAllocator());
    REQUIRE(softness.TryResize(brush.values.Size()));
    for (usize index = 0; index < softness.Size(); ++index) {
        softness[index] = 1.0f - static_cast<float>(index % 5) * 0.3f;
    }

    struct Case {
        float strength;
        int32 threshold;
        int32 iterations;
        bool hasSoftness;
    };

    const Case cases[] = {{0.3f, 64, 28, false}, {1.0f, 0, 5, false},   {1.0f, 256, 300, false},
                          {0.05f, 10, 40, true}, {0.7f, 130, 28, true}, {0.3f, 64, 1, false}};
    for (const Case& entry : cases) {
        TerrainErosionRule rule;
        rule.strength = entry.strength;
        rule.threshold = entry.threshold;
        rule.iterations = entry.iterations;
        const Span<const float> used = entry.hasSoftness ? softness.View() : Span<const float>{};
        TerrainHeightGrid expected = SculptCopy(before);
        ErosionReference(brush, rule, used, expected);
        TerrainHeightGrid actual = SculptCopy(before);
        TerrainSculpt::Erode(brush, rule, used, actual);
        CHECK(!SculptSameGrid(actual, before));
        CHECK(SculptSameGrid(actual, expected));
        CHECK(ErosionStaysNear(brush, before, actual, false));
    }
}

// 가장 높은 정점과 가장 낮은 이웃에서도 값이 한 바퀴 돌지 않는다.
TEST(Terrain_ErodeStopsAtHeightEnds) {
    TerrainHeightGrid grid = SculptEmptyGrid();
    ErosionFill(grid, 0);
    grid.At(ErosionCenterX, ErosionCenterY) = 65535;
    TerrainErosionRule rule;
    rule.strength = 10.0f;
    rule.threshold = 0;
    rule.iterations = 1;
    TerrainSculpt::Erode(ErosionPointBrush(1.0f), rule, {}, grid);
    CHECK(grid.At(ErosionCenterX, ErosionCenterY) == 0);
    CHECK(grid.At(ErosionCenterX - 1, ErosionCenterY) == 65535);
    CHECK(grid.At(ErosionCenterX + 1, ErosionCenterY) == 65535);
    CHECK(grid.At(ErosionCenterX, ErosionCenterY - 1) == 65535);
    CHECK(grid.At(ErosionCenterX, ErosionCenterY + 1) == 65535);
    CHECK(grid.At(ErosionCenterX + 1, ErosionCenterY + 1) == 0);
}

// 옮길 흙이 없으면 남은 횟수를 돌지 않는다. 완만한 곳은 그대로다.
TEST(Terrain_ErodeStopsWhenStill) {
    const TerrainBrushValues brush = SculptRoundBrush();
    const TerrainHeightGrid gentle = SculptRandomGrid(ErosionSeed, 30000, 64);
    TerrainErosionRule rule;
    rule.iterations = ErosionForever;
    TerrainHeightGrid eroded = SculptCopy(gentle);
    TerrainSculpt::Erode(brush, rule, {}, eroded);
    CHECK(SculptSameGrid(eroded, gentle));

    CHECK(TerrainSculpt::ErosionNoiseAmount(64, 0.5f, 5000.0f) == 16.0f);
    CHECK(TerrainSculpt::ErosionNoiseAmount(64, 0.5f, 20000.0f) == 32.0f);
}

TEST(Terrain_ErodeByRainMatchesReference) {
    const TerrainBrushValues brush = SculptRoundBrush();
    const TerrainHeightGrid before = SculptRandomGrid(ErosionSeed, 30000, 3000);
    struct Case {
        float strength;
        float amount;
        TerrainRainMode mode;
        float sedimentCapacity;
        int32 iterations;
    };

    const Case cases[] = {{0.3f, 128.0f, TerrainRainMode::Everywhere, 0.3f, 75},
                          {1.0f, 512.0f, TerrainRainMode::Everywhere, 1.0f, 300},
                          {1.0f, 512.0f, TerrainRainMode::Scattered, 0.1f, 75},
                          {0.6f, 300.0f, TerrainRainMode::Everywhere, 0.5f, 1}};
    for (const Case& entry : cases) {
        TerrainRainRule rule;
        rule.strength = entry.strength;
        rule.amount = entry.amount;
        rule.mode = entry.mode;
        // 작은 격자에도 잡음의 변화가 든다.
        rule.noiseScale = 5.0f;
        rule.sedimentCapacity = entry.sedimentCapacity;
        rule.iterations = entry.iterations;
        TerrainHeightGrid expected = SculptCopy(before);
        RainReference(brush, rule, expected);
        TerrainHeightGrid actual = SculptCopy(before);
        REQUIRE(TerrainSculpt::ErodeByRain(brush, rule, actual));
        CHECK(!SculptSameGrid(actual, before));
        CHECK(SculptSameGrid(actual, expected));
        CHECK(ErosionStaysNear(brush, before, actual, true));
    }
}

// 물이 마르면 끝나고, 붓 값이 1인 정점이 없으면 비가 오지 않는다.
TEST(Terrain_ErodeByRainDries) {
    TerrainBrushValues brush = SculptRoundBrush();
    const TerrainHeightGrid before = SculptRandomGrid(ErosionSeed, 30000, 3000);
    TerrainRainRule rule;
    rule.strength = 1.0f;
    rule.mode = TerrainRainMode::Everywhere;
    rule.iterations = ErosionForever;
    TerrainHeightGrid dried = SculptCopy(before);
    REQUIRE(TerrainSculpt::ErodeByRain(brush, rule, dried));
    CHECK(!SculptSameGrid(dried, before));

    for (float& value : brush.values) {
        value *= 0.5f;
    }

    TerrainHeightGrid kept = SculptCopy(before);
    REQUIRE(TerrainSculpt::ErodeByRain(brush, rule, kept));
    CHECK(SculptSameGrid(kept, before));
}

} // namespace rocks::test::terrain_sculpt::sculpt_erosion_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
