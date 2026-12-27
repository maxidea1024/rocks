#pragma once

// navmesh heightfield 시험 샘플이다(Docs/Design/Navigation 11.6절).
#include <Base/NumericLimits.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <World/Physics/HeightfieldData.h>

namespace rocks::test::nav_heightfield {

// 한 변 샘플 수·간격(cm)이다. 한 변 6400 cm로 기본 tile(988 cm) 여럿에 걸친다.
inline constexpr uint32 SampleCount = 65;
inline constexpr double SampleSpacing = 100.0;
inline constexpr double FieldLength = (SampleCount - 1) * SampleSpacing;
// 높이 한 단위(cm)다. 샘플이 담는 높이는 ±512 cm다.
inline constexpr double HeightUnit = 1.0 / 64.0;

// 샘플이 (x, y)의 높이 heightAt(x, y)(cm)인 heightfield다. holeAt(x, y)이 참인 칸은 구멍이다.
// 할당에 실패하거나 높이가 샘플의 범위를 넘으면 null이다.
template <class HeightAt, class HoleAt>
SharedPtr<HeightfieldData> MakeSamples(HeightAt&& heightAt, HoleAt&& holeAt) noexcept {
    static SystemAllocator allocator;
    auto made = SharedPtr<HeightfieldData>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    HeightfieldData& data = *made.Value();
    data.sampleCount = SampleCount;
    data.sampleScale = Vec3d(SampleSpacing, SampleSpacing, HeightUnit);
    constexpr usize Cells = SampleCount - 1;
    if (!data.heights.TryResize(static_cast<usize>(SampleCount) * SampleCount) ||
        !data.cellMaterials.TryResize(Cells * Cells)) {
        return {};
    }

    for (uint32 y = 0; y < SampleCount; ++y) {
        for (uint32 x = 0; x < SampleCount; ++x) {
            const int32 height =
                HeightfieldZeroHeight + static_cast<int32>(heightAt(x, y) / HeightUnit);
            if (height < 0 || height > NumericLimits<uint16>::Max()) {
                return {};
            }

            data.heights[static_cast<usize>(y) * SampleCount + x] = static_cast<uint16>(height);
        }
    }

    for (uint32 y = 0; y < Cells; ++y) {
        for (uint32 x = 0; x < Cells; ++x) {
            data.cellMaterials[y * Cells + x] = holeAt(x, y) ? HeightfieldHoleMaterial : uint8{0};
        }
    }

    return Move(made.Value());
}

// 완만한 언덕(높이 0–120 cm)과 가운데 구멍(칸 [28, 36)²)이다.
inline SharedPtr<HeightfieldData> MakeHills() noexcept {
    return MakeSamples(
        [](uint32 x, uint32 y) noexcept {
            const double slopeX = static_cast<double>(x % 16 < 8 ? x % 16 : 16 - x % 16);
            const double slopeY = static_cast<double>(y % 12 < 6 ? y % 12 : 12 - y % 12);
            return slopeX * 9.0 + slopeY * 8.0;
        },
        [](uint32 x, uint32 y) noexcept { return x >= 28 && x < 36 && y >= 28 && y < 36; });
}

// 여덟 칸마다 300 cm를 오르내리는 계단이다. 비탈 칸은 걸을 수 없는 경사다.
inline SharedPtr<HeightfieldData> MakeSteps() noexcept {
    return MakeSamples(
        [](uint32 x, uint32 y) noexcept {
            return ((x / 8) % 2 != 0 ? 300.0 : 0.0) + static_cast<double>(y % 5) * 6.0;
        },
        [](uint32, uint32) noexcept { return false; });
}

// 높이가 모두 height(cm)인 구멍 없는 판이다.
inline SharedPtr<HeightfieldData> MakeFlat(double height = 0.0) noexcept {
    return MakeSamples([height](uint32, uint32) noexcept { return height; },
                       [](uint32, uint32) noexcept { return false; });
}

} // namespace rocks::test::nav_heightfield
