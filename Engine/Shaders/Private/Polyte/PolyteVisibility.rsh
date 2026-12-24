// Polyte visibility buffer의 픽셀 하나를 만들고 읽는다(Docs/Design/Polyte 5.6절, 배치는
// Shared/PolyteVisibilityLayout.h).
#pragma once

#include "/Engine/Shared/PolyteVisibilityLayout.h"

struct PolyteSurface {
    // 거짓이면 빈 픽셀이다.
    bool covered;
    float depth;
    // 보이는 목록의 자리와 cluster 안 삼각형 번호다.
    uint visible;
    uint triangleIndex;
};

// 삼각형 하나의 아래 word다.
uint PolyteSurfaceCode(uint visible, uint triangleIndex) {
    return ((visible + 1u) << PolyteVisibilityTriangleBits) | triangleIndex;
}

// InterlockedMax로 쓸 값이다. 깊이는 reversed-Z이고 음수가 아니다.
uint64_t EncodePolyteSurface(float depth, uint surfaceCode) {
    return ((uint64_t)asuint(max(depth, 0.0)) << 32) | (uint64_t)surfaceCode;
}

PolyteSurface DecodePolyteSurface(uint64_t value) {
    const uint surfaceCode = (uint)(value & 0xFFFFFFFFu);
    PolyteSurface surface;
    surface.covered = surfaceCode != 0u;
    surface.depth = asfloat((uint)(value >> 32));
    surface.visible = (surfaceCode >> PolyteVisibilityTriangleBits) - 1u;
    surface.triangleIndex = surfaceCode & PolyteVisibilityTriangleMask;
    return surface;
}
