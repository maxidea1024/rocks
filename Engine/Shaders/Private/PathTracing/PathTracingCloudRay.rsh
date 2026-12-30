// 구름에 가릴 수 있는 빛의 기록이다(Docs/Design/RayScene 13.9절, 배치는 Shared/RaySceneLayout.h PathCloudRayBytes). 비추는 CS가
// 적고, 구름 머티리얼의 CS가 히트의 자리에서 구름을 지난 비율을 곱해 빛에 더한다. 광선마다 둘이다: 고른 광원과 다음 방향의 광원.
//
// include하기 전에 PathTracingRoot를 선언해야 한다. 자리는 pathTracingLights 버퍼에서 모든 빛과 안내의 뒤다.
//
// 사용 예:
//   StorePathCloudRay(pathTracingLightsOutput, slot, 0u, ray);
//   const PathCloudLight ray = LoadPathCloudRay(pathTracingLightsOutput, slot, 0u);
//   if (any(ray.light > 0.0)) { ... }
#pragma once

#include "/Engine/Private/Math/UnitVectorEncoding.rsh"
#include "/Engine/Private/PathTracing/PathTracingCommon.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

// 구름의 그림자를 걷는 난수의 씨앗에서, 기록할 광원을 고르는 데 쓰는 자리의 시작이다. 기록 number의 걸음은
// number * PathCloudWalkSeed에서 시작한다.
static const uint PathCloudWalkSeed = 1u << 24u;
static const uint PathCloudChoiceSeed = 1u << 30u;

struct PathCloudLight {
    // 광원으로 가는 방향과 거리(cm)다.
    float3 direction;
    float reach;
    // 경로의 무게와 구름이 아닌 것의 가림을 이미 곱한 빛이다. 0이면 기록이 없다.
    float3 light;
    // 구름의 소멸에 곱하는 배수다(PathPhase::cloudShadow).
    float factor;
    // 빛의 상한(LimitPathLight)을 구름을 지난 뒤에 적용한다.
    bool limited;
};

uint PathCloudRayAddress(uint slot, uint number) {
    const uint guides = PathTracingHas(PathTracingGuides) ? PathTracingGuideBytes : 0u;
    return PathTracingRoot.pathTracingState.y * (PathTracingLightBytes + guides) +
           (slot * PathCloudRays + number) * PathCloudRayBytes;
}

PathCloudLight NoPathCloudLight() {
    PathCloudLight ray;
    ray.direction = float3(0.0, 0.0, 1.0);
    ray.reach = 0.0;
    ray.light = float3(0.0, 0.0, 0.0);
    ray.factor = 1.0;
    ray.limited = false;
    return ray;
}

void StorePathCloudRay(RWByteAddressBuffer output, uint slot, uint number, PathCloudLight ray) {
    const uint2 direction = QuantizeOctahedral(ray.direction, 16u);
    const uint address = PathCloudRayAddress(slot, number);
    output.Store3(address, uint3(direction.x | (direction.y << 16u), asuint(ray.reach), asuint(ray.light.x)));
    // 배수는 음수가 아니므로 부호에 limited를 담는다.
    output.Store3(address + 12u, uint3(asuint(ray.light.yz), asuint(ray.limited ? -ray.factor : ray.factor)));
}

PathCloudLight LoadPathCloudRay(RWByteAddressBuffer source, uint slot, uint number) {
    const uint address = PathCloudRayAddress(slot, number);
    const uint3 first = source.Load3(address);
    const uint3 second = source.Load3(address + 12u);
    PathCloudLight ray;
    ray.direction = DequantizeOctahedral(uint2(first.x & 0xFFFFu, first.x >> 16u), 16u);
    ray.reach = asfloat(first.y);
    ray.light = float3(asfloat(first.z), asfloat(second.xy));
    ray.factor = abs(asfloat(second.z));
    ray.limited = (second.z & 0x80000000u) != 0u;
    return ray;
}
