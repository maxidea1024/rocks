// 그림자 신호를 모을 이웃의 자리다(Docs/Design/RayScene 7.5.3절, RYD42). C++의 대조 구현은
// Renderer/Private/RayShadowKernel.h다.
//
// 네모 고리 r(1 이상)은 2 × 2 픽셀을 둘러싼, 한 변이 2r + 2 픽셀인 테두리다. 픽셀은 8r + 4개이고, 2 × 2의 네 픽셀(track)이
// 2r개씩 서로 다른 것을 고른다.
#pragma once

#include "/Engine/Private/Math/MathConstants.rsh"

#define RayShadowCircleSamples 6u

// 원 위의 표본 하나다. 첫 점을 화면 축에서 비켜 놓는다.
float2 RayShadowCircleOffset(uint index) {
    const float angle = Pi * (0.2 + float(index)) / 3.0;
    return float2(cos(angle), sin(angle));
}

// 표본 samples개(자기 픽셀 포함)를 담는 데 필요한 고리 수다. 고리 r까지의 표본은 1 + r(r + 1)개다.
uint RayShadowSquareRings(uint samples) {
    uint ring = 0u;
    [loop] while (1u + ring * (ring + 1u) < samples) {
        ++ring;
    }

    return ring;
}

// 고리 하나에서 픽셀마다 고르는 표본 수다. 마지막 고리는 남은 만큼이다.
uint RayShadowSquareRingSamples(uint ring, uint samples) {
    const uint inner = 1u + ring * (ring - 1u);
    return min(2u * ring, samples - inner);
}

// 2 × 2의 왼쪽 위 픽셀에서 잰 자리다. index < count, track < 4다.
int2 RayShadowSquareOffset(uint ring, uint index, uint count, uint track) {
    const uint side = 2u * ring + 1u;
    const uint place = ((index * 4u + track) * (side * 4u)) / (count * 4u);
    const int along = int(place % side);
    const int low = -int(ring);
    const int high = int(ring) + 1;
    const uint edge = place / side;
    int2 offset = int2(low + along, low);
    if (edge == 1u) {
        offset = int2(high, low + along);
    } else if (edge == 2u) {
        offset = int2(high - along, high);
    } else if (edge == 3u) {
        offset = int2(low, high - along);
    }

    return offset;
}
