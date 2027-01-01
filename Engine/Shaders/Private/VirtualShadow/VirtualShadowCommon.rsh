// 가상 그림자 맵의 자료를 풀고, 점이 어느 맵의 어느 texel을 읽는지 고른다(Docs/Design/VirtualShadows 2장). 페이지를
// 요청할 때와 읽을 때 같은 함수를 쓴다. 식의 CPU 쪽은 Renderer/VirtualShadowDetail.h다.
//
// include하기 전에 파라미터 묶음이 virtualShadowMaps를 선언하거나, 맵 자료의 이름을 VIRTUAL_SHADOW_MAPS로 정해야 한다.
// 위치는 모두 카메라에서 잰 값(translated world, cm)이다.
#pragma once

#include "/Engine/Shared/VirtualShadowPageLayout.h"
#include "/Engine/Private/Lighting/ForwardLightData.rsh"
#include "/Engine/Private/Shadow/PointShadowFace.rsh"

#ifndef VIRTUAL_SHADOW_MAPS
#define VIRTUAL_SHADOW_MAPS virtualShadowMaps
#endif

// 이보다 작은 값의 로그는 이 값의 로그로 한다. 0에서 무한대가 나오지 않게 한다.
static const float VirtualShadowMinLogInput = 1.0e-9;
// 어떤 단계보다도 또렷한 값이다. 단계를 제한하지 않는다.
static const int VirtualShadowAnyLevel = -1024;

// 맵 자료에서 페이지를 찾는 데 쓰는 칸들이다.
struct VirtualShadowPageMap {
    uint flags;
    uint table;
    uint pageFlags;
    uint mask;
    uint firstMip;
    int2 next;
    uint stepsLeft;
    // clipmap 단계다. 지역 광원에서는 뜻이 없다.
    int level;
    uint view;
};

// 맵의 투영이다. 원점은 카메라에서 잰 위치다.
struct VirtualShadowClipRows {
    float4 rows[4];
    float3 origin;
};

// 점을 맵 하나에 투영한 것이다.
struct VirtualShadowPoint {
    // mip 0의 texel이다(왼쪽 위가 0).
    float2 texel;
    // 맵의 깊이(가까울수록 크다)다.
    float depth;
    // 맵의 축으로 잰 광원에서의 거리(cm)다. 방향광은 1이다.
    float w;
    // 맵이 이 점을 담는가다. 거짓이면 다른 값은 뜻이 없다.
    bool inside;
};

// 점이 읽는 자리다.
struct VirtualShadowPlace {
    uint map;
    uint mip;
    // 그 mip의 texel이다(왼쪽 위가 0).
    float2 texel;
    // 맵의 깊이(가까울수록 크다)다.
    float depth;
    // 맵이 이 점을 담는가다. 거짓이면 그림자가 없다.
    bool inside;
};

VirtualShadowPageMap LoadVirtualShadowMap(uint map) {
    const uint base = map * VirtualShadowMapWords;
    const uint4 first = VIRTUAL_SHADOW_MAPS.Load4((base + VirtualShadowMapFlags) * 4u);
    const uint4 second = VIRTUAL_SHADOW_MAPS.Load4((base + VirtualShadowMapFirstMip) * 4u);
    VirtualShadowPageMap result;
    result.flags = first.x;
    result.table = first.y;
    result.pageFlags = first.z;
    result.mask = first.w;
    result.firstMip = second.x;
    result.next = asint(second.yz);
    result.stepsLeft = second.w;
    // 단계(VirtualShadowMapLevel)와 화면(VirtualShadowMapView)은 이어져 있다.
    const uint2 third = VIRTUAL_SHADOW_MAPS.Load2((base + VirtualShadowMapLevel) * 4u);
    result.level = asint(third.x);
    result.view = third.y;
    return result;
}

// 거친 페이지를 두는 맵인가다(3.4절). 지역 광원은 늘 마지막 mip에 둔다. CPU 쪽은 HasVirtualShadowCoarsePages다.
bool VirtualShadowHasCoarsePages(VirtualShadowPageMap map) {
    return (map.flags & VirtualShadowMapClipmap) == 0u || map.level >= int(VirtualShadowFirstCoarseStep) ||
           map.stepsLeft == 0u;
}

