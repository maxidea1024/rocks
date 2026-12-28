// holdout이 가린 비율을 모은다(Docs/Design/RayScene 13.12절, 배치는 Shared/RaySceneLayout.h PathHoldoutBytes). holdout인 표면과
// 볼륨은 카메라에서 곧게 온 경로에 빛을 더하지 않고, 가린 만큼 출력 알파에 구멍을 남긴다(UE PathState.Alpha).
//
// include하기 전에 PathTracingRoot를 선언해야 한다. 자리는 pathTracingLights 버퍼에서 모든 빛, 안내, 구름의 기록, 구간의 뒤다.
//
// 사용 예:
//   AddPathHoldout(pathTracingLightsOutput, slot, path.weight * (1.0 - transparency));
//   const float held = LoadPathHoldout(pathTracingLights, slot);
#pragma once

#include "/Engine/Private/PathTracing/PathTracingCommon.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

uint PathHoldoutAddress(uint slot) {
    const uint guides = PathTracingHas(PathTracingGuides) ? PathTracingGuideBytes : 0u;
    const uint clouds = PathTracingHas(PathTracingClouds) ? PathCloudRays * PathCloudRayBytes : 0u;
    const uint segments = PathTracingHas(PathTracingSegments) ? PathSegmentBytes : 0u;
    return PathTracingRoot.pathTracingState.y * (PathTracingLightBytes + guides + clouds + segments) +
           slot * PathHoldoutBytes;
}

// 세 채널의 평균이다. 알파와 견주는 값은 모두 이것으로 줄인다.
float PathMean(float3 value) {
    return dot(value, float3(1.0, 1.0, 1.0)) / 3.0;
}

void ClearPathHoldout(RWByteAddressBuffer output, uint slot) {
    if (PathTracingHas(PathTracingHoldout)) {
        output.Store(PathHoldoutAddress(slot), 0u);
    }
}

// held는 이번에 가린 몫(경로의 무게 × 가린 비율)이다.
void AddPathHoldout(RWByteAddressBuffer output, uint slot, float3 held) {
    if (PathTracingHas(PathTracingHoldout)) {
        const uint address = PathHoldoutAddress(slot);
        output.Store(address, asuint(asfloat(output.Load(address)) + PathMean(held)));
    }
}

float LoadPathHoldout(ByteAddressBuffer source, uint slot) {
    float held = 0.0;
    if (PathTracingHas(PathTracingHoldout)) {
        held = asfloat(source.Load(PathHoldoutAddress(slot)));
    }

    return held;
}

// 이 경로에서 빛을 내지 않고 가리기만 하는 볼륨의 flag다. 튕긴 경로에서는 모두 보통 볼륨이다.
uint PathHeldVolumes(bool straight) {
    return straight ? PathTracingRoot.pathTracingState.z & PathTracingHeldVolumeMask : 0u;
}
