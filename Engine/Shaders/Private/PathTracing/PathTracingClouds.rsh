// 경로가 지나는 볼륨 구름이다(Docs/Design/RayScene 13.9절, UE Volume/PathTracingClouds.ush).
//
// 구름은 행성을 두른 두 구 사이의 층이다. 구름 맵은 카메라를 가운데에 둔 정사각형을 나눈 칸이고, 칸마다 가장 큰 소멸과 구름이
// 있는 높이의 구간이 있다. 광선은 칸과 높이 구간의 경계마다 멈춘다. 맵의 좌표는 km이고, 축은 카메라 자리의 위쪽에 수직인 둘과
// 위쪽이다. 높이는 행성을 따라 휘지 않고 카메라에서 곧게 잰다.
//
// 자리마다의 매질은 include하는 셰이더가 PathCloudMediumAt으로 정의한다. 맵은 pathTracingCloudMap에서 읽는다. 다른 곳에서
// 읽으려면 include 전에 PATH_CLOUD_MAP_LOAD(칸 번호)를 uint3로 정의한다.
//
// 사용 예:
//   const PathClouds clouds = LoadPathClouds(pathTracingVolumes);
//   const PathCloudRay ray = MakePathCloudRay(clouds, air, start, direction);
//   int2 cell = PathCloudCellAt(clouds, ray, ray.span.x);
//   const PathCloudSegment segment = PathCloudSegmentAt(clouds, ray, cell, along);    // along부터 segment.edge까지의 상한
#pragma once

#include "/Engine/Private/Math/IntegerHash.rsh"
#include "/Engine/Private/Math/RandomNumbers.rsh"
#include "/Engine/Private/PathTracing/PathTracingAtmosphere.rsh"
#include "/Engine/Private/PathTracing/PathTracingVoxelGrid.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

#ifndef PATH_CLOUD_MAP_LOAD
#define PATH_CLOUD_MAP_LOAD(cell) pathTracingCloudMap.Load3((cell) * PathCloudMapBytes)
#endif

struct PathClouds {
    // 맵의 축이다. 셋은 서로 수직인 단위 벡터다.
    float3 axisX;
    float3 axisY;
    float3 up;
    // 맵의 반 변(km)과, 구름에 들어간 뒤 추적하는 거리의 상한(km)이다.
    float halfSide;
    float farthest;
    // 행성의 중심에서 카메라까지의 거리(km)와, 층의 아래와 위의 반지름마다 r² − 그 거리²이다.
    float center;
    float bottomTerm;
    float topTerm;
    int cells;
};

// 광선 하나다. origin과 heading은 카메라에 상대적인 world(cm)이고, start와 direction은 그것을 맵의 좌표(km)로 옮긴 것이다. span은
// 구름 층에 들어가고 나오는 거리(cm)다. 만나지 않으면 끝이 시작보다 작다.
struct PathCloudRay {
    float3 origin;
    float3 heading;
    float3 start;
    float3 direction;
    float2 span;
};

struct PathCloudCell {
    float densest;
    float lowest;
    float highest;
};

// 소멸의 상한이 하나인 조각이다. edge(cm)에서 끝난다.
struct PathCloudSegment {
    float densest;
    float edge;
};

// 구름 안의 한 자리다. 계수는 1/cm이다. phaseShape는 g 둘과 섞는 비율이고, factors는 옥타브마다 산란, 그림자의 소멸, 위상에 곱하는
// 배수다.
struct PathCloudMedium {
    float3 extinction;
    float3 scattering;
    float3 emission;
    float3 phaseShape;
    float3 factors;
};

// 카메라에 상대적인 world 자리(cm)의 구름이다. 층 밖이면 모두 0이다.
PathCloudMedium PathCloudMediumAt(float3 position);

// 칸마다의 표본을 고르는 난수의 씨앗이다.
static const uint PathCloudMapSeed = 0x3C6EF372u;

