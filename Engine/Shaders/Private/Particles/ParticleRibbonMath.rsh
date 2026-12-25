// ribbon 입자의 위치·기저·UV 식이다(Docs/Design/Renderer 53.13b절 FU13b — UE NiagaraRibbonVertexFactory.ush의
// CubicInterp·GetRibbonPositionIntermediates·GetVertexFactoryIntermediates). 자원과 view를 읽지 않는 순수 함수만
// 둔다: ParticleRibbon.rsh가 레코드와 view 값을 넣어 부르고, Sandbox probe(ParticleRibbonProbes.rsf)가 CPU 기준과
// 대조한다.
#pragma once

#include "/Engine/Private/Particles/ParticleSpriteMath.rsh"
#include "/Engine/Shared/ParticleRibbonRecordLayout.h"

// 구간의 위치 보간(Hermite)이다(UE CubicInterp). tangentScale은 두 점의 거리다.
float3 ParticleRibbonCubic(float3 point0, float3 tangent0, float3 point1, float3 tangent1, float alpha,
                           float tangentScale) {
    const float alpha2 = alpha * alpha;
    const float alpha3 = alpha2 * alpha;
    return (2.0 * alpha3 - 3.0 * alpha2 + 1.0) * point0 +
           (tangentScale * (alpha3 - 2.0 * alpha2 + alpha)) * tangent0 +
           (tangentScale * (alpha3 - alpha2)) * tangent1 + (3.0 * alpha2 - 2.0 * alpha3) * point1;
}

// 나눔 하나의 정점 번호를 모서리로 푼다. 사각형 하나가 정점 넷이다: 0 (시작, 첫 단면 정점), 1 (시작, 둘째), 2 (끝, 첫),
// 3 (끝, 둘째). flipPair번 사각형부터는 모서리를 돌려 대각선 방향을 바꾼다(UE FlipGeometryIndex — 감긴 방향은 같다).
struct ParticleRibbonCorner {
    uint slicePair;
    // 0이면 사각형의 첫 단면 정점, 1이면 둘째다.
    uint sliceSide;
    // 0이면 나눔의 시작, 1이면 끝이다.
    uint segmentEnd;
};

ParticleRibbonCorner ParticleRibbonCornerOf(uint vertexId, uint flipPair) {
    ParticleRibbonCorner result;
    result.slicePair = vertexId >> 2;
    const uint corner = vertexId & 3u;
    const uint4 rotated = uint4(1u, 3u, 0u, 2u);
    const uint chosen = result.slicePair >= flipPair ? rotated[corner] : corner;
    result.sliceSide = chosen & 1u;
    result.segmentEnd = chosen >> 1;
    return result;
}

// 단면을 펼치는 축이다. 모두 월드 벡터다.
struct ParticleRibbonBasis {
    // 단면의 x·y 축이다(UE GeoRight·GeoUp).
    float3 right;
    float3 up;
    // 비틀림까지 적용한 facing 축이다.
    float3 facing;
    // 리본 방향이다.
    float3 direction;
};

// facing(단위)과 리본 방향(단위)에서 축을 만든다. CustomSide면 facing 값이 리본의 옆 방향이다. twist는 라디안이다.
ParticleRibbonBasis ParticleRibbonAxes(uint facingMode, float3 facing, float3 direction, float twist) {
    const float3 zero = float3(0.0, 0.0, 0.0);
    const float3 side = ParticleSafeNormalizeOr(cross(facing, direction), zero);
    const bool customSide = facingMode == ParticleRibbonFacingCustomSide;
    const float3 right = customSide ? -facing : side;
    const float3 front = customSide ? side : facing;
    const float sine = sin(twist);
    const float cosine = cos(twist);
    ParticleRibbonBasis basis;
    basis.right = cosine * right + sine * front;
    basis.facing = cosine * front - sine * right;
    basis.direction = direction;
    basis.up = cross(direction, basis.right);
    return basis;
}

// 리본 중심선에서 단면 정점까지다.
float3 ParticleRibbonSliceOffset(ParticleRibbonBasis basis, float2 slicePosition, float width) {
    return (basis.right * slicePosition.x + basis.up * slicePosition.y) * width;
}

// 기저 행 [T, B, N]이다: T는 리본 방향, N은 단면 법선, B = N × T다. geometryNormals면 단면의 위쪽이 기준 법선이고
// 아니면 facing이다. flipToView면 카메라(toCamera) 반대쪽을 보는 법선을 뒤집는다.
float3x3 ParticleRibbonTangentToWorld(ParticleRibbonBasis basis, float2 sliceNormal, bool geometryNormals,
                                      bool flipToView, float3 toCamera) {
    const float3 front = geometryNormals ? basis.up : basis.facing;
    float3 normal = ParticleSafeNormalizeOr(front * sliceNormal.y + basis.right * sliceNormal.x, float3(0.0, 0.0, 1.0));
    normal = flipToView && dot(toCamera, normal) < 0.0 ? -normal : normal;
    return float3x3(basis.direction, cross(normal, basis.direction), normal);
}

// 분포 방식의 U다(배율·offset 전). uniform은 리본 시작부터 센 구간 수(실수), ribbonDistance는 리본 시작부터의 거리,
// distanceFromStart는 그 속성이다.
float ParticleRibbonDistributedU(uint mode, float uniformPosition, float ribbonDistance, float distanceFromStart,
                                 float distributionScale) {
    float value = ribbonDistance;
    value = mode == ParticleRibbonUniformDistribution ? uniformPosition : value;
    value = mode == ParticleRibbonTiledFromStartDistribution ? distanceFromStart : value;
    return value * distributionScale;
}
