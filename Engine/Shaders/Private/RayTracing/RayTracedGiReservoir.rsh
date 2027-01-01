// 광선 추적 GI의 표본 하나다(Docs/Design/RayScene 9.3.3절, 배치는 Shared/RaySceneLayout.h). 여러 광선 가운데 고른 하나와, 그것이
// 대표하는 광선의 수를 담는다. 자원을 읽지 않는다.
//
// 표본의 빛 L이 방향 d에서 올 때 조도의 추정은 L × W × max(dot(N, d), 0)이다.
//
// 사용 예(표본 둘 가운데 하나를 고르기):
//   GiReservoirChoice choice = StartGiReservoirChoice(first);
//   ConsiderGiReservoir(choice, first, RayTracedGiTarget(surface, first), 1.0, random.x);
//   ConsiderGiReservoir(choice, second, RayTracedGiTarget(surface, second), jacobian, random.y);
//   const GiReservoir kept = FinishGiReservoirChoice(choice, first.count + second.count);
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Math/BitPacking.rsh"
#include "/Engine/Private/Math/UnitVectorEncoding.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

struct GiReservoir {
    // 표면에서 표본 쪽의 단위 벡터다.
    float3 direction;
    // 맞은 면의 법선이다. 빗나간 표본은 방향의 반대다.
    float3 hitNormal;
    // 맞은 거리(cm)다. 빗나갔으면 RayTracedGiMissDistance다.
    float hitDistance;
    // 노출을 곱한 빛이다.
    float3 radiance;
    // 대표하는 광선의 수(M)와 무게(W)다.
    float count;
    float weight;
};

GiReservoir EmptyGiReservoir() {
    GiReservoir reservoir;
    reservoir.direction = float3(0.0, 0.0, 1.0);
    reservoir.hitNormal = float3(0.0, 0.0, -1.0);
    reservoir.hitDistance = RayTracedGiMissDistance;
    reservoir.radiance = float3(0.0, 0.0, 0.0);
    reservoir.count = 0.0;
    reservoir.weight = 0.0;
    return reservoir;
}

bool GiReservoirMissed(GiReservoir reservoir) {
    return reservoir.hitDistance >= RayTracedGiMissDistance;
}

float GiReservoirBrightness(GiReservoir reservoir) {
    return Luminance(reservoir.radiance);
}

uint4 EncodeGiReservoir(GiReservoir reservoir) {
    const uint2 direction = QuantizeOctahedral(reservoir.direction, 16u);
    const uint2 normal = QuantizeOctahedral(reservoir.hitNormal, 16u);
    return uint4(direction.x | (direction.y << 16u), normal.x | (normal.y << 16u),
                 PackHalf2(float2(reservoir.hitDistance, reservoir.count)), asuint(reservoir.weight));
}

GiReservoir DecodeGiReservoir(uint4 stored, float3 radiance) {
    const float2 values = UnpackHalf2(stored.z);
    GiReservoir reservoir;
    reservoir.direction = DequantizeOctahedral(uint2(stored.x & 0xFFFFu, stored.x >> 16u), 16u);
    reservoir.hitNormal = DequantizeOctahedral(uint2(stored.y & 0xFFFFu, stored.y >> 16u), 16u);
    reservoir.hitDistance = values.x;
    reservoir.radiance = radiance;
    reservoir.count = values.y;
    reservoir.weight = asfloat(stored.w);
    return reservoir;
}

// ---- 여러 표본 가운데 하나 고르기 ----

struct GiReservoirChoice {
    GiReservoir chosen;
    // 고른 표본의 기준이다.
    float target;
    float sum;
    bool found;
};

// dark는 고른 표본이 없을 때(모두 어두울 때) 남기는 표본이다. 무게는 0이지만 방향은 표면이 만들 수 있는 것이어야 다음
// 프레임이 그 센 수를 잃지 않는다.
GiReservoirChoice StartGiReservoirChoice(GiReservoir dark) {
    GiReservoirChoice choice;
    choice.chosen = dark;
    choice.target = 0.0;
    choice.sum = 0.0;
    choice.found = false;
    return choice;
}

// target은 이 픽셀에서 본 기준이고, jacobian은 표본의 입체각이 이 픽셀에서 달라지는 비율이다. 고르면 참이다. random은 0 이상
// 1 미만이다.
bool ConsiderGiReservoir(inout GiReservoirChoice choice, GiReservoir candidate, float target, float jacobian,
                         float random) {
    const float share = target * jacobian * candidate.weight * candidate.count;
    bool taken = false;
    if (share > 0.0) {
        choice.sum += share;
        taken = random * choice.sum < share;
        if (taken) {
            choice.chosen = candidate;
            choice.target = target;
            choice.found = true;
        }
    }

    return taken;
}

// count는 고른 표본을 만들 수 있던 광선의 수다. 결과의 센 수도 이것이다.
GiReservoir FinishGiReservoirChoice(GiReservoirChoice choice, float count) {
    GiReservoir kept = choice.chosen;
    kept.count = count;
    kept.weight = choice.found ? choice.sum / max(choice.target * count, 1.0e-20) : 0.0;
    return kept;
}

// 점 to에서 다시 본 표본의 입체각이 점 from에서 보던 것의 몇 배인가다. 둘은 맞은 자리에서 표면으로 가는 벡터다. 지나치게 크거나
// 작으면 0이다. 그런 표본은 쓰지 않는다(자르면 밝기가 치우친다).
float GiReservoirJacobian(float3 hitNormal, float3 from, float3 to) {
    const float fromSquared = max(dot(from, from), 1.0e-4);
    const float toSquared = max(dot(to, to), 1.0e-4);
    const float fromCosine = abs(dot(hitNormal, from)) / sqrt(fromSquared);
    const float toCosine = abs(dot(hitNormal, to)) / sqrt(toSquared);
    const float ratio = (toCosine * fromSquared) / max(fromCosine * toSquared, 1.0e-6);
    return ratio >= 0.1 && ratio <= 10.0 ? ratio : 0.0;
}
