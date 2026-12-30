// 침식의 식(Docs/Design/Terrain 8.9.5절 — UE LandscapeEdModeErosionTools.cpp:66–545).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSculptMath.h"

#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Sculpt/TerrainSculpt.h>

namespace rocks {

using namespace terrain_sculpt_math;

namespace {

// 흙과 물이 붓 밖으로 나가는 거리다.
constexpr int32 ErosionMargin = 1;
constexpr usize ErosionSideCount = 4;
constexpr usize ErosionNeighborCount = 8;
// 물 1이 세기 1에서 한 번에 녹이는 높이다.
constexpr float ErosionDissolveRatio = 0.07f;
// 땅이 더 낮은 쪽이 있으면 흐른 뒤의 수면을 세기 1에서 이만큼 낮춘다.
constexpr double ErosionFlowRatio = 0.1;
constexpr float ErosionCapacityRatio = 0.1f;
constexpr uint32 ErosionEvaporateDivisor = 2;

// 격자에서 이웃까지의 번호 차이다. 앞의 넷이 변을 맞댄 이웃이다.
struct ErosionNeighbors {
    explicit ErosionNeighbors(int32 width) noexcept
        : offsets{-1, 1, -width, width, -width - 1, width + 1, -width + 1, width - 1} {
    }

    int32 offsets[ErosionNeighborCount];
};

// 비가 만든 물과 물이 나르는 흙이다. 격자와 번호가 같다.
class ErosionFlow {
public:
    Result<void> Reset(usize count) noexcept {
        if (auto resized = water_.TryResize(count); !resized) {
            return resized;
        }

        return soil_.TryResize(count);
    }

    void Rain(usize index, uint32 amount) noexcept {
        water_[index] += amount;
    }

    // 정점 하나의 물을 한 걸음 옮긴다. 물이 남아 있었으면 참이다.
    bool Step(usize index, float brush, const TerrainRainRule& rule,
              const ErosionNeighbors& neighbors, Span<uint16> heights) noexcept {
        Dissolve(index, brush, rule, heights);
        Flow(index, brush, rule, neighbors, heights);
        return Evaporate(index, rule, heights);
    }

private:
    static usize At(usize index, int32 offset) noexcept {
        return static_cast<usize>(static_cast<int64>(index) + offset);
    }

    // 물이 닿은 땅을 녹여 싣는다.
    void Dissolve(usize index, float brush, const TerrainRainRule& rule,
                  Span<uint16> heights) noexcept {
        const float dissolved =
            ErosionDissolveRatio * rule.strength * static_cast<float>(water_[index]) * brush;
        if (dissolved > 0.0f && static_cast<float>(heights[index]) >= dissolved) {
            const uint32 amount = static_cast<uint32>(dissolved);
            heights[index] = static_cast<uint16>(heights[index] - amount);
            soil_[index] += amount;
        }
    }

