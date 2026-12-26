#include "MountainTerrain.h"

#include "MountainErosion.h"
#include "MountainFlow.h"
#include "MountainNoise.h"
#include "MountainSurface.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace sandbox::mountain {

using namespace rocks;

namespace {

constexpr float FullWeight = 255.0f;
constexpr int32 FullWeightByte = 255;

constexpr uint32 PatchSeed = 601;
constexpr uint32 GrainSeed = 603;

// 볼록하거나 오목한 정도를 재는 거리(칸)다.
constexpr int32 CurvatureReach = 3;

// 정점 하나에서 layer를 정하는 값이다.
struct SurfaceSample {
    // 높이(m), 기울기, Y 쪽 기울기다.
    float height = 0.0f;
    float slope = 0.0f;
    float slopeY = 0.0f;
    // 둘레의 평균 높이에서 자기 높이를 뺀 값(m)이다. 오목한 골이면 양수다.
    float hollow = 0.0f;
    // 쌓인 흙의 두께(m)와 지나는 물이 모인 넓이(m²)다.
    float soil = 0.0f;
    float area = 0.0f;
    // 솟는 정도다. 산줄기 안인지를 본다.
    float uplift = 0.0f;
    // 넓은 얼룩과 잔 얼룩이다. 경계가 등고선처럼 매끈하지 않게 한다.
    float patch = 0.0f;
    float grain = 0.0f;
};

// 눈이 쌓이는 정도다([0, 1]). 오목한 골과 해가 덜 드는 +Y 비탈은 더 낮은 곳까지 덮이고, 가파른
// 바위에는 붙지 않는다.
float SnowCover(const SurfaceSample& at) noexcept {
    constexpr float Start = 370.0f;
    constexpr float Full = 540.0f;
    constexpr float AspectShift = 40.0f;
    const float aspect =
        (at.slopeY < 0.0f ? -AspectShift : AspectShift) * math::Min(1.0f, math::Abs(at.slopeY));
    const float level = at.height + 190.0f * at.patch + 60.0f * at.grain + 22.0f * at.hollow;
    return SmoothStep(Start, Full, level - aspect) *
           (1.0f - SmoothStep(1.0f, 1.4f, at.slope + 0.3f * at.grain));
}

// 바위가 드러난 정도다. 흙이 덮으면 줄고 높은 곳에서 는다.
float RockCover(const SurfaceSample& at) noexcept {
    return SmoothStep(0.74f, 1.02f,
                      at.slope + 0.4f * at.grain + 0.0003f * at.height - 0.016f * at.soil);
}

// 자갈이 덮은 정도다. 흙이 두껍게 쌓인 비탈이거나, 산에서 물이 모여 내려오는 완만한 골이다.
float ScreeCover(const SurfaceSample& at) noexcept {
    const float wash =
        SmoothStep(10.6f, 12.6f, platform::PlatformMath::Log(at.area) + 1.5f * at.grain) *
        (1.0f - SmoothStep(0.35f, 0.6f, at.slope)) * SmoothStep(0.03f, 0.12f, at.uplift);
    const float talus = SmoothStep(3.5f, 9.0f, at.soil + 5.0f * at.grain) *
                        SmoothStep(0.42f, 0.60f, at.slope + 0.25f * at.patch + 0.0006f * at.height);
    return math::Max(wash, talus);
}

int32 WeightByte(float weight) noexcept {
    return static_cast<int32>(weight * FullWeight + 0.5f);
}

} // namespace

Result<void> MountainTerrain::Build(const MountainTerrainDesc& desc) noexcept {
    if (!math::IsFinite(desc.extent) || desc.extent <= 0.0f || desc.levels < 1 ||
        desc.levels > MountainMaxLevels) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto eroded = ErodeMountain(desc.seed, desc.extent, desc.levels, grid, heights, allocator_);
        !eroded) {
        return eroded;
    }

    if (auto added = AddMountainRelief(desc.seed, desc.extent, grid, heights, allocator_); !added) {
        return added;
    }

    Array<float> soil(allocator_);
    if (auto deposited = DepositMountainSoil(grid, heights, soil, allocator_); !deposited) {
        return deposited;
    }

    return BuildWeights(desc.seed, desc.extent, soil.View());
}

