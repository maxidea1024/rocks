// 카드 위의 한 점이 surface cache atlas의 어디에 있는지 찾는다(Docs/Design/Renderer 37.5f절 4.2 — UE
// LumenSurfaceCacheSampling.ush).
//
// include하기 전에 파라미터 묶음이 Buffer<uint4> radiaCards와 Buffer<uint2> radiaPages를 선언해야 한다.
//
// 사용 예:
//   const RadiaPageLocation location = LocateRadiaCardPage(card, position.xy, false, inverseAtlasSize);
//   if (location.found) { ... } // location.atlasUv
#pragma once

#include "/Engine/Private/Radia/RadiaCardCommon.rsh"
#include "/Engine/Private/Radia/RadiaPageSampling.rsh"

// 카드 위의 한 점을 surface cache에서 읽을 자리다.
struct RadiaPageLocation {
    // 거짓이면 읽을 것이 없다(나머지는 0).
    bool found;
    // 읽는 페이지의 카드 페이지 번호다. 요청한 단계보다 거친 단계의 것일 수 있다.
    uint cardPage;
    // 이중선형 표본의 atlas UV다. 넷 모두 그 페이지 안의 texel이다.
    float2 atlasUv;
};

// position은 카드 평면 공간의 xy(cm)이고 카드 밖이면 가장자리로 자른다. finest면 가장 고운 단계부터 찾는다.
// card.visible이 참이어야 한다.
RadiaPageLocation LocateRadiaCardPage(RadiaCardData card, float2 position, bool finest, float2 inverseAtlasSize) {
    const float2 uv = RadiaCardUv(card, position);
    const uint2 pages = finest ? card.finestPages : card.basePages;
    const uint offset = finest ? card.finestPageOffset : card.basePageOffset;
    const uint2 requested = uint2(uv * float2(pages));
    const uint2 value = radiaPages.Load(offset + requested.y * pages.x + requested.x).xy;
    const uint2 level =
        uint2((value.x >> RadiaPageLevelXShift) & RadiaPageLevelMask, value.x >> RadiaPageLevelYShift);
    RadiaPageLocation location;
    location.found = level.x != 0u;
    location.cardPage = 0u;
    location.atlasUv = float2(0.0, 0.0);
    if (location.found) {
        // 표본 페이지는 더 거친 단계의 것일 수 있으므로 그 단계에서 페이지 안의 자리를 다시 구한다.
        const RadiaLevelTexel sampled = LocateInRadiaLevel(uv, level);
        const uint2 corner = uint2(value.x & RadiaPageSampleMask,
                                   (value.x >> RadiaPageSampleYShift) & RadiaPageSampleMask) *
                             RadiaSceneTileSize;
        location.cardPage = value.y;
        location.atlasUv = (float2(corner) + sampled.texel) * inverseAtlasSize;
    }

    return location;
}
