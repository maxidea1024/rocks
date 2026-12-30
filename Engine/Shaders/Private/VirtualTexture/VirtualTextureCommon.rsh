// 가상 텍스처를 읽는 공통 함수다(Docs/Design/VirtualTexture 7.3절 — UE VirtualTextureCommon.ush). 세계 위치에서 UV를 구하는 일과
// layer의 값을 푸는 일은 부르는 쪽이 한다. 여기서는 UV와 그 미분을 받아 풀 텍스처의 자리를 낸다.
//
// 사용 예:
//   const VirtualTextureLookup lookup = MakeVirtualTextureLookup(constants[0], constants[1], constants[2]);
//   if (lookup.enabled) {
//       const float level = VirtualTextureLevel(lookup, dxUv, dyUv) + noise;
//       const VirtualTexturePageSample page =
//           LoadVirtualTexturePage(pageTable, lookup, uv, dxUv, dyUv, VirtualTextureLevelIndex(lookup, level));
//       if (page.valid) {
//           color = layer.SampleGrad(layerSampler, page.uv, page.dx, page.dy);
//       }
//   }
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Shared/VirtualTextureLayout.h"

// 1보다 작은 가장 큰 float다. 아주 작은 음수의 frac은 1로 반올림된다.
static const float VirtualTextureBelowOne = 0.99999994;

// C++ VirtualTextureLookupConstants(Renderer/VirtualTextureSampling.h)를 푼 것이다.
struct VirtualTextureLookup {
    // level 0의 페이지 수다.
    float2 pages;
    uint maxLevel;
    // 풀이 모자랄 때와 설정이 더하는 값이다.
    float mipBias;
    float tileSize;
    // 풀에서 타일 사이의 간격이다(타일 크기 + 테두리 × 2).
    float paddedTileSize;
    uint space;
    bool enabled;
    // 풀 텍스처 크기의 역수다.
    float2 poolTexelSize;
    float maxAnisotropy;
    // 칸 하나의 level 수다. 칸으로 나누지 않으면 0이다(VirtualTextureAdaptive.rsh).
    uint cellLevels;
};

// 페이지 하나를 찾은 결과다. valid가 거짓이면 나머지를 쓰지 않는다.
struct VirtualTexturePageSample {
    // 풀 텍스처의 UV와 화면 미분이다.
    float2 uv;
    float2 dx;
    float2 dy;
    // 찾은 페이지 안의 자리([0, 1))다.
    float2 offset;
    // 찾은 페이지의 level이다. 요청한 level이 없으면 그보다 크다.
    uint level;
    bool valid;
};

VirtualTextureLookup MakeVirtualTextureLookup(float4 pages, float4 tile, float4 pool) {
    VirtualTextureLookup lookup;
    lookup.pages = pages.xy;
    lookup.maxLevel = uint(pages.z);
    lookup.mipBias = pages.w;
    lookup.tileSize = tile.x;
    lookup.paddedTileSize = tile.y;
    lookup.space = uint(tile.z);
    lookup.enabled = tile.w > 0.0;
    lookup.poolTexelSize = pool.xy;
    lookup.maxAnisotropy = pool.z;
    lookup.cellLevels = uint(pool.w);
    return lookup;
}

// 가장자리에서 가상 텍스처 안쪽 반 texel로 자른다(Clamp 주소 방식).
float2 ClampVirtualTextureUv(VirtualTextureLookup lookup, float2 uv) {
    const float2 halfTexel = 0.5 / (lookup.pages * lookup.tileSize);
    return clamp(uv, halfTexel, 1.0 - halfTexel);
}