PathClouds LoadPathClouds(ByteAddressBuffer volumes) {
    const uint first = PathVolumeCloudRow * 16u;
    const float4 axisX = asfloat(volumes.Load4(first));
    const float4 axisY = asfloat(volumes.Load4(first + 16u));
    const float4 up = asfloat(volumes.Load4(first + 32u));
    const float4 layer = asfloat(volumes.Load4(first + 48u));
    PathClouds clouds;
    clouds.axisX = axisX.xyz;
    clouds.axisY = axisY.xyz;
    clouds.up = up.xyz;
    clouds.halfSide = axisX.w;
    clouds.center = axisY.w;
    clouds.farthest = up.w;
    clouds.bottomTerm = layer.x;
    clouds.topTerm = layer.y;
    clouds.cells = int(layer.w);
    return clouds;
}

// 맵의 자리에서 층의 면까지의 높이(km)다. across는 카메라에서 옆으로 떨어진 거리의 제곱, term은 그 면의 r² − 중심까지의 거리²이다.
float PathCloudHeight(PathClouds clouds, float term, float across) {
    const float climbed = term - across;
    return climbed / (sqrt(max(clouds.center * clouds.center + climbed, 0.0)) + clouds.center);
}

// 칸 하나에서 카메라까지 옆으로 가장 가까운 자리와 먼 자리의 거리의 제곱(km²)이다. low는 칸의 작은 꼭짓점이다.
float2 PathCloudCellReach(float2 low, float side) {
    const float2 high = low + side;
    const float2 nearest = clamp(float2(0.0, 0.0), low, high);
    const float2 furthest = max(abs(low), abs(high));
    return float2(dot(nearest, nearest), dot(furthest, furthest));
}

// 칸 number의 여러 높이에서 구름을 재어 상한과 높이의 구간을 정한다. 층의 높이를 samples개로 나누고 조각마다 한 번 잰다.
PathCloudCell MeasurePathCloudCell(PathClouds clouds, uint number, uint samples) {
    const uint cells = uint(clouds.cells);
    const float side = 2.0 * clouds.halfSide / float(cells);
    const float2 low = float2(uint2(number % cells, number / cells)) * side - clouds.halfSide;
    float densest = 0.0;
    uint first = samples;
    uint last = 0u;
    [loop]
    for (uint index = 0u; index < samples; ++index) {
        const float3 random = float3(HashPcg4D(uint4(number, index, PathCloudMapSeed, 0u)).xyz >> 8u) / 16777216.0;
        const float2 across = low + random.xy * side;
        const float distanceSquared = dot(across, across);
        const float height = lerp(PathCloudHeight(clouds, clouds.bottomTerm, distanceSquared),
                                  PathCloudHeight(clouds, clouds.topTerm, distanceSquared),
                                  (float(index) + random.z) / float(samples));
        const float3 position = clouds.axisX * across.x + clouds.axisY * across.y + clouds.up * height;
        const PathCloudMedium cloud = PathCloudMediumAt(position * PathKilometer);
        // 발광만 하는 자리도 지나치지 않게, 칸 하나를 지나며 한 번쯤 멈추는 상한을 준다.
        const float shining = any(cloud.emission > 0.0) ? 1.0 / (side * PathKilometer) : 0.0;
        const float density =
            max(max(cloud.extinction.x, cloud.extinction.y), max(cloud.extinction.z, shining));
        if (density > 0.0) {
            densest = max(densest, density);
            first = min(first, index);
            last = index;
        }
    }

    PathCloudCell cell = (PathCloudCell)0;
    if (densest > 0.0) {
        // 조각 하나만큼 넓힌다. 층은 행성을 따라 휘므로 칸에서 가장 낮은 아래와 가장 높은 위를 쓴다.
        const float2 reach = PathCloudCellReach(low, side);
        cell.densest = densest;
        cell.lowest = lerp(PathCloudHeight(clouds, clouds.bottomTerm, reach.y),
                           PathCloudHeight(clouds, clouds.topTerm, reach.y),
                           float(max(first, 1u) - 1u) / float(samples));
        cell.highest = lerp(PathCloudHeight(clouds, clouds.bottomTerm, reach.x),
                            PathCloudHeight(clouds, clouds.topTerm, reach.x),
                            float(min(last + 2u, samples)) / float(samples));
    }

    return cell;
}

