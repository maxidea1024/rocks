// 광선 추적 장면에 광선을 쏘는 함수와 맞은 자리의 값이다(Docs/Design/RayScene 4.2절 — UE
// RayTracingHitGroupCommon.ush, LumenHardwareRayTracingCommon.ush의 inline 추적).
//
// include하기 전에 파라미터 묶음이 rayScene(TLAS), rayGeometries(구획 테이블), rayTriangles(삼각형 테이블)를 선언해야
// 한다. 광선의 시작은 view 카메라에 상대적인 world(cm)다.
//
// 사용 예:
//   const RayDesc ray = MakeRay(start, 0.0, direction, 1.0e5);
//   const RaySceneHit hit = TraceRayScene(ray, RAY_FLAG_NONE, RayMaskOpaque);
//   if (hit.found) { ... hit.normal, hit.sceneRow ... }
#pragma once

#define RAY_SCENE_COMMON 1

#include "/Engine/Private/Math/UnitVectorEncoding.rsh"
#include "/Engine/Private/RayTracing/RayOpacityTable.rsh"
#include "/Engine/Private/RayTracing/RayQueryCommon.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

#define RayMaskAnyShadow (RayMaskOpaqueShadow | RayMaskTranslucentShadow)

// 맞은 자리다. found가 거짓이면 distanceAlong은 광선의 끝이고 나머지는 0이다.
struct RaySceneHit {
    bool found;
    float distanceAlong;
    // GPU Scene 행이다.
    uint sceneRow;
    // 메시의 구획 번호와 RayGeometry* flag다.
    uint section;
    uint flags;
    // 삼각형 테이블의 자리다.
    uint triangleNumber;
    // 구획 테이블의 자리와 구획 안의 삼각형이다.
    uint geometry;
    uint primitive;
    float2 barycentrics;
    // 앞면 쪽을 보는 world 면 법선이다. 광선 쪽으로 돌리지 않는다.
    float3 normal;
    bool frontFace;
    // 인스턴스의 local 위치(cm)다.
    float3 localPosition;
};

// 비불투명 후보를 받을지 정한다. 인스턴스의 마스크는 구획들을 모은 것이라 구획마다 다시 본다.
bool AcceptsRaySection(uint flags, uint mask) {
    const uint paths = RayMaskCamera | RayMaskPathIndirect;
    uint wanted = RayMaskOpaque | RayMaskOpaqueShadow | RayMaskOpaqueReflection | paths;
    if ((flags & RayGeometryWater) != 0u) {
        wanted = paths;
    } else if ((flags & RayGeometryTranslucent) != 0u) {
        wanted = RayMaskTranslucent | RayMaskTranslucentShadow | paths;
    }

    const bool shadowOnly = (mask & ~RayMaskAnyShadow) == 0u;
    return (flags & RayGeometryHidden) == 0u && (mask & wanted) != 0u &&
           (!shadowOnly || (flags & RayGeometryCastShadow) != 0u);
}

// 마스크 머티리얼의 구멍이 아닌 자리인가다(8.2절). geometry는 구획 테이블의 값이다. 불투명도 테이블이 없는 구획은 구멍
// 없는 면이다. 반투명 구획의 자리에는 투과 테이블이 있다(RayTransmission.rsh).
bool RayOpacityBlocks(uint4 geometry, uint primitive, float2 barycentrics) {
    const uint level = geometry.w >> RayOpacityLevelShift;
    bool blocked = true;
    if (level != 0u && (geometry.y & RayGeometryMasked) != 0u) {
        const uint bit = RayOpacityBitOf(barycentrics, level);
        const uint first = (geometry.w & RayOpacityPlaceMask) * RayOpacityWordStep + (primitive << (2u * level - 5u));
        const uint word = rayTriangles.Load((first + (bit >> 5u)) * RayTriangleBytes);
        blocked = ((word >> (bit & 31u)) & 1u) != 0u;
    }

    return blocked;
}

// 삼각형의 local 면 법선이다. 앞면 쪽을 본다.
float3 LoadRayTriangleNormal(uint triangleNumber) {
    const uint encoded = rayTriangles.Load(triangleNumber * RayTriangleBytes);
    return DequantizeOctahedral(uint2(encoded & 0xFFFFu, encoded >> 16u), 16u);
}

// 광선이 후보의 앞면을 만나는가다. 물체 공간에서 정하므로 거울상 변환이어도 같다(RYD18).
bool IsRayCandidateFront(SceneRayQuery query, uint4 geometry, uint primitive) {
    return dot(LoadRayTriangleNormal(geometry.x + primitive), query.CandidateObjectRayDirection()) < 0.0;
}

// 뒷면을 지나치는 광선(RAY_FLAG_CULL_BACK_FACING_TRIANGLES)이 이 후보를 버리는가다. 양면 구획이 섞인 인스턴스는 하드웨어가
// 뒷면을 거르지 않으므로 한 면짜리 구획을 여기서 거른다(10.2절).
bool RaySectionCulled(SceneRayQuery query, uint4 geometry, uint primitive, uint rayFlags) {
    bool culled = false;
    if ((rayFlags & RAY_FLAG_CULL_BACK_FACING_TRIANGLES) != 0u && (geometry.y & RayGeometryTwoSided) == 0u) {
        culled = !IsRayCandidateFront(query, geometry, primitive);
    }

    return culled;
}

// 추적이 끝난 query가 맞은 자리다.
RaySceneHit CommittedRaySceneHit(SceneRayQuery query, RayDesc ray) {
    const RayHit committed = CommittedHit(query, ray);
    RaySceneHit hit;
    hit.found = committed.hit;
    hit.distanceAlong = committed.distance;
    hit.sceneRow = committed.instanceId;
    hit.section = 0u;
    hit.flags = 0u;
    hit.triangleNumber = 0u;
    hit.geometry = committed.geometry;
    hit.primitive = committed.primitive;
    hit.barycentrics = committed.barycentrics;
    hit.normal = float3(0.0, 0.0, 0.0);
    hit.frontFace = committed.frontFace;
    hit.localPosition = float3(0.0, 0.0, 0.0);
    if (committed.hit) {
        const uint4 geometry = rayGeometries[committed.geometry];
        hit.flags = geometry.y & RayGeometryFlagMask;
        hit.section = geometry.z;
        hit.triangleNumber = geometry.x + committed.primitive;
        const float3 local = LoadRayTriangleNormal(hit.triangleNumber);
        // 면 법선은 역행렬의 전치로 옮긴다. 거울상 변환에서도 바깥을 본다.
        const float3x4 worldToLocal = query.CommittedWorldToObject3x4();
        hit.normal = normalize(mul(local, (float3x3)worldToLocal));
        hit.localPosition = mul(worldToLocal, float4(ray.Origin + ray.Direction * committed.distance, 1.0));
    }

    return hit;
}

// mask는 RayMask*의 조합이다.
RaySceneHit TraceRayScene(RayDesc ray, uint rayFlags, uint mask) {
    SceneRayQuery query;
    query.TraceRayInline(rayScene, rayFlags, mask, ray);
    while (query.Proceed()) {
        if (IsTriangleCandidate(query)) {
            const RayHit candidate = CandidateHit(query);
            const uint4 section = rayGeometries[candidate.geometry];
            if (AcceptsRaySection(section.y, mask) &&
                !RaySectionCulled(query, section, candidate.primitive, rayFlags)) {
                if (RayOpacityBlocks(section, candidate.primitive, candidate.barycentrics)) {
                    query.CommitNonOpaqueTriangleHit();
                }
            }
        }
    }

    return CommittedRaySceneHit(query, ray);
}
