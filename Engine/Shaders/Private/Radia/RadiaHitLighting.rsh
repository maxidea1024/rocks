// 거리장에서 맞은 자리의 표면을 surface cache에서 읽는다(Docs/Design/Renderer 37.5j절 4 — UE
// LumenSoftwareRayTracing.ush EvaluateGlobalDistanceFieldHit). 전역 거리장은 객체를 모르므로 객체 격자에서 찾는다.
//
// include하기 전에 RadiaSurfaceSampling.rsh와 GlobalDistanceFieldPageObjects.rsh의 자원을 선언해야 한다.
//
// 사용 예:
//   const GlobalDistanceFieldHit hit = TraceGlobalDistanceField(ray);
//   if (hit.found) {
//       const float3 position = ray.start + ray.direction * hit.distanceAlong;
//       const float3 normal = GlobalDistanceFieldNormal(position, hit.clipmap);
//       sampling.bias = RadiaGlobalHitBias(hit.clipmap);
//       const RadiaSurfaceSum sum = SampleRadiaObjects(RadiaGlobalHitObjects(position, normal, hit.clipmap), position,
//                                                      normal, sampling);
//       lighting = RadiaSurfaceValue(sum) * RadiaGlobalHitFade(ray, hit);
//   }
#pragma once

#include "/Engine/Private/DistanceField/GlobalDistanceFieldPageObjects.rsh"
#include "/Engine/Private/DistanceField/GlobalDistanceFieldTrace.rsh"
#include "/Engine/Private/Radia/RadiaSurfaceSampling.rsh"

// 객체마다의 거리장에서 맞았을 때의 치우침(cm)이다.
static const float RadiaMeshHitBias = 20.0;
// 무게의 합이 이만큼이면 더 먼 객체를 읽지 않는다.
static const float RadiaEnoughWeight = 0.9;

// 맞은 자리 가까이에 있는 객체 넷이다(격자의 칸). 표면이 놓인 쪽의 칸을 읽도록 법선 쪽으로 voxel 반 개를 옮긴다.
uint4 RadiaGlobalHitObjects(float3 position, float3 normal, uint clipmap) {
    const float halfVoxel = 0.5 * LoadGlobalDistanceFieldClipmap(clipmap).voxelLength;
    return LoadGlobalDistanceFieldObjects(position + normal * halfVoxel, clipmap);
}

float RadiaGlobalHitBias(uint clipmap) {
    return 0.5 * float(GlobalDistanceFieldObjectRangeHalfVoxels) *
           LoadGlobalDistanceFieldClipmap(clipmap).voxelLength;
}

// 맞은 객체를 이미 아는 경우의 목록이다. sceneRow가 음수면 비었다.
uint4 RadiaMeshHitObjects(int sceneRow) {
    uint4 objects = GlobalDistanceFieldNoObject.xxxx;
    if (sceneRow >= 0) {
        objects.x = uint(sceneRow) & GlobalDistanceFieldObjectRowMask;
    }

    return objects;
}

// 표면을 광선 거리로 넓히는 추적은 시작 가까이에서 자기 표면을 맞을 수 있다. 자기 밝기를 다시 읽는 되먹임이 되지
// 않게 시작에서 voxel 하나 안의 것을 지운다.
float RadiaGlobalHitFade(GlobalDistanceFieldRay ray, GlobalDistanceFieldHit hit) {
    const float halfVoxel = 0.5 * LoadGlobalDistanceFieldClipmap(hit.clipmap).voxelLength;
    return ray.expandsByRayDistance ? smoothstep(1.5 * halfVoxel, 2.0 * halfVoxel, hit.distanceAlong) : 1.0;
}

// 객체들의 메시 카드를 가까운 순서로 더한다. 메시 카드가 없는 객체는 건너뛴다.
RadiaSurfaceSum SampleRadiaObjects(uint4 objects, float3 position, float3 normal, RadiaSurfaceSampling sampling) {
    uint rows = 0u;
    radiaInstances.GetDimensions(rows);
    RadiaSurfaceSum sum = MakeRadiaSurfaceSum();
    [loop]
    for (uint index = 0u; index < GlobalDistanceFieldObjectsPerCell && sum.weight < RadiaEnoughWeight; ++index) {
        const uint row = objects[index] & GlobalDistanceFieldObjectRowMask;
        // 격자는 몇 프레임에 한 번 만들므로 없어진 행이 남아 있을 수 있다.
        if (objects[index] != GlobalDistanceFieldNoObject && row < rows) {
            const uint meshCards = radiaInstances.Load(row);
            if (meshCards != RadiaNoMeshCards) {
                AddRadiaMeshCards(sum, meshCards, position, normal, sampling);
            }
        }
    }

    return sum;
}
