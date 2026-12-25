// 장면 거리장 객체의 경계와 플래그만 읽는다(Docs/Design/Renderer 37.5b절 3.4). 객체 전체를 읽는
// LoadDistanceFieldObject(DistanceFieldSceneCommon.rsh)보다 싸서 객체를 거를 때 쓴다.
//
// include하기 전에 파라미터 묶음이 Buffer<float4> distanceFieldObjects를 선언해야 한다.
#pragma once

#include "/Engine/Shared/DistanceFieldSceneLayout.h"

struct DistanceFieldObjectBounds {
    float3 centerHigh;
    float3 centerLow;
    uint flags;
    // 경계 구 반지름과 world AABB 반 크기(cm)다.
    float radius;
    float3 extent;
};

DistanceFieldObjectBounds LoadDistanceFieldObjectBounds(uint index) {
    const uint base = index * DistanceFieldObjectFloat4Count;
    const float4 centerHigh = distanceFieldObjects.Load(base + DistanceFieldObjectCenterHigh);
    const float4 centerLow = distanceFieldObjects.Load(base + DistanceFieldObjectCenterLow);
    DistanceFieldObjectBounds bounds;
    bounds.centerHigh = centerHigh.xyz;
    bounds.centerLow = centerLow.xyz;
    bounds.flags = uint(centerHigh.w);
    bounds.radius = centerLow.w;
    bounds.extent = distanceFieldObjects.Load(base + DistanceFieldObjectExtent).xyz;
    return bounds;
}