// 받는 곳 mask로 물체를 거르는 맵인가다. 거친 페이지가 있는 단계는 거르지 않는다. 화면의 표면이 아닌 곳(안개, 구름)이 어디든
// 읽기 때문이다(10.10절).
bool VirtualShadowCullsByMask(VirtualShadowPageMap map) {
    return map.mask != VirtualShadowNone && !VirtualShadowHasCoarsePages(map);
}

float LoadVirtualShadowMapFloat(uint map, uint word) {
    return asfloat(VIRTUAL_SHADOW_MAPS.Load((map * VirtualShadowMapWords + word) * 4u));
}

// mip부터 마지막 mip까지의 칸 수다.
uint VirtualShadowPyramidCells(uint mip) {
    return ((4u << (2u * (VirtualShadowMipCount - 1u - mip))) - 1u) / 3u;
}

// 맵 안에서 페이지의 칸이다. 표와 요청이 함께 쓴다.
uint VirtualShadowCellOf(uint firstMip, uint mip, uint2 page) {
    return VirtualShadowPyramidCells(firstMip) - VirtualShadowPyramidCells(mip) +
           page.y * (VirtualShadowMapPages >> mip) + page.x;
}

// mip의 플래그 피라미드가 시작하는 자리다. mip마다 자기 크기의 피라미드가 있다.
uint VirtualShadowFlagsStart(VirtualShadowPageMap map, uint mip) {
    uint start = map.pageFlags;
    [loop] for (uint before = map.firstMip; before < mip; ++before) {
        start += VirtualShadowPyramidCells(before);
    }

    return start;
}

VirtualShadowClipRows LoadVirtualShadowClipRows(uint map) {
    const uint base = map * VirtualShadowMapWords;
    const uint first = (base + VirtualShadowMapClipRows) * 4u;
    VirtualShadowClipRows result;
    result.rows[0] = asfloat(VIRTUAL_SHADOW_MAPS.Load4(first));
    result.rows[1] = asfloat(VIRTUAL_SHADOW_MAPS.Load4(first + 16u));
    result.rows[2] = asfloat(VIRTUAL_SHADOW_MAPS.Load4(first + 32u));
    result.rows[3] = asfloat(VIRTUAL_SHADOW_MAPS.Load4(first + 48u));
    result.origin = asfloat(VIRTUAL_SHADOW_MAPS.Load3((base + VirtualShadowMapOrigin) * 4u));
    return result;
}

// 정점 셰이더와 compute가 같은 정점에서 같은 bit를 얻어야 이웃 cluster 사이에 틈이 없다(12.3절). SPIR-V의 precise는 부르는
// 쪽에서 함수 안으로 이어지지 않으므로 여기에 적는다.
float4 VirtualShadowClipOf(VirtualShadowClipRows projection, float3 position) {
    precise const float3 local = position - projection.origin;
    precise const float4 clip = local.x * projection.rows[0] + local.y * projection.rows[1] +
                                local.z * projection.rows[2] + projection.rows[3];
    return clip;
}

// 점을 맵의 clip 좌표로 옮긴다.
float4 VirtualShadowClipOf(uint map, float3 position) {
    return VirtualShadowClipOf(LoadVirtualShadowClipRows(map), position);
}

VirtualShadowPoint ProjectToVirtualShadow(VirtualShadowClipRows projection, bool clipmap, float3 position) {
    const float4 clip = VirtualShadowClipOf(projection, position);
    VirtualShadowPoint result;
    // 원근은 clip.z가 가까운 면의 거리이고 clip.w가 광원에서의 깊이다. 가까운 면보다 앞은 맵에 없다.
    result.inside = clipmap || clip.w >= clip.z;
    result.w = result.inside ? clip.w : 1.0;
    result.texel = (float2(clip.x, -clip.y) / result.w * 0.5 + 0.5) * float(VirtualShadowMapTexels);
    result.depth = clip.z / result.w;
    result.inside = result.inside && all(result.texel >= 0.0) && all(result.texel < float(VirtualShadowMapTexels));
    return result;
}