// UV 미분에서 구한 level이다. 자르지 않은 실수이고 bias를 더했다. 짧은 쪽 변화량을 쓰되 긴 쪽을 상한으로
// 나눈 것보다 작게 하지 않는다. 샘플러가 비등방이 아니어도 이렇게 골라야 비스듬한 면이 보통 텍스처만큼 선명하다.
float VirtualTextureLevel(VirtualTextureLookup lookup, float2 dxUv, float2 dyUv) {
    const float2 texels = lookup.pages * lookup.tileSize;
    const float2 dx = dxUv * texels;
    const float2 dy = dyUv * texels;
    const float lengthX = dot(dx, dx);
    const float lengthY = dot(dy, dy);
    const float longest = max(lengthX, lengthY);
    const float shortest = min(lengthX, lengthY);
    const float footprint =
        lookup.maxAnisotropy > 1.0 ? max(shortest, longest / (lookup.maxAnisotropy * lookup.maxAnisotropy)) : longest;
    // 미분이 0이면 가장 자세한 level이다. 하한은 그보다 훨씬 자세한 값이다.
    return 0.5 * log2(max(footprint, 1e-12)) + lookup.mipBias;
}

// 자르지 않은 level에서 읽을 level의 번호를 고른다.
uint VirtualTextureLevelIndex(VirtualTextureLookup lookup, float level) {
    return uint(clamp(floor(level), 0.0, float(lookup.maxLevel)));
}

// 그 level에서 uv가 놓인 페이지다. uv는 [0, 1) 안이다.
uint2 VirtualTexturePageOf(VirtualTextureLookup lookup, float2 uv, uint level) {
    return uint2(uv * lookup.pages) >> level;
}

// 피드백에 적는 요청이다(3.1절).
uint VirtualTextureRequestAt(VirtualTextureLookup lookup, float2 uv, uint level) {
    const uint2 page = VirtualTexturePageOf(lookup, uv, level);
    return page.x | (page.y << VirtualTextureRequestCoordinateBits) |
           ((level + VirtualTextureRequestLevelBias) << VirtualTextureRequestLevelShift) |
           (lookup.space << VirtualTextureRequestSpaceShift);
}

uint VirtualTextureEntryLevel(uint entry) {
    return (entry >> VirtualTextureEntryLevelShift) & VirtualTextureEntryLevelMask;
}

// 페이지 테이블의 값으로 풀의 자리를 낸다. offset은 그 값의 페이지 안의 자리다.
VirtualTexturePageSample MakeVirtualTexturePageSample(VirtualTextureLookup lookup, uint entry, float2 offset,
                                                      float2 dxUv, float2 dyUv) {
    const float2 tile =
        float2(uint2(entry, entry >> VirtualTextureEntryTileBits) & VirtualTextureEntryTileMask);
    const uint level = VirtualTextureEntryLevel(entry);
    const float2 pagesAtLevel = lookup.pages / float(1u << level);
    const float border = 0.5 * (lookup.paddedTileSize - lookup.tileSize);
    const float2 texel = tile * lookup.paddedTileSize + border + offset * lookup.tileSize;
    float2 dx = dxUv * pagesAtLevel * lookup.tileSize;
    float2 dy = dyUv * pagesAtLevel * lookup.tileSize;
    // 비등방 표본은 중심에서 긴 쪽의 절반까지 나간다. 테두리를 넘으면 옆 타일이 섞인다. bilinear가 쓰는 한 texel을 뺀다.
    const float reach = max(2.0 * (border - 1.0), 1.0);
    dx *= min(1.0, reach / max(length(dx), 1e-6));
    dy *= min(1.0, reach / max(length(dy), 1e-6));
    VirtualTexturePageSample result;
    result.uv = texel * lookup.poolTexelSize;
    result.dx = dx * lookup.poolTexelSize;
    result.dy = dy * lookup.poolTexelSize;
    result.offset = offset;
    result.level = level;
    result.valid = entry != 0u;
    return result;
}

// level의 페이지를 찾는다. 없으면 가장 가까운 조상을 쓴다. 그마저 없으면 valid가 거짓이다.
VirtualTexturePageSample LoadVirtualTexturePage(Texture2D<uint> pageTable, VirtualTextureLookup lookup, float2 uv,
                                                float2 dxUv, float2 dyUv, uint level) {
    const uint entry = pageTable.Load(int3(int2(VirtualTexturePageOf(lookup, uv, level)), int(level)));
    // 찾은 페이지의 level에서 다시 센 자리다.
    const float2 offset = frac(uv * (lookup.pages / float(1u << VirtualTextureEntryLevel(entry))));
    return MakeVirtualTexturePageSample(lookup, entry, offset, dxUv, dyUv);
}
