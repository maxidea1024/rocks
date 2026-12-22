#include "MountainSurface.h"

#include "MountainErosion.h"
#include "MountainNoise.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

namespace sandbox::mountain {

using namespace rocks;

namespace {

// 흙이 멈추는 기울기다(33°).
constexpr float SoilRepose = 0.66f;

// 흙을 옮기는 횟수와, 그 가운데 바위를 부수는 앞쪽 횟수다. 나머지는 이미 있는 흙을 가라앉힌다.
constexpr int32 SoilIterations = 220;
constexpr int32 SoilWeatherIterations = 130;

// 한 번에 부수는 두께다: 멈추는 기울기를 넘은 높이에 대한 비와 상한(m).
constexpr float SoilWeatherRate = 0.016f;
constexpr float SoilWeatherLimit = 0.055f;

// 한 번에 옮기는 양이다(넘은 높이에 대한 비). 크면 이웃끼리 주고받는 양이 되풀이해 넘쳐, 한 칸
// 건너 높고 낮은 격자 무늬가 남는다.
constexpr float SoilMoveRate = 0.15f;

constexpr uint32 HillSeed = 701;
constexpr uint32 KnollSeed = 703;
constexpr uint32 BumpSeed = 705;
constexpr uint32 CragSeed = 501;
constexpr uint32 CragWarpSeed = 9;
constexpr uint32 StoneSeed = 503;

// 산줄기 밖 들판의 언덕이다. 침식은 솟지 않는 곳을 평평하게 깎는다.
float FieldHeight(float x, float y, uint32 seed) noexcept {
    const float hills = FractalNoise(x / 620.0f, y / 620.0f, 3, seed + HillSeed) + 0.35f;
    const float knolls = FractalNoise(x / 130.0f, y / 130.0f, 3, seed + KnollSeed);
    const float bumps = FractalNoise(x / 16.0f, y / 16.0f, 2, seed + BumpSeed);
    return 26.0f * hills + 5.0f * knolls + 0.35f * bumps;
}

// 침식 격자가 담지 못하는 바위 결이다.
float CragHeight(float x, float y, uint32 seed) noexcept {
    const float warp = 0.4f * FractalNoise(x / 60.0f, y / 60.0f, 2, seed + CragWarpSeed);
    const float crags = RidgeNoise(x / 110.0f + warp, y / 110.0f, 4, seed + CragSeed) - 0.45f;
    const float stones = FractalNoise(x / 14.0f, y / 14.0f, 2, seed + StoneSeed);
    return 16.0f * crags + 3.0f * stones;
}

// 흙에 남은 한 칸짜리 진동을 지운다. 가로와 세로로 1:2:1을 섞으며, 안쪽에서는 흙의 양이 그대로다.
void SmoothSoil(const MountainGrid& grid, Array<float>& soil, Array<float>& scratch) noexcept {
    const auto rowSize = static_cast<usize>(grid.size);
    for (const usize step : {usize{1}, rowSize}) {
        for (usize index = 0; index < soil.Size(); ++index) {
            scratch[index] = soil[index];
        }

        for (int32 y = 1; y < grid.size - 1; ++y) {
            for (int32 x = 1; x < grid.size - 1; ++x) {
                const auto index = static_cast<usize>(grid.IndexOf(x, y));
                soil[index] = 0.25f * scratch[index - step] + 0.5f * scratch[index] +
                              0.25f * scratch[index + step];
            }
        }
    }
}

} // namespace

Result<void> AddMountainRelief(uint32 seed, float extent, const MountainGrid& grid,
                               Array<float>& heights, Allocator& allocator) noexcept {
    for (int32 y = 0; y < grid.size; ++y) {
        for (int32 x = 0; x < grid.size; ++x) {
            const float meterX = static_cast<float>(x) * grid.cell;
            const float meterY = static_cast<float>(y) * grid.cell;
            const float field =
                1.0f - SmoothStep(0.02f, 0.30f, MountainUplift(meterX, meterY, extent, seed));
            heights[static_cast<usize>(grid.IndexOf(x, y))] +=
                field * FieldHeight(meterX, meterY, seed);
        }
    }

    // 기울기는 바위 결을 더하기 전의 높이에서 잰다.
    Array<float> before(allocator);
    if (auto copied = before.TryAppend(heights.View()); !copied) {
        return copied;
    }

    const float span = 2.0f * grid.cell;
    const auto rowSize = static_cast<usize>(grid.size);
    for (int32 y = 1; y < grid.size - 1; ++y) {
        for (int32 x = 1; x < grid.size - 1; ++x) {
            const auto index = static_cast<usize>(grid.IndexOf(x, y));
            const float slopeX = (before[index + 1] - before[index - 1]) / span;
            const float slopeY = (before[index + rowSize] - before[index - rowSize]) / span;
            const float slope = math::Sqrt(slopeX * slopeX + slopeY * slopeY);
            heights[index] += SmoothStep(0.45f, 1.1f, slope) *
                              CragHeight(static_cast<float>(x) * grid.cell,
                                         static_cast<float>(y) * grid.cell, seed);
        }
    }

    return Result<void>::Success();
}

Result<void> DepositMountainSoil(const MountainGrid& grid, Array<float>& heights,
                                 Array<float>& soil, Allocator& allocator) noexcept {
    Array<float> moved(allocator);
    for (Array<float>* values : {&soil, &moved}) {
        if (auto sized = values->TryResize(grid.Count()); !sized) {
            return sized;
        }
    }

    for (float& value : soil) {
        value = 0.0f;
    }

    for (int32 iteration = 0; iteration < SoilIterations; ++iteration) {
        for (float& value : moved) {
            value = 0.0f;
        }

        for (int32 y = 1; y < grid.size - 1; ++y) {
            for (int32 x = 1; x < grid.size - 1; ++x) {
                const auto index = static_cast<usize>(grid.IndexOf(x, y));
                const float surface = heights[index] + soil[index];
                float excess[MountainNeighborCount];
                float worst = 0.0f;
                float total = 0.0f;
                for (usize side = 0; side < MountainNeighborCount; ++side) {
                    const MountainNeighbor& neighbor = MountainNeighbors[side];
                    const auto next =
                        static_cast<usize>(grid.IndexOf(x + neighbor.dx, y + neighbor.dy));
                    const float drop = surface - heights[next] - soil[next];
                    excess[side] =
                        math::Max(drop - SoilRepose * grid.cell * neighbor.distance, 0.0f);
                    total += excess[side];
                    worst = math::Max(worst, excess[side]);
                }

                if (worst <= 0.0f) {
                    continue;
                }

                if (iteration < SoilWeatherIterations) {
                    const float broken = math::Min(SoilWeatherLimit, SoilWeatherRate * worst);
                    heights[index] -= broken;
                    soil[index] += broken;
                }

                const float amount = math::Min(soil[index], worst * SoilMoveRate);
                moved[index] -= amount;
                for (usize side = 0; side < MountainNeighborCount; ++side) {
                    const MountainNeighbor& neighbor = MountainNeighbors[side];
                    moved[static_cast<usize>(grid.IndexOf(x + neighbor.dx, y + neighbor.dy))] +=
                        amount * excess[side] / total;
                }
            }
        }

        for (usize index = 0; index < soil.Size(); ++index) {
            soil[index] = math::Max(0.0f, soil[index] + moved[index]);
        }
    }

    SmoothSoil(grid, soil, moved);
    for (usize index = 0; index < soil.Size(); ++index) {
        heights[index] += soil[index];
    }

    return Result<void>::Success();
}

} // namespace sandbox::mountain
