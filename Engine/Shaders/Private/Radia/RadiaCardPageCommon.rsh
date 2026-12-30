// Radia 카드 페이지 표를 읽는 함수다(Docs/Design/Renderer 37.5f절 4.2). 배치는 Shared/RadiaSceneLayout.h다.
//
// include하기 전에 파라미터 묶음이 Buffer<uint4> radiaCardPages(페이지마다 RadiaCardPageUint4Count칸)를 선언해야 한다.
//
// 사용 예:
//   const RadiaCardPageData page = LoadRadiaCardPage(index);
//   if (page.mapped) {
//       const float2 cardUv = RadiaCardPageUv(page, texel);
//   }
#pragma once

#include "/Engine/Shared/RadiaSceneLayout.h"

struct RadiaCardPageData {
    uint card;
    // 이 페이지가 속한 단계의 페이지 표 자리와, 축마다의 타일(RadiaSceneTileSize texel) 수다.
    uint levelPageOffset;
    uint2 levelTiles;
    // atlas에서 차지하는 texel이다. mapped가 거짓이면 0이다.
    uint2 size;
    bool mapped;
    // 덮는 카드 UV와 atlas UV의 상자(min xy, max xy)다.
    float4 cardRect;
    float4 atlasRect;
};

RadiaCardPageData LoadRadiaCardPage(uint index) {
    const uint base = index * RadiaCardPageUint4Count;
    const uint4 owner = radiaCardPages.Load(base + RadiaCardPageOwner);
    RadiaCardPageData page;
    page.card = owner.x;
    page.levelPageOffset = owner.y;
    page.size = uint2(owner.z & 65535u, owner.z >> 16u);
    page.mapped = owner.z != 0u;
    page.levelTiles = uint2(owner.w & 65535u, owner.w >> 16u);
    page.cardRect = asfloat(radiaCardPages.Load(base + RadiaCardPageCardRect));
    page.atlasRect = asfloat(radiaCardPages.Load(base + RadiaCardPageAtlasRect));
    return page;
}

// 페이지의 왼쪽 위에서 잰 texel의 가운데가 덮는 카드 UV다.
float2 RadiaCardPageUv(RadiaCardPageData page, uint2 texel) {
    return lerp(page.cardRect.xy, page.cardRect.zw, (float2(texel) + 0.5) / float2(page.size));
}

// 페이지의 atlas 왼쪽 위(texel)다. atlasSize는 atlas 한 변의 texel 수다.
uint2 RadiaCardPageCorner(RadiaCardPageData page, float atlasSize) {
    return uint2(page.atlasRect.xy * atlasSize + 0.5);
}
