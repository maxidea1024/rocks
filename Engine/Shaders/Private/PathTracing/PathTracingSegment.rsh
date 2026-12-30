// 국소 광원을 고를 광선의 구간이다(Docs/Design/RayScene 13.10절, 배치는 Shared/RaySceneLayout.h PathSegmentBytes). 추적하는 CS가
// 볼륨을 걷기 전에 적고, PathTracingSegmentLights.rsf가 읽는다. 비추는 CS는 그 구간에서 산란한 자리에서 같은 광원을 뺀다.
//
// 구름 머티리얼을 부를 수 없으므로, 구름을 보는 경로에서는 구름 층의 아래쪽 구 안에서만 고른다. 구는 볼록해서 그 안의 자리와
// 광원을 잇는 그림자 광선은 구름을 만나지 않는다.
//
// include하기 전에 PathTracingRoot와 pathTracingVolumes를 선언해야 한다. 자리는 pathTracingLights 버퍼에서 모든 빛, 안내, 구름의
// 기록의 뒤다.
//
// 사용 예:
//   StorePathSegment(pathTracingLightsOutput, slot, segment);
//   const PathSegment segment = LoadPathSegment(pathTracingLightsOutput, slot);
//   if (segment.reach > 0.0) { ... }
#pragma once

#include "/Engine/Private/PathTracing/PathTracingAtmosphere.rsh"
#include "/Engine/Private/PathTracing/PathTracingCommon.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

struct PathSegment {
    // 광선의 시작에서의 경로의 무게다. 볼륨을 지난 비율은 들어 있지 않다.
    float3 weight;
    // 구간의 끝까지의 거리(cm)다. 0이면 구간이 없다.
    float reach;
};

PathSegment NoPathSegment() {
    PathSegment segment;
    segment.weight = float3(0.0, 0.0, 0.0);
    segment.reach = 0.0;
    return segment;
}

uint PathSegmentAddress(uint slot) {
    const uint guides = PathTracingHas(PathTracingGuides) ? PathTracingGuideBytes : 0u;
    const uint clouds = PathTracingHas(PathTracingClouds) ? PathCloudRays * PathCloudRayBytes : 0u;
    return PathTracingRoot.pathTracingState.y * (PathTracingLightBytes + guides + clouds) + slot * PathSegmentBytes;
}

void StorePathSegment(RWByteAddressBuffer output, uint slot, PathSegment segment) {
    output.Store4(PathSegmentAddress(slot), asuint(float4(segment.weight, segment.reach)));
}

PathSegment LoadPathSegment(RWByteAddressBuffer source, uint slot) {
    const float4 words = asfloat(source.Load4(PathSegmentAddress(slot)));
    PathSegment segment;
    segment.weight = words.xyz;
    segment.reach = words.w;
    return segment;
}

// 구름 층의 아래쪽 구다. 길이는 km이고 자리는 카메라에 상대적이다. 반지름끼리 빼면 정밀도가 모자라 반지름² − |C|²을 받는다.
struct PathCloudFloor {
    float3 up;
    float center;
    float bottomTerm;
};

PathCloudFloor LoadPathCloudFloor(ByteAddressBuffer volumes) {
    const uint first = PathVolumeCloudRow * 16u;
    PathCloudFloor cloudFloor;
    cloudFloor.center = asfloat(volumes.Load(first + 28u));
    cloudFloor.up = asfloat(volumes.Load3(first + 32u));
    cloudFloor.bottomTerm = asfloat(volumes.Load(first + 48u));
    return cloudFloor;
}

// 반지름² − 중심까지의 거리²(km²)이다. 양수면 구름 층의 아래다.
float PathCloudFloorTerm(PathCloudFloor cloudFloor, float3 place) {
    return cloudFloor.bottomTerm - 2.0 * cloudFloor.center * dot(cloudFloor.up, place) - dot(place, place);
}

// 광선이 구름 층의 아래쪽 구를 나가는 거리(cm)다. 구 밖에서 떠난 광선은 0이다.
float PathCloudFloorExit(PathCloudFloor cloudFloor, float3 start, float3 direction) {
    const float3 origin = start / PathKilometer;
    const float term = PathCloudFloorTerm(cloudFloor, origin);
    const float toward = cloudFloor.center * dot(cloudFloor.up, direction) + dot(origin, direction);
    const float root = sqrt(max(toward * toward + term, 0.0));
    // 큰 값끼리 빼지 않는 쪽의 식을 쓴다.
    const float leaving = toward > 0.0 ? term / (toward + root) : root - toward;
    return term > 0.0 ? leaving * PathKilometer : 0.0;
}

// 크기가 size(cm)인 광원이 모두 구름 층의 아래에 있는가다.
bool IsBelowPathClouds(PathCloudFloor cloudFloor, float3 position, float size) {
    const float3 place = position / PathKilometer;
    const float extent = size / PathKilometer;
    return PathCloudFloorTerm(cloudFloor, place) > extent * (2.0 * (cloudFloor.center + length(place)) + extent);
}

// 국소 광원을 고를 수 있는 구간의 끝(cm)이다.
float PathSegmentEnd(float3 start, float3 direction, bool seesClouds) {
    float end = PathNoDistance;
    if (seesClouds) {
        end = PathCloudFloorExit(LoadPathCloudFloor(pathTracingVolumes), start, direction);
    }

    return end;
}

// 이 자리에 있는 국소 광원을 광선 위에서 고르는가다. size는 광원의 크기(cm)다.
bool IsPathSegmentLight(float3 position, float size, bool seesClouds) {
    bool taken = true;
    if (seesClouds) {
        taken = IsBelowPathClouds(LoadPathCloudFloor(pathTracingVolumes), position, size);
    }

    return taken;
}
