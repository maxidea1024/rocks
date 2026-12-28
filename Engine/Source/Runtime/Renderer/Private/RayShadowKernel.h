#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

// 그림자 신호를 모을 이웃의 자리다(Docs/Design/RayScene 7.5.3절, RYD42). 셰이더
// Engine/Shaders/Private/RayTracing/RayShadowKernel.rsh의 대조 구현이다. 시험이 쓴다.
//
// 네모 고리 r(1 이상)은 2 × 2 픽셀을 둘러싼, 한 변이 2r + 2 픽셀인 테두리다. 픽셀은 8r + 4개이고,
// 2 × 2의 네 픽셀(track)이 2r개씩 서로 다른 것을 고른다.
namespace rocks::render {

// 2 × 2 픽셀의 수다.
inline constexpr uint32 RayShadowSquareTracks = 4;

// 표본 samples개(자기 픽셀 포함)를 담는 데 필요한 고리 수다. 고리 r까지의 표본은 1 + r(r +
// 1)개다.
constexpr uint32 RayShadowSquareRings(uint32 samples) noexcept {
    uint32 ring = 0;
    while (1 + ring * (ring + 1) < samples) {
        ++ring;
    }

    return ring;
}

// 고리 하나에서 픽셀마다 고르는 표본 수다. 마지막 고리는 남은 만큼이다.
constexpr uint32 RayShadowSquareRingSamples(uint32 ring, uint32 samples) noexcept {
    const uint32 inner = 1 + ring * (ring - 1);
    return 2 * ring < samples - inner ? 2 * ring : samples - inner;
}

// 2 × 2의 왼쪽 위 픽셀에서 잰 자리다. index < count, track < 4다.
constexpr IntVec2 RayShadowSquareOffset(uint32 ring, uint32 index, uint32 count,
                                        uint32 track) noexcept {
    const uint32 side = 2 * ring + 1;
    const uint32 place =
        ((index * RayShadowSquareTracks + track) * (side * 4)) / (count * RayShadowSquareTracks);
    const int32 along = static_cast<int32>(place % side);
    const int32 low = -static_cast<int32>(ring);
    const int32 high = static_cast<int32>(ring) + 1;
    switch (place / side) {
    case 0:
        return IntVec2(low + along, low);
    case 1:
        return IntVec2(high, low + along);
    case 2:
        return IntVec2(high - along, high);
    default:
        return IntVec2(low, high - along);
    }
}

} // namespace rocks::render
