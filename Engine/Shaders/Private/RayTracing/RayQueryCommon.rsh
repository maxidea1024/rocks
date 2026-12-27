// 셰이더 안 광선 추적(ray query)의 공용 부분이다(Docs/Design/RayScene 3장). 쓰는 셰이더 타입은
// requiredFeatures에 ShaderFeatureRayQuery를 적는다. RayQuery를 바로 쓰지 않고 여기의 타입과
// 함수를 거친다: 후보 삼각형을 받는 규칙과 히트의 번호 뜻이 한곳에 있다.
//
// 사용 예(마스크 머티리얼은 부르는 쪽이 정한다):
//   SceneRayQuery query;
//   query.TraceRayInline(RayScene, RAY_FLAG_NONE, RayMaskOpaque, ray);
//   while (query.Proceed()) {
//       if (IsTriangleCandidate(query) && Accept(CandidateHit(query))) {
//           query.CommitNonOpaqueTriangleHit();
//       }
//   }
//   const RayHit hit = CommittedHit(query, ray);
#pragma once

#if !ROCKS_FEATURE_RAY_QUERY
#error "RayQueryCommon.rsh needs ShaderFeatureRayQuery in the shader type"
#endif

#define SceneRayQuery RayQuery<RAY_FLAG_NONE>

// 맞은(또는 후보) 삼각형이다. hit이 거짓이면 distance는 광선의 끝이고 나머지는 0이다.
struct RayHit {
    bool hit;
    float distance;
    // RayInstance의 id다(장면에서는 GPU Scene 행).
    uint instanceId;
    // RayInstance의 hitGroupOffset + 구획 번호다(장면에서는 RayGeometries의 자리).
    uint geometry;
    uint primitive;
    // 정점 1과 2의 무게다. 정점 0의 무게는 1 - x - y다.
    float2 barycentrics;
    // 광선 시작에서 보아 정점이 시계 방향이면 참이다(인스턴스의 flag가 뒤집을 수 있다).
    bool frontFace;
};

RayDesc MakeRay(float3 origin, float minDistance, float3 direction, float maxDistance) {
    RayDesc ray;
    ray.Origin = origin;
    ray.TMin = minDistance;
    ray.Direction = direction;
    ray.TMax = maxDistance;
    return ray;
}

// 처음 히트만 필요한 그림자 광선의 flag다.
#define ShadowRayFlags RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH

bool IsTriangleCandidate(SceneRayQuery query) {
    return query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE;
}

// 비불투명 삼각형 후보다. IsTriangleCandidate가 참일 때만 부른다. frontFace는 언제나 거짓이다: CandidateTriangleFrontFace의
// 값으로 갈라지면 D3D12 WARP가 틀린 쪽으로 간다. 장면의 후보는 RaySceneCommon.rsh의 IsRayCandidateFront로 앞뒤를 구한다.
RayHit CandidateHit(SceneRayQuery query) {
    RayHit result;
    result.hit = true;
    result.distance = query.CandidateTriangleRayT();
    result.instanceId = query.CandidateInstanceID();
    result.geometry = query.CandidateInstanceContributionToHitGroupIndex() +
                      query.CandidateGeometryIndex();
    result.primitive = query.CandidatePrimitiveIndex();
    result.barycentrics = query.CandidateTriangleBarycentrics();
    result.frontFace = false;
    return result;
}

// Proceed가 거짓을 돌려준 뒤의 결과다. ray는 추적한 광선이다(못 맞은 query의 거리는 Vulkan에서
// 정해지지 않으므로 광선의 끝을 쓴다).
RayHit CommittedHit(SceneRayQuery query, RayDesc ray) {
    RayHit result;
    result.hit = query.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    result.distance = ray.TMax;
    result.instanceId = 0u;
    result.geometry = 0u;
    result.primitive = 0u;
    result.barycentrics = float2(0.0, 0.0);
    result.frontFace = false;
    if (result.hit) {
        result.distance = query.CommittedRayT();
        result.instanceId = query.CommittedInstanceID();
        result.geometry = query.CommittedInstanceContributionToHitGroupIndex() +
                          query.CommittedGeometryIndex();
        result.primitive = query.CommittedPrimitiveIndex();
        result.barycentrics = query.CommittedTriangleBarycentrics();
        result.frontFace = query.CommittedTriangleFrontFace();
    }

    return result;
}
