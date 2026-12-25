// 전역 거리장의 표본이다(Docs/Design/Renderer 37.5c절 — UE GlobalDistanceFieldShared.ush). CPU 짝은
// Renderer/GlobalDistanceFieldSampling.h다.
//
// include하기 전에 파라미터 묶음이 아래 이름의 자원을 선언해야 한다:
//   Buffer<float4> globalDistanceFieldClipmaps;        머리와 clipmap마다의 상수
//   ByteAddressBuffer globalDistanceFieldPageTable;    page 표(page마다 word 하나)
//   Texture3D<float> globalDistanceFieldPageAtlas;     거리 page(샘플러 …Sampler는 bilinear clamp)
//   Texture3D<float> globalDistanceFieldCoverageAtlas; coverage page(같은 샘플러 규칙)
//   Texture3D<float> globalDistanceFieldMip;           clipmap마다의 거친 거리(같은 샘플러 규칙)
//
// 위치는 카메라에 상대적인 world(cm)다.
//
// 사용 예:
//   const float distance = DistanceToGlobalSurface(position);          // 가장 가까운 표면까지(cm)
//   const uint clipmap = GlobalDistanceFieldClipmapOf(position);
//   if (clipmap < GlobalDistanceFieldClipmapCount()) {
//       const float3 normal = GlobalDistanceFieldNormal(position, clipmap);
//   }
#pragma once

#include "/Engine/Shared/GlobalDistanceFieldLayout.h"

struct GlobalDistanceFieldClipmap {
    float3 center;
    float extent;
    // page 표를 감싸 읽는 시작이다.
    uint3 scroll;
    float voxelLength;
};

// 위치가 놓인 page다.
struct GlobalDistanceFieldPage {
    // page 번호와 atlas의 자리(page 단위), page 안의 위치(겹치지 않는 voxel 단위)다.
    uint number;
    uint3 atlasPage;
    float3 voxel;
    bool valid;
    // coverage가 1보다 작은 곳이 있다.
    bool partlyCovered;
};

uint GlobalDistanceFieldClipmapCount() {
    return uint(globalDistanceFieldClipmaps.Load(GlobalDistanceFieldHeadCounts).x);
}

// mip이 담는 폭의 배율(영향 반경 대비)이다.
float GlobalDistanceFieldMipFactor() {
    return globalDistanceFieldClipmaps.Load(GlobalDistanceFieldHeadCounts).w;
}

GlobalDistanceFieldClipmap LoadGlobalDistanceFieldClipmap(uint clipmap) {
    const uint base = GlobalDistanceFieldHeadFloat4Count + clipmap * GlobalDistanceFieldClipmapFloat4Count;
    const float4 center = globalDistanceFieldClipmaps.Load(base + GlobalDistanceFieldClipmapCenter);
    const float4 scroll = globalDistanceFieldClipmaps.Load(base + GlobalDistanceFieldClipmapScroll);
    GlobalDistanceFieldClipmap placed;
    placed.center = center.xyz;
    placed.extent = center.w;
    placed.scroll = uint3(scroll.xyz);
    placed.voxelLength = scroll.w;
    return placed;
}

// 거리를 담는 폭(cm)이다.
float GlobalDistanceFieldInfluenceRadius(GlobalDistanceFieldClipmap placed) {
    return placed.voxelLength * float(GlobalDistanceFieldInfluenceVoxels);
}

// 위치를 가장자리에서 반 voxel 넘게 안에 담는 가장 작은 clipmap이다. 없으면 clipmap 수다.
uint GlobalDistanceFieldClipmapOf(float3 position) {
    const uint count = GlobalDistanceFieldClipmapCount();
    uint found = count;
    [loop]
    for (uint clipmap = 0u; clipmap < count && found == count; ++clipmap) {
        const GlobalDistanceFieldClipmap placed = LoadGlobalDistanceFieldClipmap(clipmap);
        if (all(abs(position - placed.center) < placed.extent - 0.5 * placed.voxelLength)) {
            found = clipmap;
        }
    }

    return found;
}

// clipmap 밖의 위치는 가장자리로 자른다.
GlobalDistanceFieldPage LocateGlobalDistanceFieldPage(GlobalDistanceFieldClipmap placed, uint clipmap,
                                                      float3 position) {
    const float4 counts = globalDistanceFieldClipmaps.Load(GlobalDistanceFieldHeadCounts);
    const uint pages = uint(counts.y);
    const float3 pagePosition =
        clamp((position - placed.center + placed.extent) * (counts.y / (2.0 * placed.extent)), 0.0, counts.y);
    const uint3 page = min(uint3(pagePosition), pages - 1u);
    const uint3 wrapped = (page + placed.scroll) % pages;
    const uint slot = ((clipmap * pages + wrapped.z) * pages + wrapped.y) * pages + wrapped.x;
    const uint entry = globalDistanceFieldPageTable.Load((uint(counts.z) + slot) * 4u);
    const uint number = entry & GlobalDistanceFieldPageIndexMask;
    GlobalDistanceFieldPage result;
    result.number = number;
    result.atlasPage =
        uint3(number % GlobalDistanceFieldAtlasPagesPerAxis,
              number / GlobalDistanceFieldAtlasPagesPerAxis % GlobalDistanceFieldAtlasPagesPerAxis,
              number / (GlobalDistanceFieldAtlasPagesPerAxis * GlobalDistanceFieldAtlasPagesPerAxis));
    result.voxel = (pagePosition - float3(page)) * float(GlobalDistanceFieldUniquePageSize);
    result.valid = entry != GlobalDistanceFieldNoPage;
    result.partlyCovered = result.valid && (entry & GlobalDistanceFieldPageCoverageBit) != 0u;
    return result;
}