// 방향광의 첫 맵에서, 카메라에서 distance(cm)만큼 떨어진 점이 읽는 단계까지의 수다. 원근 화면은 floor(log2(거리) + 치우침), 직교 화면은 화소 크기에 맞는
// 단계(floor(치우침))와 점을 담는 단계 가운데 성긴 쪽이다(2.2절). finestLevel보다 또렷한 단계는 고르지 않는다.
uint VirtualShadowClipmapStep(uint firstMap, uint stepsLeft, float distance, bool orthographicView, int finestLevel) {
    const float bias = LoadVirtualShadowMapFloat(firstMap, VirtualShadowMapBias);
    const int firstLevel =
        asint(VIRTUAL_SHADOW_MAPS.Load((firstMap * VirtualShadowMapWords + VirtualShadowMapLevel) * 4u));
    const float range = log2(max(distance, VirtualShadowMinLogInput));
    const int level = orthographicView ? max((int)floor(bias), (int)floor(range)) : (int)floor(range + bias);
    return (uint)clamp(max(level, finestLevel) - firstLevel, 0, (int)stepsLeft);
}

// 지역 광원의 맵에서 점이 읽는 mip이다. 화면 화소의 크기와 texel의 크기를 맞춘다(2.3절). pixelSize는 그 점에서 화면
// 화소 하나가 덮는 폭(cm)이다.
uint VirtualShadowLocalMip(uint map, uint firstMip, float lightDepth, float pixelSize) {
    const float texel = LoadVirtualShadowMapFloat(map, VirtualShadowMapTexelSize) * lightDepth;
    const float mip = log2(max(pixelSize / texel, VirtualShadowMinLogInput)) +
                      LoadVirtualShadowMapFloat(map, VirtualShadowMapBias);
    return (uint)clamp((int)floor(mip), (int)firstMip, (int)VirtualShadowMipCount - 1);
}

// 그 화면의 화소 하나가 화면 깊이 viewDepth(cm)에서 덮는 폭(cm)이다. first는 firstMap의 자료다.
float VirtualShadowPixelSizeAt(uint firstMap, VirtualShadowPageMap first, float viewDepth) {
    const bool orthographicView = (first.flags & VirtualShadowMapOrthographicView) != 0u;
    return LoadVirtualShadowMapFloat(firstMap, VirtualShadowMapPixelSize) * (orthographicView ? 1.0 : viewDepth);
}

// 점이 읽는 맵이다. 방향광의 단계는 화면의 카메라에서 잰 levelPosition의 거리로 고르고 finestLevel보다 또렷하지
// 않다. point와 rect의 면은 mapPosition으로 고른다. 맵 자료의 카메라와 화면의 카메라가 다를 수 있어 둘로 받는다(8.4절).
uint SelectVirtualShadowMap(uint firstMap, VirtualShadowPageMap first, uint lightKind, float3 levelPosition,
                            float3 mapPosition, int finestLevel) {
    uint map = firstMap;
    if ((first.flags & VirtualShadowMapClipmap) != 0u) {
        const bool orthographicView = (first.flags & VirtualShadowMapOrthographicView) != 0u;
        map += VirtualShadowClipmapStep(firstMap, first.stepsLeft, length(levelPosition), orthographicView,
                                        finestLevel);
    } else if (lightKind != ForwardLightKindSpot) {
        const uint origin = (firstMap * VirtualShadowMapWords + VirtualShadowMapOrigin) * 4u;
        map += PointShadowFace(mapPosition - asfloat(VIRTUAL_SHADOW_MAPS.Load3(origin)));
    }

    return map;
}

// 광원의 첫 맵 번호 firstMap에서 점이 읽는 자리를 고른다. lightKind는 ForwardLightKind*, viewDepth는 그 점의 화면
// 깊이(cm)다.
VirtualShadowPlace FindVirtualShadowPlace(uint firstMap, uint lightKind, float3 position, float viewDepth) {
    const VirtualShadowPageMap first = LoadVirtualShadowMap(firstMap);
    const bool clipmap = (first.flags & VirtualShadowMapClipmap) != 0u;
    VirtualShadowPlace place;
    place.map = SelectVirtualShadowMap(firstMap, first, lightKind, position, position, VirtualShadowAnyLevel);
    const VirtualShadowPoint found = ProjectToVirtualShadow(LoadVirtualShadowClipRows(place.map), clipmap, position);
    place.inside = found.inside;
    // 지역 광원의 맵들은 가장 또렷한 mip과 치우침이 같다.
    place.mip = clipmap ? 0u
                        : VirtualShadowLocalMip(firstMap, first.firstMip, found.w,
                                                VirtualShadowPixelSizeAt(firstMap, first, viewDepth));
    place.texel = found.texel / float(1u << place.mip);
    place.depth = found.depth;
    return place;
}
