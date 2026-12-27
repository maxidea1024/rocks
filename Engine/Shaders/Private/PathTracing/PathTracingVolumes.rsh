// 경로가 지나는 안개, 대기, 이질 볼륨의 격자를 함께 적분한다(Docs/Design/RayScene 13.2절, UE PathTracingCore.ush의 볼륨 반복).
//
// 광선을 볼륨들이 겹치는 모양이 바뀌는 자리마다 잘라, 조각마다 소멸 계수의 상한으로 다음 자리를 고른다(delta tracking). 만난
// 자리들 가운데 하나를 빛을 산란할 만큼에 비례해 고르고, 끝까지 지난 빛과 견주어 산란할지 정한다. 볼륨 자료 pathTracingVolumes와
// root 상수 PathTracingRoot를 선언해야 한다.
//
// 사용 예:
//   const PathVolumeRay ray = MakePathVolumeRay(start, direction);
//   const PathVolumeWalk walk = WalkPathVolumes(ray, reach, path.weight, true, seed);
//   const float3 seen = PathVolumeTransmittance(ray, reach, seed);          // 그림자 광선
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Math/IntegerHash.rsh"
#include "/Engine/Private/Math/RandomNumbers.rsh"
#include "/Engine/Private/PathTracing/PathTracingAtmosphere.rsh"
#include "/Engine/Private/PathTracing/PathTracingFog.rsh"
#include "/Engine/Private/PathTracing/PathTracingMedium.rsh"
#include "/Engine/Private/PathTracing/PathTracingPhase.rsh"
#include "/Engine/Private/PathTracing/PathTracingVoxelGrid.rsh"

// 이보다 적게 지난 광선은 다 막힌 것으로 본다.
static const float PathVolumeFaintest = 1.0e-4;

// 광선 하나와 볼륨들이다. 거리는 모두 cm다.
struct PathVolumeRay {
    float3 start;
    float3 direction;
    PathFog fog;
    PathAtmosphere air;
    PathAtmosphereRay airRay;
    PathVoxelGrid grid;
    // 볼륨마다 들어가고 나오는 거리다. 없는 볼륨은 끝이 시작보다 작다.
    float2 fogSpan;
    float2 airSpan;
    float2 gridSpan;
};

// 볼륨을 걸은 결과다. chosen은 고른 자리까지 지난 비율 × 산란 계수 ÷ 그 자리를 고른 확률이다.
struct PathVolumeWalk {
    float3 passed;
    // 광선 위의 발광이 시작에 닿는 밝기다. PATH_TRACING_GRID_MEDIUM을 정의한 셰이더에서만 0이 아니다.
    float3 emitted;
    // 산란 후보들의 무게를 더한 값과, 고른 후보의 무게다.
    float total;
    float share;
    float3 chosen;
    float distanceAlong;
    PathPhase phase;
};

// 볼륨 안의 한 자리다.
struct PathVolumePlace {
    float3 extinction;
    float3 scattering;
    float3 emission;
    PathPhase phase;
};

PathVolumeRay MakePathVolumeRay(float3 start, float3 direction) {
    const uint flags = PathTracingRoot.pathTracingState.z;
    PathVolumeRay ray;
    ray.start = start;
    ray.direction = direction;
    ray.fog = LoadPathFog(pathTracingVolumes);
    ray.air = LoadPathAtmosphere(pathTracingVolumes);
    ray.airRay = MakePathAtmosphereRay(ray.air, start, direction);
    ray.fogSpan = float2(0.0, -1.0);
    ray.airSpan = float2(0.0, -1.0);
    ray.gridSpan = float2(0.0, -1.0);
    ray.grid = LoadPathVoxelGrid(pathTracingVolumes);
    if ((flags & PathTracingHeterogeneous) != 0u) {
        ray.gridSpan = PathVoxelGridSpan(ray.grid, start, direction);
    }

    if ((flags & PathTracingFog) != 0u) {
        ray.fogSpan = PathFogSpan(ray.fog, start, direction);
    }

    if ((flags & PathTracingAtmosphere) != 0u) {
        ray.airSpan = PathAtmosphereSpan(ray.air, ray.airRay) * PathKilometer;
    }

    return ray;
}

// 땅까지의 거리다. 대기를 적분하지 않으면 PathNoDistance다.
float PathVolumeGround(PathVolumeRay ray) {
    const bool present = (PathTracingRoot.pathTracingState.z & PathTracingAtmosphere) != 0u;
    return present ? PathGroundDistance(ray.airRay) : PathNoDistance;
}

// reach까지 가는 광선이 이질 볼륨의 격자를 지나는가다. 그 투과율은 식으로 구할 수 없다.
bool CrossesPathGrid(PathVolumeRay ray, float reach) {
    return ray.gridSpan.x < min(ray.gridSpan.y, reach);
}

bool InsidePathSpan(float2 span, float along) {
    return span.x <= along && along < span.y;
}

