#include "FrameGenerationTestPattern.h"

#include <Core/Math/MathUtility.h>

namespace sandbox::frame_generation_test {

using namespace rocks;

float LatticeValue(uint32 seed, uint32 x, uint32 y) noexcept {
    uint32 value = seed * 0x9E3779B1u ^ x * 0x85EBCA77u ^ y * 0xC2B2AE3Du;
    value = (value ^ (value >> 15)) * 0x2C1B3C6Du;
    value = (value ^ (value >> 12)) * 0x297A2D39u;
    value ^= value >> 15;
    return static_cast<float>(value >> 8) / 16777216.0f;
}

namespace {

// 주기가 2배씩 커지는 value noise의 합이다. 거친 단계의 검색도 무늬를 보도록 낮은 주파수를 넣는다.
float NoiseValue(uint32 seed, int32 x, int32 y) noexcept {
    constexpr uint32 FirstShift = 2;
    constexpr uint32 LastShift = 8;
    float sum = 0.0f;
    for (uint32 shift = FirstShift; shift <= LastShift; ++shift) {
        const uint32 cellX = static_cast<uint32>(x) >> shift;
        const uint32 cellY = static_cast<uint32>(y) >> shift;
        const float period = static_cast<float>(1u << shift);
        const float blendX =
            static_cast<float>(static_cast<uint32>(x) & ((1u << shift) - 1)) / period;
        const float blendY =
            static_cast<float>(static_cast<uint32>(y) & ((1u << shift) - 1)) / period;
        const uint32 octave = seed + shift;
        const float upper = math::Lerp(LatticeValue(octave, cellX, cellY),
                                       LatticeValue(octave, cellX + 1, cellY), blendX);
        const float lower = math::Lerp(LatticeValue(octave, cellX, cellY + 1),
                                       LatticeValue(octave, cellX + 1, cellY + 1), blendX);
        sum += math::Lerp(upper, lower, blendY);
    }

    return sum / static_cast<float>(LastShift - FirstShift + 1);
}

} // namespace

bool Pattern::Build(uint32 seed, IntVec2 window, float low, float range) noexcept {
    size_ = window + LargestOffset;
    if (!values_.TryResize(static_cast<usize>(size_.x) * static_cast<usize>(size_.y))) {
        return false;
    }

    usize index = 0;
    for (int32 y = 0; y < size_.y; ++y) {
        for (int32 x = 0; x < size_.x; ++x) {
            values_[index++] = low + range * NoiseValue(seed, x, y);
        }
    }

    return true;
}

} // namespace sandbox::frame_generation_test
