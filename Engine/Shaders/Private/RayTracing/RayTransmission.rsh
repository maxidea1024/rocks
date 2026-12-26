// 그림자 광선이 지나간 빛의 비율이다(Docs/Design/RayScene 10.13.4절, UE TraceTransparentVisibilityRay). 불투명한 면은 막고,
// 반투명한 면은 투과 테이블의 색을 곱한다. 그림자를 드리우지 않는 구획은 보지 않는다.
//
// include하기 전에 RayTracing/RaySceneCommon.rsh의 자원을 선언해야 한다.
//
// 사용 예:
//   const float3 seen = TraceRayTransmission(MakeRay(start, 0.0, toLight, distance));
#pragma once

#include "/Engine/Private/RayTracing/RaySceneCommon.rsh"
#include "/Engine/Private/RayTracing/RayTransmissionTable.rsh"

// 테이블이 아직 없는 구획은 빛을 막지 않는다.
float3 RayTransmissionOf(uint4 geometry, uint primitive, float2 barycentrics) {
    const uint level = geometry.w >> RayOpacityLevelShift;
    float3 transmission = float3(1.0, 1.0, 1.0);
    if (level != 0u) {
        const uint subdivision = level - 1u;
        const uint cell = RayOpacityBitOf(barycentrics, subdivision);
        const uint first = (geometry.w & RayOpacityPlaceMask) * RayOpacityWordStep;
        const uint word = first + RayTransmissionWordOf(primitive, cell, subdivision);
        transmission = UnpackRayTransmission(rayTriangles.Load2(word * RayTriangleBytes));
    }

    return transmission;
}

float3 TraceRayTransmission(RayDesc ray) {
    float3 transmission = float3(1.0, 1.0, 1.0);
    // 하드웨어가 같은 후보를 두 번 알릴 수 있다.
    float lastDistance = -1.0;
    uint2 lastTriangle = uint2(RayHitNone, RayHitNone);
    SceneRayQuery query;
    query.TraceRayInline(rayScene, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, RayMaskAnyShadow, ray);
    while (query.Proceed()) {
        if (IsTriangleCandidate(query)) {
            const RayHit candidate = CandidateHit(query);
            const uint4 section = rayGeometries[candidate.geometry];
            if (AcceptsRaySection(section.y, RayMaskAnyShadow)) {
                if ((section.y & RayGeometryTranslucent) == 0u) {
                    if (RayOpacityBlocks(section, candidate.primitive, candidate.barycentrics)) {
                        query.CommitNonOpaqueTriangleHit();
                    }
                } else {
                    const uint2 place = uint2(candidate.geometry, candidate.primitive);
                    if (candidate.distance != lastDistance || any(place != lastTriangle)) {
                        lastDistance = candidate.distance;
                        lastTriangle = place;
                        transmission *=
                            RayTransmissionOf(section, candidate.primitive, candidate.barycentrics);
                        if (all(transmission <= 0.0)) {
                            query.Abort();
                        }
                    }
                }
            }
        }
    }

    return CommittedHit(query, ray).hit ? float3(0.0, 0.0, 0.0) : transmission;
}