// 구름 층을 지나는 거리(km)다. 위나 아래에서 와서 층의 반대쪽 면에 닿으면 끝난다(UE CloudsIntersect).
float2 PathCloudLayerSpan(float bottomTerm, float topTerm, float toward) {
    const float2 bottom = PathSphereSpan(bottomTerm, toward);
    float2 span = PathSphereSpan(topTerm, toward);
    if (bottomTerm <= 0.0) {
        span.x = bottom.y;
    } else if (bottom.x < bottom.y) {
        span.y = bottom.x;
    }

    return span;
}

PathCloudRay MakePathCloudRay(PathClouds clouds, PathAtmosphere air, float3 start, float3 direction) {
    const float3 offset = start / PathKilometer;
    PathCloudRay ray;
    ray.origin = start;
    ray.heading = direction;
    ray.start = float3(dot(offset, clouds.axisX), dot(offset, clouds.axisY), dot(offset, clouds.up));
    ray.direction = float3(dot(direction, clouds.axisX), dot(direction, clouds.axisY), dot(direction, clouds.up));
    // 시작의 |o|²에서 카메라의 |C|²를 뺀 값이다.
    const float climbed = dot(2.0 * air.camera + offset, offset);
    const float toward = dot(air.camera + offset, direction);
    float2 span = PathCloudLayerSpan(climbed - clouds.bottomTerm, climbed - clouds.topTerm, toward);
    const float2 slope = float2(PathVoxelSlope(ray.direction.x), PathVoxelSlope(ray.direction.y));
    const float2 first = (-clouds.halfSide - ray.start.xy) / slope;
    const float2 last = (clouds.halfSide - ray.start.xy) / slope;
    const float2 entering = min(first, last);
    const float2 leaving = max(first, last);
    span.x = max(span.x, max(entering.x, entering.y));
    span.y = min(min(span.y, min(leaving.x, leaving.y)), span.x + clouds.farthest);
    ray.span = span * PathKilometer;
    return ray;
}

int2 PathCloudCellAt(PathClouds clouds, PathCloudRay ray, float along) {
    const float2 position = ray.start.xy + ray.direction.xy * (along / PathKilometer);
    const float2 at = (position / clouds.halfSide * 0.5 + 0.5) * float(clouds.cells);
    return clamp(int2(floor(at)), int2(0, 0), int2(clouds.cells - 1, clouds.cells - 1));
}

// 칸 cell을 나가는 면까지의 거리(cm)다. 맵의 가장자리는 span이 막는다.
float2 PathCloudPlanes(PathClouds clouds, PathCloudRay ray, int2 cell) {
    const float low = -clouds.halfSide;
    const float side = 2.0 * clouds.halfSide;
    return float2(PathVoxelPlane(low, side, clouds.cells, ray.start.x, ray.direction.x, cell.x),
                  PathVoxelPlane(low, side, clouds.cells, ray.start.y, ray.direction.y, cell.y)) *
           PathKilometer;
}

// along까지 온 광선이 있는 칸이다. 면에 닿은 축만 옮긴다.
int2 AdvancePathCloudCell(PathClouds clouds, PathCloudRay ray, int2 cell, float along) {
    const float2 planes = PathCloudPlanes(clouds, ray, cell);
    return int2(AdvancePathVoxelAxis(cell.x, ray.direction.x, planes.x, along),
                AdvancePathVoxelAxis(cell.y, ray.direction.y, planes.y, along));
}