// page의 부호화한 거리(0–1, 0.5가 표면)다. page가 없으면 1이다.
float SampleGlobalDistanceFieldPage(GlobalDistanceFieldPage page) {
    float value = 1.0;
    if (page.valid) {
        const float3 scale = globalDistanceFieldClipmaps.Load(GlobalDistanceFieldHeadPageAtlas).xyz;
        const float3 texel = float3(page.atlasPage * GlobalDistanceFieldPageSize) + page.voxel + 0.5;
        value = globalDistanceFieldPageAtlas.SampleLevel(globalDistanceFieldPageAtlasSampler, texel * scale, 0.0);
    }

    return value;
}

// 가까운 표면이 두꺼운 것(1)인가 양면의 얇은 것뿐(0)인가다. 표면이 가깝지 않으면 1이다.
float SampleGlobalDistanceFieldCoverage(GlobalDistanceFieldPage page) {
    float value = 1.0;
    if (page.partlyCovered) {
        const float3 scale = globalDistanceFieldClipmaps.Load(GlobalDistanceFieldHeadCoverageAtlas).xyz;
        const float unit =
            float(GlobalDistanceFieldCoveragePageSize - 1u) / float(GlobalDistanceFieldUniquePageSize);
        const float3 texel = float3(page.atlasPage * GlobalDistanceFieldCoveragePageSize) + page.voxel * unit + 0.5;
        value = globalDistanceFieldCoverageAtlas.SampleLevel(globalDistanceFieldCoverageAtlasSampler,
                                                             texel * scale, 0.0);
    }

    return value;
}

// clipmap 하나에서 표면까지의 거리(cm)다. 안쪽이 음수이고 영향 반경으로 잘린다.
float SampleGlobalDistanceField(float3 position, uint clipmap) {
    const GlobalDistanceFieldClipmap placed = LoadGlobalDistanceFieldClipmap(clipmap);
    const GlobalDistanceFieldPage page = LocateGlobalDistanceFieldPage(placed, clipmap, position);
    return (SampleGlobalDistanceFieldPage(page) * 2.0 - 1.0) * GlobalDistanceFieldInfluenceRadius(placed);
}

// 거친 거리(cm)다. 영향 반경 × mip 배율로 잘린다.
float SampleGlobalDistanceFieldMip(float3 position, uint clipmap) {
    const GlobalDistanceFieldClipmap placed = LoadGlobalDistanceFieldClipmap(clipmap);
    const float count = float(GlobalDistanceFieldClipmapCount());
    const float resolution = globalDistanceFieldClipmaps.Load(GlobalDistanceFieldHeadPageAtlas).w;
    // 이웃 clipmap의 칸과 섞이지 않게 자른다.
    const float3 texel =
        clamp((position - placed.center + placed.extent) * (resolution / (2.0 * placed.extent)), 0.5,
              resolution - 0.5) +
        float3(0.0, 0.0, float(clipmap) * resolution);
    const float encoded = globalDistanceFieldMip.SampleLevel(
        globalDistanceFieldMipSampler, texel / float3(resolution, resolution, resolution * count), 0.0);
    return (encoded * 2.0 - 1.0) * GlobalDistanceFieldInfluenceRadius(placed) * GlobalDistanceFieldMipFactor();
}

// 가장 가까운 표면까지의 거리(cm)다. 가까운 clipmap에 표면이 없으면 더 넓은 것을 본다. 어디에도 없으면 마지막
// clipmap의 영향 반경이고, 모든 clipmap의 밖이면 0이다.
float DistanceToGlobalSurface(float3 position) {
    const uint count = GlobalDistanceFieldClipmapCount();
    float value = 0.0;
    bool found = false;
    [loop]
    for (uint clipmap = GlobalDistanceFieldClipmapOf(position); clipmap < count && !found; ++clipmap) {
        const GlobalDistanceFieldClipmap placed = LoadGlobalDistanceFieldClipmap(clipmap);
        const float encoded =
            SampleGlobalDistanceFieldPage(LocateGlobalDistanceFieldPage(placed, clipmap, position));
        value = (encoded * 2.0 - 1.0) * GlobalDistanceFieldInfluenceRadius(placed);
        found = encoded < 1.0;
    }

    return value;
}

// 반 voxel 차분의 기울기다(cm 차이 — 정규화하지 않는다). 표면 가까이에서만 뜻이 있다.
float3 GlobalDistanceFieldGradient(float3 position, uint clipmap) {
    const float offset = 0.5 * LoadGlobalDistanceFieldClipmap(clipmap).voxelLength;
    const float3 x = float3(offset, 0.0, 0.0);
    const float3 y = float3(0.0, offset, 0.0);
    const float3 z = float3(0.0, 0.0, offset);
    return float3(
        SampleGlobalDistanceField(position + x, clipmap) - SampleGlobalDistanceField(position - x, clipmap),
        SampleGlobalDistanceField(position + y, clipmap) - SampleGlobalDistanceField(position - y, clipmap),
        SampleGlobalDistanceField(position + z, clipmap) - SampleGlobalDistanceField(position - z, clipmap));
}

// 표면의 바깥을 향하는 방향이다. 기울기가 없으면 +Z다.
float3 GlobalDistanceFieldNormal(float3 position, uint clipmap) {
    const float3 gradient = GlobalDistanceFieldGradient(position, clipmap);
    const float squared = dot(gradient, gradient);
    const float3 up = float3(0.0, 0.0, 1.0);
    return squared > 0.0 ? gradient / sqrt(max(squared, 1.0e-20)) : up;
}