Result<void> MountainTerrain::BuildWeights(uint32 seed, float extent,
                                           Span<const float> soil) noexcept {
    MountainFlow flow(allocator_);
    if (auto routed = flow.Route(grid, heights.View()); !routed) {
        return routed;
    }

    for (Array<uint8>& layer : weights) {
        if (auto sized = layer.TryResize(grid.Count()); !sized) {
            return sized;
        }
    }

    const auto heightAt = [this](int32 x, int32 y) noexcept {
        return heights[static_cast<usize>(
            grid.IndexOf(math::Clamp(x, 0, grid.size - 1), math::Clamp(y, 0, grid.size - 1)))];
    };
    const float span = 2.0f * grid.cell;
    for (int32 y = 0; y < grid.size; ++y) {
        for (int32 x = 0; x < grid.size; ++x) {
            const auto index = static_cast<usize>(grid.IndexOf(x, y));
            const float meterX = static_cast<float>(x) * grid.cell;
            const float meterY = static_cast<float>(y) * grid.cell;
            const float slopeX = (heightAt(x + 1, y) - heightAt(x - 1, y)) / span;
            SurfaceSample at;
            at.height = heights[index];
            at.slopeY = (heightAt(x, y + 1) - heightAt(x, y - 1)) / span;
            at.slope = math::Sqrt(slopeX * slopeX + at.slopeY * at.slopeY);
            at.hollow = (heightAt(x + CurvatureReach, y) + heightAt(x - CurvatureReach, y) +
                         heightAt(x, y + CurvatureReach) + heightAt(x, y - CurvatureReach)) *
                            0.25f -
                        at.height;
            at.soil = soil[index];
            at.area = flow.Areas()[index];
            at.uplift = MountainUplift(meterX, meterY, extent, seed);
            at.patch = FractalNoise(meterX / 70.0f, meterY / 70.0f, 4, seed + PatchSeed);
            at.grain = FractalNoise(meterX / 18.0f, meterY / 18.0f, 3, seed + GrainSeed);

            // 위에 놓이는 것부터 남은 자리를 차지한다: 눈, 바위, 자갈, 풀.
            const float snow = SnowCover(at);
            const float rock = (1.0f - snow) * RockCover(at);
            const float scree = (1.0f - snow - rock) * ScreeCover(at);
            int32 left = FullWeightByte;
            const auto take = [&](MountainLayer layer, int32 wanted) noexcept {
                const int32 taken = math::Clamp(wanted, 0, left);
                weights[static_cast<usize>(layer)][index] = static_cast<uint8>(taken);
                left -= taken;
            };
            take(MountainLayer::Snow, WeightByte(snow));
            take(MountainLayer::Rock, WeightByte(rock));
            take(MountainLayer::Scree, WeightByte(scree));
            take(MountainLayer::Grass, left);
        }
    }

    return Result<void>::Success();
}

StringView MountainTerrain::FindFault() const noexcept {
    uint32 leading[MountainLayerCount] = {};
    for (usize index = 0; index < grid.Count(); ++index) {
        int32 total = 0;
        usize largest = 0;
        for (usize layer = 0; layer < MountainLayerCount; ++layer) {
            total += weights[layer][index];
            if (weights[layer][index] > weights[largest][index]) {
                largest = layer;
            }
        }

        if (!math::IsFinite(heights[index])) {
            return "a height is not finite";
        }

        if (total != FullWeightByte) {
            return "the layer weights of a vertex do not add up to 255";
        }

        ++leading[largest];
    }

    for (const uint32 count : leading) {
        if (count == 0) {
            return "a layer is not the strongest anywhere";
        }
    }

    return StringView();
}

ContentHash MountainTerrain::HashContents() const noexcept {
    ContentHasher hasher;
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(heights.Data()),
                                    heights.Size() * sizeof(float)));
    for (const Array<uint8>& layer : weights) {
        hasher.Update(layer.View());
    }

    return hasher.Finish();
}

} // namespace sandbox::mountain
