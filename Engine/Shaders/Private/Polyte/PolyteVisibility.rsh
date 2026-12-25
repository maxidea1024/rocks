// Polyte visibility buffer의 픽셀 하나를 만들고 읽는다(Docs/Design/Polyte 5.6절, 배치는
// Shared/PolyteVisibilityLayout.h).
#pragma once

#include "/Engine/Shared/PolyteVisibilityLayout.h"

// 장면 깊이가 이만큼 더 가까우면 다른 물체가 앞에 있다.
static const float PolyteHiddenDepthRatio = 1.00001;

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

// 읽기 텍스처는 값을 (아래 word, 위 word)로 준다.
PolyteSurface DecodePolyteSurface(uint2 words) {
    const uint surfaceCode = words.x;
    PolyteSurface surface;
    surface.covered = surfaceCode != 0u;
    surface.depth = asfloat(words.y);
    surface.visible = (surfaceCode >> PolyteVisibilityTriangleBits) - 1u;
    surface.triangleIndex = surfaceCode & PolyteVisibilityTriangleMask;
    return surface;
}

// 깊이를 내보낸 뒤에 그린 보통 메시가 앞에 있는가다.
bool IsPolyteSurfaceHidden(PolyteSurface surface, float sceneDepth) {
    return sceneDepth > surface.depth * PolyteHiddenDepthRatio;
}