PathCloudCell LoadPathCloudCell(PathClouds clouds, int2 cell) {
    const float3 stored = asfloat(PATH_CLOUD_MAP_LOAD(uint(cell.y * clouds.cells + cell.x)));
    PathCloudCell loaded;
    loaded.densest = stored.x;
    loaded.lowest = stored.y;
    loaded.highest = stored.z;
    return loaded;
}

// 칸 안의 along에서 시작하는 조각이다. 구름이 있는 높이에 들어가기 전, 안, 나온 뒤로 나뉜다.
PathCloudSegment PathCloudSegmentAt(PathClouds clouds, PathCloudRay ray, int2 cell, float along) {
    const PathCloudCell stored = LoadPathCloudCell(clouds, cell);
    const float2 planes = PathCloudPlanes(clouds, ray, cell);
    const float slope = PathVoxelSlope(ray.direction.z);
    const float first = (stored.lowest - ray.start.z) / slope * PathKilometer;
    const float last = (stored.highest - ray.start.z) / slope * PathKilometer;
    const float entering = min(first, last);
    const float leaving = max(first, last);
    PathCloudSegment segment;
    segment.densest = 0.0;
    segment.edge = min(planes.x, planes.y);
    if (stored.densest > 0.0 && along < entering) {
        segment.edge = min(segment.edge, entering);
    } else if (stored.densest > 0.0 && along < leaving) {
        segment.densest = stored.densest;
        segment.edge = min(segment.edge, leaving);
    }

    return segment;
}

// 칸의 상한보다 짙은 자리는 상한까지만 센다. 산란하는 비율은 지킨다.
PathCloudMedium ClampPathCloud(PathCloudMedium cloud, float densest) {
    const float3 kept = min(cloud.extinction, densest) / max(cloud.extinction, 1.0e-20);
    PathCloudMedium result = cloud;
    result.extinction *= kept;
    result.scattering *= kept;
    return result;
}

// 광선 하나가 구름을 지날 때 멈출 수 있는 조각의 수의 상한이다.
uint PathCloudSteps(PathClouds clouds) {
    return 6u * uint(clouds.cells);
}

// 이보다 적게 지난 그림자 광선은 다 막힌 것으로 본다.
static const float PathCloudFaintest = 1.0e-4;

// reach(cm)까지 가는 그림자 광선이 구름을 지난 비율의 어림이다(ratio tracking). factor는 소멸에 곱하는 배수다. seed의 마지막 값에
// 걸음의 번호를 더한다. mostSteps는 구름을 만나는 걸음의 상한이다.
float3 PathCloudPassed(PathClouds clouds, PathCloudRay ray, float reach, float factor, uint mostSteps, uint4 seed) {
    float3 passed = float3(1.0, 1.0, 1.0);
    const float end = min(ray.span.y, reach);
    float along = ray.span.x;
    float edge = along;
    PathCloudSegment segment = (PathCloudSegment)0;
    int2 cell = int2(-1, -1);
    [loop]
    for (uint step = 0u; step < mostSteps && along < end && any(passed > PathCloudFaintest); ++step) {
        if (along >= edge) {
            if (cell.x < 0) {
                cell = PathCloudCellAt(clouds, ray, along);
            } else {
                cell = AdvancePathCloudCell(clouds, ray, cell, along);
            }

            segment = PathCloudSegmentAt(clouds, ray, cell, along);
            edge = min(end, max(segment.edge, along));
        }

        const float random = UintToUnitFloat(HashPcg4D(uint4(seed.xyz, seed.w + step)).x);
        const float densest = segment.densest * factor;
        const float travelled = densest > 0.0 ? -log(1.0 - random) / densest : PathNoDistance;
        if (along + travelled < edge) {
            along += travelled;
            const PathCloudMedium cloud = PathCloudMediumAt(ray.origin + ray.heading * along);
            passed *= 1.0 - min(cloud.extinction / segment.densest, 1.0);
        } else {
            along = edge;
        }
    }

    if (!any(passed > PathCloudFaintest)) {
        passed = float3(0.0, 0.0, 0.0);
    }

    return passed;
}
