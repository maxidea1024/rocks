// 그림자 광선이 지나간 빛의 비율이다(Docs/Design/RayScene 10.13.4·10.14.5절, UE TraceTransparentVisibilityRay와 FakeCaustics).
// 불투명한 면은 막고, 반투명한 면은 투과 테이블의 값으로 줄인다. 그림자를 드리우지 않는 구획은 보지 않는다. 굴절하는 유리는
// 빛이 모이는 모양을 그릴 수 없으므로 거친 표면에 비친 빛만 지나게 한다.
//
// include하기 전에 RayTracing/RaySceneCommon.rsh의 자원을 선언해야 한다.
//
// 사용 예:
//   const float3 seen = TraceRayTransmission(MakeRay(start, 0.0, toLight, distance), surfaceRoughness);
#pragma once

#include "/Engine/Private/Math/UnitVectorEncoding.rsh"
#include "/Engine/Private/RayTracing/RaySceneCommon.rsh"
#include "/Engine/Private/RayTracing/RayTransmissionTable.rsh"
#include "/Engine/Private/Shading/ThinSlab.rsh"

// 면을 스치는 광선의 N·V의 하한이다.
static const float RayTransmissionMinimumCosine = 1.0e-3;

// 테이블이 아직 없는 구획은 빛을 막지 않는다.
RayTransmissionCell LoadRayTransmission(uint4 geometry, uint primitive, float2 barycentrics) {
    const uint level = geometry.w >> RayOpacityLevelShift;
    RayTransmissionCell cell = (RayTransmissionCell)0;
    cell.color = float3(1.0, 1.0, 1.0);
    if (level != 0u) {
        const uint subdivision = level - 1u;
        const uint number = RayOpacityBitOf(barycentrics, subdivision);
        const uint first = (geometry.w & RayOpacityPlaceMask) * RayOpacityWordStep;
        const uint word = first + RayTransmissionWordOf(primitive, number, subdivision);
        cell = UnpackRayTransmission(rayTriangles.Load2(word * RayTriangleBytes));
    }

    return cell;
}

// 유리 너머의 빛이 이 표면에 닿는 비율이다(UE FakeCausticsPathFactor).
float RayCausticShare(float glassRoughness, float surfaceRoughness) {
    return (1.0 - glassRoughness * glassRoughness) * saturate(surfaceRoughness - glassRoughness);
}

// 면 하나를 지난 비율이다. depth에는 속이 찬 유리 안의 광학적 두께를 더한다: 뒷면은 거기까지의 길이, 앞면은 그 음수다.
float3 RayTransmissionThrough(RayTransmissionCell cell, float NoV, float along, bool frontFace, float surfaceRoughness,
                              inout float3 depth) {
    float3 passed = cell.color;
    if (cell.kind == RaySurfaceKindSolid) {
        const float fresnel = lerp(cell.f0, saturate(50.0 * cell.f0), Pow5(1.0 - NoV));
        const float3 extinction = -log(max(cell.color, 1.0e-8)) / RayTransmissionDepth;
        depth += extinction * (frontFace ? -along : along);
        passed = (cell.glass * Square(1.0 - fresnel) * RayCausticShare(cell.roughness, surfaceRoughness)).xxx;
    } else if (cell.kind == RaySurfaceKindThin) {
        const float bent = cell.ior > 0.0 ? RayCausticShare(cell.roughness, surfaceRoughness) : 1.0;
        const ThinSlabWeights slab = ComputeThinSlab(cell.color, cell.f0.xxx, NoV, cell.ior);
        passed = cell.straight + cell.glass * bent * slab.transmitted;
    }

    return passed;
}

float CandidateNoV(SceneRayQuery query, uint4 geometry, uint primitive, float3 direction) {
    const uint encoded = rayTriangles.Load((geometry.x + primitive) * RayTriangleBytes);
    const float3 local = DequantizeOctahedral(uint2(encoded & 0xFFFFu, encoded >> 16u), 16u);
    const float3 normal = normalize(mul(local, (float3x3)query.CandidateWorldToObject3x4()));
    return clamp(abs(dot(normal, direction)), RayTransmissionMinimumCosine, 1.0);
}

// surfaceRoughness는 빛을 받는 표면의 거칠기다. 0이면 굴절하는 유리가 빛을 막는다.
float3 TraceRayTransmission(RayDesc ray, float surfaceRoughness) {
    float3 transmission = float3(1.0, 1.0, 1.0);
    float3 depth = float3(0.0, 0.0, 0.0);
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
                        const RayTransmissionCell cell =
                            LoadRayTransmission(section, candidate.primitive, candidate.barycentrics);
                        transmission *= RayTransmissionThrough(
                            cell, CandidateNoV(query, section, candidate.primitive, ray.Direction),
                            candidate.distance, candidate.frontFace, surfaceRoughness, depth);
                        if (all(transmission <= 0.0)) {
                            query.Abort();
                        }
                    }
                }
            }
        }
    }

    return CommittedHit(query, ray).hit ? float3(0.0, 0.0, 0.0) : transmission * exp(-max(depth, 0.0));
}
