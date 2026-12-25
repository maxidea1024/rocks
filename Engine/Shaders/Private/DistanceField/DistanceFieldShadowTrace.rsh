// 객체 하나의 거리장이 광선을 얼마나 가리는가다(Docs/Design/Renderer 37.5i절 — UE DistanceFieldShadowingShared.ush
// ShadowRayTraceThroughCulledObjects에서 광원의 각 크기가 0인 경우). CPU 짝은 Renderer/MeshDistanceFieldShadow.h다.
//
// include하기 전에 DistanceFieldSceneCommon.rsh의 자원 넷을 선언해야 한다.
//
// 사용 예(여러 객체의 결과는 가장 작은 값이다):
//   visibility = min(visibility, TraceDistanceFieldObjectShadow(object, start, toLight, maxDistance));
//   if (visibility < DistanceFieldShadowMinimum) { visibility = 0.0; }
#pragma once

#include "/Engine/Private/DistanceField/DistanceFieldObjectTrace.rsh"

static const uint DistanceFieldShadowSteps = 64u;
// 상자 공간의 최소 걸음이다.
static const float DistanceFieldShadowMinStep = 1.0 / (4.0 * 64.0);
// 이보다 작으면 다 가려진 것이다.
static const float DistanceFieldShadowMinimum = 0.01;

// 상대 world(객체의 centerHigh가 원점)의 광선에 닿는 빛의 몫(0–1)이다. direction은 단위 벡터이고 maxDistance는
// cm다. 올라온 mip이 없으면 1이다.
float TraceDistanceFieldObjectShadow(DistanceFieldObject object, float3 start, float3 direction,
                                     float maxDistance) {
    const float3 volumeStart = DistanceFieldTransformPosition(object.worldToVolume, start);
    const float3 volumeRay = DistanceFieldTransformDirection(object.worldToVolume, direction);
    const float volumePerWorld = length(volumeRay);
    const float3 volumeDirection = volumeRay / volumePerWorld;
    const float2 interval =
        DistanceFieldBoxInterval(volumeStart, volumeDirection, object.volumeExtent, maxDistance * volumePerWorld);
    const uint residentMips = LoadDistanceFieldMip(object.asset, 0u).residentMips;
    float visibility = 1.0;
    if (residentMips != 0u && interval.x < interval.y) {
        const DistanceFieldMip mip = LoadDistanceFieldMip(object.asset, residentMips - 1u);
        // 거친 mip일수록 표면을 더 넓혀 얇은 부분을 놓치지 않게 한다.
        const float expand = object.surfaceExpand * exp2(float(DistanceFieldAssetMips - residentMips));
        const float3 axisScale = object.volumeToWorldScale;
        // 가장 큰 배율로 옮긴다. 작은 배율이면 움직일 때 깜박인다(UE).
        const float selfShadow =
            max(object.selfShadowBias / max(axisScale.x, max(axisScale.y, axisScale.z)), 1.0e-4);
        float time = interval.x;
        uint stepIndex = 0u;
        bool done = false;
        [loop]
        while (stepIndex < DistanceFieldShadowSteps && !done) {
            const float3 volumePosition = volumeStart + volumeDirection * time;
            const float3 clamped = clamp(volumePosition, -object.volumeExtent, object.volumeExtent);
            // 시작에서 멀어질수록 넓힌다. 시작 가까이에서 자기를 가리지 않게 한다.
            const float surface = SampleMeshDistanceField(mip, clamped) + length(clamped - volumePosition) -
                                  expand * saturate(time / max(2.0 * expand, 1.0e-12));
            const float selfVisibility = 1.0 - saturate(time / selfShadow);
            visibility = min(visibility, surface > 0.0 ? 1.0 : selfVisibility);
            time += max(abs(surface), DistanceFieldShadowMinStep);
            done = visibility < DistanceFieldShadowMinimum || time > interval.y;
            stepIndex += done ? 0u : 1u;
        }

        // 걸음을 다 쓸수록 어둡다.
        visibility = min(visibility, 1.0 - float(stepIndex) / float(DistanceFieldShadowSteps));
    }

    return visibility;
}
