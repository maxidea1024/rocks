// 광선 추적 GI의 CS들이 함께 쓰는 함수다(Docs/Design/RayScene 9.3절). 파라미터 묶음은 Radia 화면 probe의 것(RadiaProbe)이다.
// "texel"은 광선 하나의 자리, "픽셀"은 view 사각형 안의 좌표다. 위치는 카메라에 상대적인 world(cm)다.
//
// root 상수 RadiaProbeRoot는 probeControl.y(RadiaProbeFlag*)만 Radia와 같고 나머지는 이 뜻이다: probeGrid = (표본 텍스처의 폭,
// 높이, texel 한 변의 픽셀 수, 이웃 표본의 수), probeTrace = (RayTracedGi* flag, 되풀이 번호, 지난 표본의 프레임 번호, 프레임 번호), probeField =
// (광선이 맞기 시작하는 거리(cm), 장면을 담은 구의 반지름(cm), 광선의 길이(cm), 시작을 법선 쪽으로 띄우는 거리(cm))다.
// probeScreen은 CS마다 다르다.
#pragma once

#include "/Engine/Private/Math/IntegerHash.rsh"
#include "/Engine/Private/Math/LowDiscrepancy.rsh"
#include "/Engine/Private/Math/RandomNumbers.rsh"
#include "/Engine/Private/Math/SampleWarping.rsh"
#include "/Engine/Private/Math/VectorMath.rsh"
#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"
#include "/Engine/Private/Radia/RadiaProbeSurface.rsh"
#include "/Engine/Private/Radia/RadiaShortRangeOcclusion.rsh"
#include "/Engine/Private/RayTracing/RayTracedGiReservoir.rsh"

// 이웃을 놓는 나선이 한 걸음에 도는 각(라디안, 황금각)이다.
static const float RayTracedGiSpiralStep = 2.39996322972865;

bool RayTracedGiHas(uint flag) {
    return (RadiaProbeRoot.probeTrace.x & flag) != 0u;
}

bool RayTracedGiFits(uint2 texel) {
    return all(texel < RadiaProbeRoot.probeGrid.xy);
}

uint RayTracedGiFrame() {
    return RadiaProbeRoot.probeTrace.w;
}

// 광선 버퍼의 자리다.
uint RayTracedGiSlot(uint2 texel) {
    return texel.y * RadiaProbeRoot.probeGrid.x + texel.x;
}

// texel이 frame 번째 프레임에 보는 픽셀이다.
uint2 RayTracedGiPixelAt(uint2 texel, uint frame) {
    const uint scale = RadiaProbeRoot.probeGrid.z;
    const uint2 pixel = scale > 1u ? texel * scale + RadiaOcclusionJitter(texel, frame) : texel;
    return min(pixel, uint2(renderSize) - 1u);
}

// texel이 이번 프레임에 보는 픽셀이다.
uint2 RayTracedGiPixel(uint2 texel) {
    return RayTracedGiPixelAt(texel, RayTracedGiFrame());
}

// texel과 salt마다 다른 난수의 씨다. 프레임은 SobolOwen2D의 번호로 넣는다.
uint RayTracedGiSeed(uint2 texel, uint salt) {
    return HashCombine(HashCombine(HashMix32(texel.x + 1u), texel.y), salt);
}

// texel이 쏘는 광선의 방향이다. 고르는 CS와 표본을 만드는 CS가 같은 값을 구한다.
float3 RayTracedGiDirection(uint2 texel, RadiaProbeSurface surface) {
    const float2 random = SobolOwen2D(RayTracedGiFrame(), RayTracedGiSeed(texel, 0u));
    float3 direction = UniformSphere(random);
    if (!surface.foliage) {
        float3 tangent;
        float3 bitangent;
        BuildOrthonormalBasis(surface.normal, tangent, bitangent);
        const float3 local = UniformHemisphere(random);
        direction = local.x * tangent + local.y * bitangent + local.z * surface.normal;
    }

    return normalize(direction);
}

// 그 방향을 고른 확률의 역수다.
float RayTracedGiInversePdf(RadiaProbeSurface surface) {
    return surface.foliage ? 2.0 * TwoPi : TwoPi;
}

// 표면이 이 방향의 표본을 만들 수 있는가다.
bool RayTracedGiCovers(RadiaProbeSurface surface, float3 direction) {
    return surface.foliage || dot(surface.normal, direction) > 0.0;
}

// 표본이 맞은 자리다. 빗나간 표본에는 뜻이 없다.
float3 RayTracedGiHitPosition(RadiaProbeSurface surface, GiReservoir reservoir) {
    return surface.position + reservoir.direction * reservoir.hitDistance;
}

// other가 surface의 평면에서 떨어진 거리 ÷ 깊이다.
float RayTracedGiPlaneDistance(RadiaProbeSurface surface, float3 other) {
    return abs(dot(other - surface.position, surface.normal)) / max(surface.depth, 1.0);
}

// 원판을 고르게 채우는 나선의 index번째 점(반지름 1)이다. turn은 돌리는 각(라디안)이다.
float2 RayTracedGiSpiral(uint index, uint count, float turn) {
    const float angle = float(index) * RayTracedGiSpiralStep + turn;
    return float2(cos(angle), sin(angle)) * sqrt((float(index) + 0.5) / float(max(count, 1u)));
}