    // 수면이 낮은 이웃으로 물과 흙을 보낸다.
    void Flow(usize index, float brush, const TerrainRainRule& rule,
              const ErosionNeighbors& neighbors, Span<const uint16> heights) noexcept {
        const uint32 surface = heights[index] + water_[index];
        uint32 drops[ErosionNeighborCount] = {};
        uint32 totalDrop = 0;
        uint32 lowerCount = 0;
        float average = 0.0f;
        bool hasLowerGround = false;
        for (usize side = 0; side < ErosionNeighborCount; ++side) {
            const usize neighbor = At(index, neighbors.offsets[side]);
            const uint32 other = heights[neighbor] + water_[neighbor];
            if (surface > other) {
                drops[side] = surface - other;
                totalDrop += drops[side];
                ++lowerCount;
                average += static_cast<float>(other);
                hasLowerGround = hasLowerGround || heights[index] > heights[neighbor];
            }
        }

        if (lowerCount == 0) {
            return;
        }

        average /= static_cast<float>(lowerCount);
        if (hasLowerGround) {
            // 물리 식은 아니지만 비탈에서 물이 더 빨리 흐르게 한다(UE).
            average *= static_cast<float>(
                math::Max(1.0 - ErosionFlowRatio * static_cast<double>(rule.strength), 0.0));
        }

        const uint32 water = water_[index];
        const uint32 soil = soil_[index];
        const uint32 gap = surface - math::Min(static_cast<uint32>(average), surface);
        const uint32 moved = static_cast<uint32>(static_cast<float>(math::Min(water, gap)) * brush);
        uint32 sentWater = 0;
        uint32 sentSoil = 0;
        for (usize side = 0; side < ErosionNeighborCount; ++side) {
            if (drops[side] == 0 || water == 0) {
                continue;
            }

            const usize neighbor = At(index, neighbors.offsets[side]);
            const uint32 waterShare =
                static_cast<uint32>(static_cast<float>(moved) * static_cast<float>(drops[side]) /
                                    static_cast<float>(totalDrop));
            const uint32 soilShare =
                static_cast<uint32>(static_cast<float>(soil) * static_cast<float>(waterShare) /
                                    static_cast<float>(water));
            water_[neighbor] += waterShare;
            soil_[neighbor] += soilShare;
            sentWater += waterShare;
            sentSoil += soilShare;
        }

        // 실수 반올림으로 하나 넘게 보냈을 수 있다.
        water_[index] = water - math::Min(sentWater, water);
        soil_[index] = soil - math::Min(sentSoil, soil);
    }

    // 물을 말리고, 남은 물이 나를 수 없는 흙을 땅에 놓는다.
    bool Evaporate(usize index, const TerrainRainRule& rule, Span<uint16> heights) noexcept {
        if (water_[index] == 0) {
            return false;
        }

        water_[index] /= ErosionEvaporateDivisor;
        const float capacity = ErosionCapacityRatio * rule.sedimentCapacity;
        const float left =
            static_cast<float>(soil_[index]) - capacity * static_cast<float>(water_[index]);
        if (left > 0.0f) {
            soil_[index] -= math::Min(static_cast<uint32>(left), soil_[index]);
            heights[index] =
                static_cast<uint16>(SculptClampHeight(static_cast<float>(heights[index]) + left));
        }

        return true;
    }

