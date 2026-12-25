// 객체 하나의 거리장을 따라가는 광선 추적이다(Docs/Design/Renderer 37.5d절 — UE DistanceFieldVisualization.usf
// RayTraceThroughTileCulledDistanceFields). CPU 짝은 Renderer/MeshDistanceFieldTrace.h다.
//
// include하기 전에 DistanceFieldSceneCommon.rsh의 자원 넷을 선언해야 한다.
//
// 사용 예:
//   const DistanceFieldObject object = LoadDistanceFieldObject(index);
//   const float3 start = DistanceFieldRelativePosition(object, worldHigh, worldLow);
//   const DistanceFieldObjectHit hit = TraceDistanceFieldObject(object, start, direction, maxDistance);
//   if (hit.found) {
//       const float3 normal = DistanceFieldObjectHitNormal(object, start + direction * hit.distanceAlong);
//   }
#pragma once

#include "/Engine/Private/DistanceField/DistanceFieldSceneCommon.rsh"

static const uint DistanceFieldTraceSteps = 64u;
// 상자 공간의 최소 걸음이다.
static const float DistanceFieldTraceMinStep = 1.0 / (16.0 * 64.0);
// 고운 mip으로 옮길 때 거리에서 빼는 표면 넓힘의 배수다.
static const float DistanceFieldTraceMipStepBack = 6.0;

struct DistanceFieldObjectHit {
    bool found;
    // 시작에서 맞은 자리까지의 거리(cm)다.
    float distanceAlong;
    uint steps;
};

// 광선이 원점이 중심인 상자 안에 있는 구간이다. 0 이상 maxTime 이하로 자르고, 만나지 않으면 x > y다.
float2 DistanceFieldBoxInterval(float3 start, float3 direction, float3 extent, float maxTime) {
    // 축과 나란한 광선은 아주 작은 기울기로 본다(0으로 나누지 않는다).
    const float3 safe = float3(abs(direction.x) < 1.0e-12 ? 1.0e-12 : direction.x,
                               abs(direction.y) < 1.0e-12 ? 1.0e-12 : direction.y,
                               abs(direction.z) < 1.0e-12 ? 1.0e-12 : direction.z);
    const float3 first = (-extent - start) / safe;
    const float3 second = (extent - start) / safe;
    const float3 enter = min(first, second);
    const float3 leave = max(first, second);
    return float2(max(max(enter.x, max(enter.y, enter.z)), 0.0), min(min(leave.x, min(leave.y, leave.z)), maxTime));
}

float3 DistanceFieldTransformDirection(float4 columns[3], float3 direction) {
    return float3(dot(columns[0].xyz, direction), dot(columns[1].xyz, direction), dot(columns[2].xyz, direction));
}

// 상대 world(객체의 centerHigh가 원점)의 광선이다. direction은 단위 벡터이고 maxDistance는 cm다. 걸음을 다 쓰면
// 그 자리를 맞은 것으로 본다(UE).
DistanceFieldObjectHit TraceDistanceFieldObject(DistanceFieldObject object, float3 start, float3 direction,
                                                float maxDistance) {
    DistanceFieldObjectHit hit;
    hit.found = false;
    hit.distanceAlong = maxDistance;
    hit.steps = 0u;

    // 상자 공간의 단위 벡터와, 상자 공간의 길이 → cm의 배율이다.
    const float3 volumeStart = DistanceFieldTransformPosition(object.worldToVolume, start);
    const float3 volumeRay = DistanceFieldTransformDirection(object.worldToVolume, direction);
    const float volumePerWorld = length(volumeRay);
    const float3 volumeDirection = volumeRay / volumePerWorld;
    const float2 interval =
        DistanceFieldBoxInterval(volumeStart, volumeDirection, object.volumeExtent, maxDistance * volumePerWorld);
    uint mipIndex = 0u;
    DistanceFieldMip mip = LoadDistanceFieldMip(object.asset, 0u);
    const uint residentMips = mip.residentMips;
    if (residentMips != 0u && interval.x < interval.y) {
        const float expand = object.surfaceExpand;
        float time = interval.x;
        bool found = false;
        bool left = false;
        uint stepIndex = 0u;
        [loop]
        for (; stepIndex < DistanceFieldTraceSteps && !found && !left; ++stepIndex) {
            float surface = SampleMeshDistanceField(mip, volumeStart + volumeDirection * time);
            // 시작에서 멀어질수록 넓힌다. 시작 가까이에서 자기를 맞지 않게 한다.
            const float expanded = expand * saturate(time / max(2.0 * expand, 1.0e-12));
            const float magnitude = abs(surface);
            uint nextMip = mipIndex;
            if (magnitude >= mip.maxEncodedDistance && mipIndex > 0u) {
                nextMip = mipIndex - 1u;
            } else if (magnitude < DistanceFieldFinerMipBand * mip.maxEncodedDistance &&
                       mipIndex + 1u < residentMips) {
                surface -= DistanceFieldTraceMipStepBack * expand;
                nextMip = mipIndex + 1u;
            } else if (surface < expanded && mipIndex + 1u == residentMips) {
                found = true;
                // 표면으로 한 걸음 되돌아간다.
                time = clamp(time + surface - expanded, interval.x, interval.y);
            }

            if (!found) {
                time += max(surface, DistanceFieldTraceMinStep);
                left = time > interval.y + expanded;
                if (nextMip != mipIndex) {
                    mipIndex = nextMip;
                    mip = LoadDistanceFieldMip(object.asset, mipIndex);
                }
            }
        }

        hit.found = found || !left;
        hit.distanceAlong = hit.found ? min(time / volumePerWorld, maxDistance) : maxDistance;
        hit.steps = stepIndex;
    }

    return hit;
}

// 맞은 자리의 바깥 방향이다(world, 올라온 것 가운데 가장 고운 mip). 기울기가 없으면 +Z다.
float3 DistanceFieldObjectHitNormal(DistanceFieldObject object, float3 position) {
    const uint residentMips = LoadDistanceFieldMip(object.asset, 0u).residentMips;
    const DistanceFieldMip mip = LoadDistanceFieldMip(object.asset, max(residentMips, 1u) - 1u);
    const float3 volumePosition =
        clamp(DistanceFieldTransformPosition(object.worldToVolume, position), -object.volumeExtent,
              object.volumeExtent);
    const float3 gradient = MeshDistanceFieldGradient(mip, volumePosition);
    // 기울기는 역전치로 옮긴다: world 성분 i는 상자 공간 성분들과 worldToVolume의 i열의 곱이다.
    const float3 normal = object.worldToVolume[0].xyz * gradient.x + object.worldToVolume[1].xyz * gradient.y +
                          object.worldToVolume[2].xyz * gradient.z;
    const float squared = dot(normal, normal);
    const float3 up = float3(0.0, 0.0, 1.0);
    return squared > 0.0 ? normal / sqrt(max(squared, 1.0e-30)) : up;
}
