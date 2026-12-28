// 맞은 객체의 표면을 surface cache에서 읽는다(Docs/Design/Renderer 37.5j절 4 — UE LumenSurfaceCacheSampling.ush). 거리장과 광선 추적이
// 함께 쓴다.
//
// include하기 전에 RadiaSurfaceSampling.rsh의 자원을 선언해야 한다.
//
// 사용 예(객체를 아는 추적):
//   const RadiaSurfaceSum sum = SampleRadiaObjects(RadiaMeshHitObjects(sceneRow), position, normal, sampling);
//   lighting = RadiaSurfaceValue(sum);
#pragma once

#include "/Engine/Private/Radia/RadiaSurfaceSampling.rsh"
#include "/Engine/Shared/GlobalDistanceFieldLayout.h"

// 무게의 합이 이만큼이면 더 먼 객체를 읽지 않는다.
static const float RadiaEnoughWeight = 0.9;

// 맞은 객체를 이미 아는 경우의 목록이다. sceneRow가 음수면 비었다.
uint4 RadiaMeshHitObjects(int sceneRow) {
    uint4 objects = GlobalDistanceFieldNoObject.xxxx;
    if (sceneRow >= 0) {
        objects.x = uint(sceneRow) & GlobalDistanceFieldObjectRowMask;
    }

    return objects;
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