    Array<uint32> water_{TerrainAllocator()};
    Array<uint32> soil_{TerrainAllocator()};
};

// 정점 하나의 흙을 낮은 이웃으로 옮긴다. 높이가 바뀌었으면 참이다. force는 무름과 세기를
// 곱한 것이다.
bool ErosionSlide(usize index, float brush, float force, int32 threshold,
                  const ErosionNeighbors& neighbors, Span<uint16> heights) noexcept {
    const int32 center = heights[index];
    int32 totalSlope = 0;
    int32 steepest = threshold;
    int32 slopes[ErosionSideCount] = {};
    for (usize side = 0; side < ErosionSideCount; ++side) {
        const usize neighbor =
            static_cast<usize>(static_cast<int64>(index) + neighbors.offsets[side]);
        slopes[side] = center - static_cast<int32>(heights[neighbor]);
        if (slopes[side] > 0 &&
            static_cast<float>(slopes[side]) * brush > static_cast<float>(threshold)) {
            totalSlope += slopes[side];
            steepest = math::Max(steepest, slopes[side]);
        }
    }

    if (totalSlope == 0) {
        return false;
    }

    bool hasMoved = false;
    float lost = 0.0f;
    for (usize side = 0; side < ErosionSideCount; ++side) {
        if (slopes[side] <= threshold) {
            continue;
        }

        const float share =
            force * (static_cast<float>(slopes[side]) / static_cast<float>(totalSlope)) * brush;
        const float moved = static_cast<float>(steepest - threshold) * share;
        lost += moved;
        const int32 gained = static_cast<int32>(SculptClampHeight(moved));
        if (gained > 0) {
            const usize neighbor =
                static_cast<usize>(static_cast<int64>(index) + neighbors.offsets[side]);
            heights[neighbor] = SculptClamp(static_cast<int32>(heights[neighbor]) + gained);
            hasMoved = true;
        }
    }

    const int32 taken = static_cast<int32>(SculptClampHeight(lost));
    heights[index] = SculptClamp(center - taken);
    return hasMoved || taken > 0;
}

} // namespace

void TerrainSculpt::Erode(const TerrainBrushValues& brush, const TerrainErosionRule& rule,
                          Span<const float> softness, TerrainHeightGrid& grid) noexcept {
    if (brush.IsEmpty()) {
        return;
    }

    ROCKS_ASSERT(grid.Covers(brush.bounds, ErosionMargin));
    ROCKS_ASSERT(softness.IsEmpty() || softness.Size() == brush.values.Size());
    const int32 threshold = math::Clamp(rule.threshold, 0, SculptMaxHeight);
    const ErosionNeighbors neighbors(grid.Width());
    const Span<uint16> heights = grid.heights.View();
    // 한 번 도는 동안 바뀐 것이 없으면 그 뒤로도 없다.
    bool hasMoved = true;
    for (int32 pass = 0; pass < rule.iterations && hasMoved; ++pass) {
        hasMoved = false;
        for (int32 y = brush.bounds.min.y; y < brush.bounds.max.y; ++y) {
            for (int32 x = brush.bounds.min.x; x < brush.bounds.max.x; ++x) {
                const usize brushIndex = brush.IndexOf(x, y);
                const float value = brush.values[brushIndex];
                const float soft = softness.IsEmpty() ? 1.0f : softness[brushIndex];
                if (!(value > 0.0f) || !(soft > 0.0f)) {
                    continue;
                }

                hasMoved |= ErosionSlide(grid.IndexOf(x, y), value, soft * rule.strength, threshold,
                                         neighbors, heights);
            }
        }
    }
}

float TerrainSculpt::ErosionNoiseAmount(int32 threshold, float strength,
                                        float brushRadius) noexcept {
    const float size = brushRadius < FullNoiseRadius ? brushRadius / FullNoiseRadius : 1.0f;
    return static_cast<float>(threshold) * strength * size;
}

Result<void> TerrainSculpt::ErodeByRain(const TerrainBrushValues& brush,
                                        const TerrainRainRule& rule,
                                        TerrainHeightGrid& grid) noexcept {
    if (brush.IsEmpty()) {
        return Result<void>::Success();
    }

    ROCKS_ASSERT(grid.Covers(brush.bounds, ErosionMargin));
    ErosionFlow flow;
    if (auto reset = flow.Reset(grid.heights.Size()); !reset) {
        return reset;
    }

    for (int32 y = brush.bounds.min.y; y < brush.bounds.max.y; ++y) {
        for (int32 x = brush.bounds.min.x; x < brush.bounds.max.x; ++x) {
            if (brush.At(x, y) < 1.0f) {
                continue;
            }

            float rain = SampleNoise(x, y, rule.noiseScale) * rule.amount;
            if (rule.mode == TerrainRainMode::Everywhere) {
                rain += rule.amount;
            }

            flow.Rain(grid.IndexOf(x, y), static_cast<uint32>(SculptClampHeight(rain)));
        }
    }

    const ErosionNeighbors neighbors(grid.Width());
    const Span<uint16> heights = grid.heights.View();
    bool hasWater = true;
    for (int32 pass = 0; pass < rule.iterations && hasWater; ++pass) {
        hasWater = false;
        for (int32 y = brush.bounds.min.y; y < brush.bounds.max.y; ++y) {
            for (int32 x = brush.bounds.min.x; x < brush.bounds.max.x; ++x) {
                const float value = brush.At(x, y);
                if (value > 0.0f) {
                    hasWater |= flow.Step(grid.IndexOf(x, y), value, rule, neighbors, heights);
                }
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