// along 다음에 볼륨의 겹침이 바뀌는 거리다.
float NextPathSpanEdge(float2 span, float along, float next) {
    float edge = next;
    if (span.x < span.y) {
        edge = along < span.x ? min(edge, span.x) : (along < span.y ? min(edge, span.y) : edge);
    }

    return edge;
}

// 구간 [from, to]의 안개와 대기의 소멸 계수의 상한이다. 구간 안에서는 같은 볼륨들만 겹친다.
float3 PathVolumeDensest(PathVolumeRay ray, float from, float to) {
    float3 densest = float3(0.0, 0.0, 0.0);
    if (InsidePathSpan(ray.fogSpan, from)) {
        densest += PathFogExtinction(ray.fog, ray.start.z + min(ray.direction.z * from, ray.direction.z * to));
    }

    if (InsidePathSpan(ray.airSpan, from)) {
        const float first = from / PathKilometer;
        const float last = to / PathKilometer;
        const float closest = clamp(-ray.airRay.toward, first, last);
        const float lowest = PathAltitudeAt(ray.air, ray.airRay, closest);
        const float highest =
            max(PathAltitudeAt(ray.air, ray.airRay, first), PathAltitudeAt(ray.air, ray.airRay, last));
        densest += PathAtmosphereExtinction(ray.air, PathAtmosphereDensest(ray.air, lowest, highest)) / PathKilometer;
    }

    return densest;
}

PathVolumePlace PathVolumePlaceAt(PathVolumeRay ray, float along) {
    PathVolumePlace place;
    place.extinction = float3(0.0, 0.0, 0.0);
    float3 fog = float3(0.0, 0.0, 0.0);
    float3 mie = float3(0.0, 0.0, 0.0);
    float3 rayleigh = float3(0.0, 0.0, 0.0);
    if (InsidePathSpan(ray.fogSpan, along)) {
        const float extinction = PathFogExtinction(ray.fog, ray.start.z + ray.direction.z * along);
        place.extinction += extinction;
        fog = ray.fog.albedo * extinction;
    }

    if (InsidePathSpan(ray.airSpan, along)) {
        const float altitude = PathAltitudeAt(ray.air, ray.airRay, along / PathKilometer);
        const float3 density = PathAtmosphereDensity(ray.air, altitude) / PathKilometer;
        place.extinction += PathAtmosphereExtinction(ray.air, density);
        rayleigh = ray.air.rayleigh * density.x;
        mie = ray.air.mieScattering * density.y;
    }

    PathVoxelMedium voxel = (PathVoxelMedium)0;
    if (InsidePathSpan(ray.gridSpan, along)) {
        voxel = PathVoxelMediumAt(ray.grid, ray.start + ray.direction * along);
        place.extinction += voxel.extinction;
    }

    place.scattering = fog + mie + rayleigh + voxel.scattering;
    place.emission = voxel.emission;
    place.phase.rayleigh = rayleigh / max(place.scattering, 1.0e-20);
    // g를 산란하는 빛의 밝기로 섞는다. 격자의 g는 0이다.
    const float fogShare = Luminance(fog);
    const float mieShare = Luminance(mie);
    place.phase.g = (fogShare * ray.fog.phaseG + mieShare * ray.air.mieG) /
                    max(fogShare + mieShare + Luminance(voxel.scattering), 1.0e-20);
    return place;
}

// reach까지의 안개와 대기의 광학적 두께다. 격자의 것은 없다.
float3 PathVolumeDepth(PathVolumeRay ray, float reach) {
    float3 depth = float3(0.0, 0.0, 0.0);
    const float fogEnd = min(ray.fogSpan.y, reach);
    if (ray.fogSpan.x < fogEnd) {
        depth += PathFogDepth(ray.fog, ray.start, ray.direction, ray.fogSpan.x, fogEnd);
    }

    const float2 air = float2(ray.airSpan.x, min(ray.airSpan.y, reach)) / PathKilometer;
    if (air.x < air.y) {
        depth += PathAtmosphereDepth(ray.air, ray.airRay, air.x, air.y);
    }

    return depth;
}

