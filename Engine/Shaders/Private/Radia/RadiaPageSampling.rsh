// 카드 UV에서 surface cache 페이지 안의 texel을 찾는 식이다(Docs/Design/Renderer 37.5f절 4.2 — UE
// LumenSurfaceCacheSampling.ush). 자원을 쓰지 않는다.
//
// 사용 예:
//   const RadiaLevelTexel found = LocateInRadiaLevel(uv, level);
//   const uint page = firstPage + found.page.y * RadiaLevelPages(level).x + found.page.x;
//   const float2 atlasTexel = float2(pageCorner) + found.texel;
#pragma once

#include "/Engine/Shared/RadiaSceneLayout.h"

struct RadiaLevelTexel {
    // 단계 안의 페이지 좌표다.
    uint2 page;
    // 페이지의 왼쪽 위에서 잰 texel 좌표다. 이중선형 표본의 넷이 모두 그 페이지 안이다.
    float2 texel;
};

// 축마다의 단계(RadiaCardLevel levelX·levelY)가 나누는 페이지 수다.
uint2 RadiaLevelPages(uint2 level) {
    const uint2 extra = uint2(max(int2(level) - int(RadiaSceneSharedPageLevel), 0));
    return uint2(1u << extra.x, 1u << extra.y);
}

// uv는 카드 UV([0, 1))다.
RadiaLevelTexel LocateInRadiaLevel(float2 uv, uint2 level) {
    const float2 levelPages = float2(RadiaLevelPages(level));
    const uint2 inPage = min(level, RadiaSceneSharedPageLevel);
    const float2 pageSize = float2(uint2(1u << inPage.x, 1u << inPage.y));
    const float2 scaled = uv * levelPages;
    const float2 coordinate = floor(scaled);
    // 카드의 가장자리가 아닌 페이지 가장자리는 이웃 페이지와 반 texel씩 겹친다.
    const float2 lowBorder = 0.5 * float2(coordinate > 0.0);
    const float2 highBorder = 0.5 * float2(coordinate + 1.0 < levelPages);
    const float2 unclamped = (scaled - coordinate) * (pageSize - lowBorder - highBorder) + lowBorder;
    RadiaLevelTexel located;
    located.page = uint2(coordinate);
    // 1/512는 sub-texel 정밀도 때문에 페이지 밖의 texel을 모으지 않게 한다.
    located.texel = clamp(unclamped, 0.5, pageSize - 0.5 - 1.0 / 512.0);
    return located;
}
