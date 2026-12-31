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

// 맵 자료에서 페이지를 찾는 데 쓰는 칸들이다.
struct VirtualShadowPageMap {
    uint flags;
    uint table;
    uint pageFlags;
    uint mask;
    uint firstMip;
    int2 next;
    uint stepsLeft;
    uint view;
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
    result.view = VIRTUAL_SHADOW_MAPS.Load((base + VirtualShadowMapView) * 4u);
    return result;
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

// 점을 맵의 clip 좌표로 옮긴다.
float4 VirtualShadowClipOf(uint map, float3 position) {
    const uint base = map * VirtualShadowMapWords;
    const uint rows = (base + VirtualShadowMapClipRows) * 4u;
    const float3 local = position - asfloat(VIRTUAL_SHADOW_MAPS.Load3((base + VirtualShadowMapOrigin) * 4u));
    return local.x * asfloat(VIRTUAL_SHADOW_MAPS.Load4(rows)) +
           local.y * asfloat(VIRTUAL_SHADOW_MAPS.Load4(rows + 16u)) +
           local.z * asfloat(VIRTUAL_SHADOW_MAPS.Load4(rows + 32u)) +
           asfloat(VIRTUAL_SHADOW_MAPS.Load4(rows + 48u));
}

// 방향광의 첫 맵에서 점이 읽는 단계까지의 수다. 원근 화면은 floor(log2(거리) + 치우침), 직교 화면은 화소 크기에 맞는
// 단계(floor(치우침))와 점을 담는 단계 가운데 성긴 쪽이다(2.2절).
uint VirtualShadowClipmapStep(uint firstMap, uint stepsLeft, float3 position, bool orthographicView) {
    const float bias = LoadVirtualShadowMapFloat(firstMap, VirtualShadowMapBias);
    const int firstLevel =
        asint(VIRTUAL_SHADOW_MAPS.Load((firstMap * VirtualShadowMapWords + VirtualShadowMapLevel) * 4u));
    const float range = log2(max(length(position), VirtualShadowMinLogInput));
    const int level = orthographicView ? max((int)floor(bias), (int)floor(range)) : (int)floor(range + bias);
    return (uint)clamp(level - firstLevel, 0, (int)stepsLeft);
}

// 지역 광원의 맵에서 점이 읽는 mip이다. 화면 화소의 크기와 texel의 크기를 맞춘다(2.3절). pixelSize는 그 점에서 화면
// 화소 하나가 덮는 폭(cm)이다.
uint VirtualShadowLocalMip(uint map, uint firstMip, float lightDepth, float pixelSize) {
    const float texel = LoadVirtualShadowMapFloat(map, VirtualShadowMapTexelSize) * lightDepth;
    const float mip = log2(max(pixelSize / texel, VirtualShadowMinLogInput)) +
                      LoadVirtualShadowMapFloat(map, VirtualShadowMapBias);
    return (uint)clamp((int)floor(mip), (int)firstMip, (int)VirtualShadowMipCount - 1);
}

// 광원의 첫 맵 번호 firstMap에서 점이 읽는 자리를 고른다. lightKind는 ForwardLightKind*, viewDepth는 그 점의 화면
// 깊이(cm)다.
VirtualShadowPlace FindVirtualShadowPlace(uint firstMap, uint lightKind, float3 position, float viewDepth) {
    const VirtualShadowPageMap first = LoadVirtualShadowMap(firstMap);
    const bool clipmap = (first.flags & VirtualShadowMapClipmap) != 0u;
    const bool orthographicView = (first.flags & VirtualShadowMapOrthographicView) != 0u;
    const float pixelSize =
        LoadVirtualShadowMapFloat(firstMap, VirtualShadowMapPixelSize) * (orthographicView ? 1.0 : viewDepth);
    VirtualShadowPlace place;
    place.map = firstMap;
    if (clipmap) {
        place.map += VirtualShadowClipmapStep(firstMap, first.stepsLeft, position, orthographicView);
    } else if (lightKind != ForwardLightKindSpot) {
        const uint origin = (firstMap * VirtualShadowMapWords + VirtualShadowMapOrigin) * 4u;
        place.map += PointShadowFace(position - asfloat(VIRTUAL_SHADOW_MAPS.Load3(origin)));
    }

    const float4 clip = VirtualShadowClipOf(place.map, position);
    // 원근은 clip.z가 가까운 면의 거리이고 clip.w가 광원에서의 깊이다. 가까운 면보다 앞은 맵에 없다.
    place.inside = clipmap || clip.w >= clip.z;
    const float w = place.inside ? clip.w : 1.0;
    const float2 texel = (float2(clip.x, -clip.y) / w * 0.5 + 0.5) * float(VirtualShadowMapTexels);
    place.inside = place.inside && all(texel >= 0.0) && all(texel < float(VirtualShadowMapTexels));
    // 지역 광원의 맵들은 가장 또렷한 mip과 치우침이 같다.
    place.mip = clipmap ? 0u : VirtualShadowLocalMip(firstMap, first.firstMip, w, pixelSize);
    place.texel = texel / float(1u << place.mip);
    place.depth = clip.z / w;
    return place;
}