// reach까지 걷는다. weight는 경로의 무게이고, collects가 참이면 산란할 자리의 후보를 모은다. seed의 마지막 값에 걸음의 번호를
// 더한다.
PathVolumeWalk WalkPathVolumes(PathVolumeRay ray, float reach, float3 weight, bool collects, uint4 seed) {
    PathVolumeWalk walk = (PathVolumeWalk)0;
    walk.passed = float3(1.0, 1.0, 1.0);
    walk.phase = MakePathPhase(0.0);
    PathMedium densest = (PathMedium)0;
    float along = 0.0;
    float edge = 0.0;
    int3 cell = int3(-1, -1, -1);
    uint mostSteps = PathTracingRoot.pathTracingSky.w;
    if (CrossesPathGrid(ray, reach)) {
        mostSteps += uint(ray.grid.cells.x + ray.grid.cells.y + ray.grid.cells.z);
    }

    [loop]
    for (uint step = 0u; step < mostSteps && along < reach && any(walk.passed > PathVolumeFaintest); ++step) {
        if (along >= edge) {
            edge = NextPathSpanEdge(ray.fogSpan, along, reach);
            edge = NextPathSpanEdge(ray.airSpan, along, edge);
            edge = NextPathSpanEdge(ray.gridSpan, along, edge);
            float voxels = 0.0;
            if (InsidePathSpan(ray.gridSpan, along)) {
                if (cell.x < 0) {
                    cell = PathVoxelCellAt(ray.grid, ray.start + ray.direction * along);
                } else {
                    cell = AdvancePathVoxelCell(ray.grid, ray.start, ray.direction, cell, along);
                }

                edge = min(edge, max(NextPathVoxelEdge(ray.grid, ray.start, ray.direction, cell), along));
                voxels = PathVoxelDensest(ray.grid, cell);
            }

            densest.extinction = PathVolumeDensest(ray, along, edge) + voxels;
            // 상한 안의 매질은 만날 때마다 산란하거나 그냥 지나가므로 거리를 고르는 식에서는 모두 산란이다.
            densest.scattering = densest.extinction;
        }

        const uint4 bits = HashPcg4D(uint4(seed.xyz, seed.w + step));
        const float2 random = UintToUnitFloat(bits.xy);
        const float3 choice = PathMediumChoice(densest, weight * walk.passed);
        const bool dense = any(choice > 0.0);
        const float travelled = dense ? ChoosePathMediumDistance(densest, choice, random.x) : PathNoDistance;
        const bool meets = along + travelled < edge;
        const float next = meets ? along + travelled : edge;
        const float3 through = PathMediumTravel(densest, choice, next - along, meets);
        along = next;
        if (meets) {
            // through에는 상한이 곱해져 있다. 상한으로 나눈 비율만 실제로 만난다.
            const PathVolumePlace place = PathVolumePlaceAt(ray, along);
            const float3 met = walk.passed * through / max(densest.extinction, 1.0e-20);
            const float3 candidate = met * place.scattering;
            walk.emitted += met * place.emission;
            const float3 carried = weight * candidate;
            const float share = max(carried.x, max(carried.y, carried.z));
            if (collects && share > 0.0) {
                walk.total += share;
                if (random.y * walk.total < share) {
                    walk.share = share;
                    walk.chosen = candidate;
                    walk.distanceAlong = along;
                    walk.phase = place.phase;
                }
            }

            walk.passed = met * max(densest.extinction - place.extinction, 0.0);
        } else {
            walk.passed *= through;
        }
    }

    if (!any(walk.passed > PathVolumeFaintest)) {
        walk.passed = float3(0.0, 0.0, 0.0);
    }

    return walk;
}

// reach까지 지난 비율이다. seed는 식을 끈 view와 격자를 지나는 광선에서만 쓴다.
float3 PathVolumePassed(PathVolumeRay ray, float reach, uint4 seed) {
    float3 passed;
    [branch]
    if ((PathTracingRoot.pathTracingState.z & PathTracingAnalyticTransmittance) != 0u) {
        passed = exp(-PathVolumeDepth(ray, reach));
        if (CrossesPathGrid(ray, reach)) {
            PathVolumeRay voxels = ray;
            voxels.fogSpan = float2(0.0, -1.0);
            voxels.airSpan = float2(0.0, -1.0);
            passed *= WalkPathVolumes(voxels, reach, passed, false, seed).passed;
        }
    } else {
        passed = WalkPathVolumes(ray, reach, float3(1.0, 1.0, 1.0), false, seed).passed;
    }

    return passed;
}

// 그림자 광선이 지난 비율이다. 행성의 땅은 막는다.
float3 PathVolumeTransmittance(PathVolumeRay ray, float reach, uint4 seed) {
    float3 passed = float3(0.0, 0.0, 0.0);
    [branch]
    if (PathVolumeGround(ray) >= reach) {
        passed = PathVolumePassed(ray, reach, seed);
    }

    return passed;
}

// 볼륨을 걸은 뒤에 산란하거나 끝까지 간다. 무게는 경로의 무게에 곱한다.
struct PathVolumeTurn {
    bool scattered;
    float3 weight;
};

// passed는 끝까지 지난 비율이다.
PathVolumeTurn ChoosePathVolumeTurn(PathVolumeWalk walk, float3 weight, float3 passed, float random) {
    const float3 carried = weight * passed;
    const float ending = max(carried.x, max(carried.y, carried.z));
    const float either = walk.total + ending;
    PathVolumeTurn turn;
    turn.scattered = random * either < walk.total;
    if (turn.scattered) {
        // 고른 후보의 확률은 share ÷ total이고, 산란하기로 한 확률은 total ÷ either다.
        turn.weight = walk.chosen * (either / walk.share);
    } else {
        turn.weight = ending > 0.0 ? passed * (either / ending) : float3(0.0, 0.0, 0.0);
    }

    return turn;
}
