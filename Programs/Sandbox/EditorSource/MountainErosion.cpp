#include "MountainErosion.h"

#include "MountainFlow.h"
#include "MountainNoise.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>

namespace sandbox::mountain {

using namespace rocks;

namespace {

// 단계마다 도는 횟수와 시간 간격(년)이다. 큰 모양은 성긴 격자에서 거의 다 정해진다.
struct ErosionLevel {
    int32 iterations = 0;
    float years = 0.0f;
};

constexpr ErosionLevel ErosionLevels[MountainMaxLevels] = {
    {260, 2500.0f}, {110, 2500.0f}, {60, 2000.0f}, {30, 1200.0f}};

// 하천 침식 계수 K(m^0 / 년)와 가장 많이 솟는 속도(m / 년)다. 둘의 비가 산의 높이를 정한다.
constexpr float ErosionRate = 16.0e-6f;
constexpr float MaxUpliftRate = 0.011f;

// 비탈의 흙이 조금씩 흘러내려 고르게 되는 정도(m² / 년)다. 물길은 정점마다 이웃 하나로만
// 이어지므로, 이것이 없으면 가파른 비탈에서 이웃한 물길이 번갈아 높아져 격자 무늬가 남는다.
constexpr float HillslopeDiffusion = 1.6e-3f;

// 물길 기울기의 한계다(0.55는 29°, 2.2는 66°).
constexpr float MinimumSlopeLimit = 0.55f;
constexpr float MaximumSlopeLimit = 2.2f;

// 한계의 가운데 값이다. 넓은 얼룩과 좁은 능선 무늬를 더해 곳마다 다르게 한다.
constexpr float SlopeLimitBase = 1.05f;
constexpr float SlopeLimitPatches = 1.5f;
constexpr float SlopeLimitRidges = 0.5f;

// 격자를 촘촘하게 할 때 더하는 잔 기복이다(칸 크기에 대한 비와 칸마다의 진동수).
constexpr float RefineRoughness = 0.35f;
constexpr float RefineFrequency = 0.23f;

// 시작 높이다: 10 m 둘레의 낮은 언덕이다. 첫 물길이 여기서 갈라진다.
constexpr float InitialHeight = 10.0f;
constexpr float InitialRelief = 20.0f;
constexpr float InitialWavelength = 500.0f;

// 잡음마다 다른 seed다.
constexpr uint32 InitialSeed = 5;
constexpr uint32 WarpSeedX = 101;
constexpr uint32 WarpSeedY = 103;
constexpr uint32 UpliftSeed = 107;
constexpr uint32 RockSeed = 211;
constexpr uint32 SlopePatchSeed = 307;
constexpr uint32 SlopeRidgeSeed = 311;
constexpr uint32 RefineSeed = 401;

// 바위의 단단하기다(대략 0.3–1.7). 단단하면 덜 깎인다.
float RockHardness(float x, float y, uint32 seed) noexcept {
    constexpr float Wavelength = 420.0f;
    constexpr float Variation = 0.7f;
    return 1.0f + Variation * FractalNoise(x / Wavelength, y / Wavelength, 4, seed + RockSeed);
}

float SlopeLimit(float x, float y, uint32 seed) noexcept {
    constexpr float PatchWavelength = 260.0f;
    constexpr float RidgeWavelength = 90.0f;
    const float limit =
        SlopeLimitBase +
        SlopeLimitPatches * FractalNoise(x / PatchWavelength + 3.0f, y / PatchWavelength, 5,
                                         seed + SlopePatchSeed) +
        SlopeLimitRidges *
            RidgeNoise(x / RidgeWavelength, y / RidgeWavelength, 3, seed + SlopeRidgeSeed);
    return math::Clamp(limit, MinimumSlopeLimit, MaximumSlopeLimit);
}

// 네 점을 지나는 3차 곡선(Catmull–Rom)의 두 번째와 세 번째 점 사이 값이다.
float CubicBetween(const float (&p)[4], float t) noexcept {
    return p[1] + 0.5f * t *
                      (p[2] - p[0] +
                       t * (2.0f * p[0] - 5.0f * p[1] + 4.0f * p[2] - p[3] +
                            t * (3.0f * (p[1] - p[2]) + p[3] - p[0])));
}

// 격자를 두 배 촘촘하게 하고 잔 기복을 더한다.
Result<void> RefineGrid(MountainGrid& grid, Array<float>& heights, uint32 seed,
                        Allocator& allocator) noexcept {
    MountainGrid fine;
    fine.size = grid.size * 2 - 1;
    fine.cell = grid.cell * 0.5f;
    Array<float> refined(allocator);
    if (auto sized = refined.TryResize(fine.Count()); !sized) {
        return sized;
    }

    const auto coarse = [&](int32 x, int32 y) noexcept {
        return heights[static_cast<usize>(
            grid.IndexOf(math::Clamp(x, 0, grid.size - 1), math::Clamp(y, 0, grid.size - 1)))];
    };
    for (int32 y = 0; y < fine.size; ++y) {
        for (int32 x = 0; x < fine.size; ++x) {
            float columns[4];
            for (int32 row = 0; row < 4; ++row) {
                float across[4];
                for (int32 column = 0; column < 4; ++column) {
                    across[column] = coarse(x / 2 + column - 1, y / 2 + row - 1);
                }

                columns[row] = CubicBetween(across, (x & 1) != 0 ? 0.5f : 0.0f);
            }

            float height = CubicBetween(columns, (y & 1) != 0 ? 0.5f : 0.0f);
            if (x > 0 && y > 0 && x < fine.size - 1 && y < fine.size - 1) {
                height += fine.cell * RefineRoughness *
                          FractalNoise(static_cast<float>(x) * RefineFrequency,
                                       static_cast<float>(y) * RefineFrequency, 3, seed);
            }

            refined[static_cast<usize>(fine.IndexOf(x, y))] = height;
        }
    }

    grid = fine;
    heights = Move(refined);
    return Result<void>::Success();
}

// 한 번의 시간 간격만큼 비탈을 고르게 한다(이웃 넷의 평균 쪽으로 옮긴다). before는 일하는 자리다.
void DiffuseHillslopes(const MountainGrid& grid, float years, Array<float>& heights,
                       Array<float>& before) noexcept {
    for (usize index = 0; index < heights.Size(); ++index) {
        before[index] = heights[index];
    }

    const float rate = HillslopeDiffusion * years / (grid.cell * grid.cell);
    const auto rowSize = static_cast<usize>(grid.size);
    for (int32 y = 1; y < grid.size - 1; ++y) {
        for (int32 x = 1; x < grid.size - 1; ++x) {
            const auto index = static_cast<usize>(grid.IndexOf(x, y));
            heights[index] +=
                rate * (before[index - 1] + before[index + 1] + before[index - rowSize] +
                        before[index + rowSize] - 4.0f * before[index]);
        }
    }
}

// 한 격자에서 균형을 푼다.
Result<void> ErodeLevel(uint32 seed, float extent, const ErosionLevel& level,
                        const MountainGrid& grid, Array<float>& heights,
                        Allocator& allocator) noexcept {
    Array<float> uplift(allocator);
    Array<float> erosion(allocator);
    Array<float> slopes(allocator);
    Array<float> scratch(allocator);
    for (Array<float>* values : {&uplift, &erosion, &slopes, &scratch}) {
        if (auto sized = values->TryResize(grid.Count()); !sized) {
            return sized;
        }
    }

    for (int32 y = 0; y < grid.size; ++y) {
        for (int32 x = 0; x < grid.size; ++x) {
            const float meterX = static_cast<float>(x) * grid.cell;
            const float meterY = static_cast<float>(y) * grid.cell;
            const auto index = static_cast<usize>(grid.IndexOf(x, y));
            uplift[index] = MaxUpliftRate * MountainUplift(meterX, meterY, extent, seed);
            erosion[index] = ErosionRate / RockHardness(meterX, meterY, seed);
            slopes[index] = SlopeLimit(meterX, meterY, seed);
        }
    }

    MountainFlow flow(allocator);
    for (int32 iteration = 0; iteration < level.iterations; ++iteration) {
        if (auto routed = flow.Route(grid, heights.View()); !routed) {
            return routed;
        }

        const Span<const int32> receivers = flow.Receivers();
        const Span<const float> lengths = flow.Lengths();
        const Span<const float> areas = flow.Areas();
        for (const int32 vertex : flow.Order()) {
            const auto index = static_cast<usize>(vertex);
            if (receivers[index] == MountainFlow::NoReceiver) {
                continue;
            }

            // 아래쪽 정점은 이미 새 높이다.
            const float below = heights[static_cast<usize>(receivers[index])];
            const float pull =
                level.years * erosion[index] * math::Sqrt(areas[index]) / lengths[index];
            const float height =
                (heights[index] + level.years * uplift[index] + pull * below) / (1.0f + pull);
            heights[index] = math::Min(height, below + slopes[index] * lengths[index]);
        }

        DiffuseHillslopes(grid, level.years, heights, scratch);
    }

    return Result<void>::Success();
}

} // namespace

float MountainUplift(float x, float y, float extent, uint32 seed) noexcept {
    // 0–1 좌표를 넓은 잡음으로 휘어 산줄기가 곧지 않게 한다.
    constexpr float WarpAmount = 0.10f;
    constexpr float WarpFrequency = 3.0f;
    constexpr float WarpOffset = 9.0f;
    const float u = x / extent;
    const float v = y / extent;
    const float warpedU =
        u + WarpAmount * FractalNoise(u * WarpFrequency, v * WarpFrequency, 3, seed + WarpSeedX);
    const float warpedV = v + WarpAmount * FractalNoise(u * WarpFrequency + WarpOffset,
                                                        v * WarpFrequency, 3, seed + WarpSeedY);

    // 주능선은 X를 따라 굽이치고, +Y 쪽이 가파르다.
    const float crest = 0.60f + 0.10f * math::Sin(warpedU * 5.0f + 1.1f);
    const float distance = (warpedV - crest) / (warpedV < crest ? 0.40f : 0.30f);
    float rise = platform::PlatformMath::Exp(-distance * distance * 3.2f);
    rise *= 0.6f + 0.85f * RidgeNoise(warpedU * 2.2f, warpedV * 2.2f, 3, seed + UpliftSeed);

    // 낮은 곳을 더 낮춰 평지와 산을 가른다.
    rise = rise * rise * rise / (rise * rise + 0.035f);

    // 땅의 가장자리는 솟지 않는다.
    constexpr float EdgeBand = 0.16f;
    const float edge = math::Min(math::Min(u, 1.0f - u), math::Min(v, 1.0f - v));
    return rise * SmoothStep(0.0f, EdgeBand, edge);
}

Result<void> ErodeMountain(uint32 seed, float extent, int32 levels, MountainGrid& grid,
                           Array<float>& heights, Allocator& allocator) noexcept {
    grid.size = MountainBaseSize;
    grid.cell = extent / static_cast<float>(MountainBaseSize - 1);
    if (auto sized = heights.TryResize(grid.Count()); !sized) {
        return sized;
    }

    for (int32 y = 0; y < grid.size; ++y) {
        for (int32 x = 0; x < grid.size; ++x) {
            heights[static_cast<usize>(grid.IndexOf(x, y))] =
                InitialHeight +
                InitialRelief * FractalNoise(static_cast<float>(x) * grid.cell / InitialWavelength,
                                             static_cast<float>(y) * grid.cell / InitialWavelength,
                                             4, seed + InitialSeed);
        }
    }

    for (int32 level = 0; level < levels; ++level) {
        if (level != 0) {
            const uint32 refineSeed = seed + RefineSeed + static_cast<uint32>(level);
            if (auto refined = RefineGrid(grid, heights, refineSeed, allocator); !refined) {
                return refined;
            }
        }

        if (auto eroded = ErodeLevel(seed, extent, ErosionLevels[level], grid, heights, allocator);
            !eroded) {
            return eroded;
        }
    }

    return Result<void>::Success();
}

} // namespace sandbox::mountain
