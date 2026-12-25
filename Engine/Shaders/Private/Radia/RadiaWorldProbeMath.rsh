// Radia world probe의 자원 없는 함수다(Docs/Design/Renderer 37.5n절, UE LumenRadianceCacheCommon.ush·
// LumenRadianceCacheInterpolation.ush). "칸"은 clipmap의 격자 하나이고 probe는 그 가운데에 있다.
#pragma once

#include "/Engine/Shared/RadiaWorldProbeLayout.h"

struct RadiaWorldProbeCell {
    uint3 cell;
    uint clipmap;
};

// 칸 표에서의 번호다. grid는 격자의 한 변이다.
uint RadiaWorldProbeCellNumber(RadiaWorldProbeCell place, uint grid) {
    return ((place.clipmap * grid + place.cell.z) * grid + place.cell.y) * grid + place.cell.x;
}

RadiaWorldProbeCell RadiaWorldProbeCellOf(uint number, uint grid) {
    RadiaWorldProbeCell place;
    place.cell.x = number % grid;
    place.cell.y = (number / grid) % grid;
    place.cell.z = (number / (grid * grid)) % grid;
    place.clipmap = number / (grid * grid * grid);
    return place;
}

uint PackRadiaWorldProbeCell(RadiaWorldProbeCell place) {
    return place.cell.x | (place.cell.y << RadiaWorldProbeCellBits) | (place.cell.z << (2u * RadiaWorldProbeCellBits)) |
           (place.clipmap << (3u * RadiaWorldProbeCellBits));
}

RadiaWorldProbeCell UnpackRadiaWorldProbeCell(uint packed) {
    RadiaWorldProbeCell place;
    place.cell = uint3(packed, packed >> RadiaWorldProbeCellBits, packed >> (2u * RadiaWorldProbeCellBits)) &
                 RadiaWorldProbeCellMask;
    place.clipmap = packed >> (3u * RadiaWorldProbeCellBits);
    return place;
}

// 칸 표의 값이 읽을 수 있는 probe인가, 자리가 있는 probe인가다.
bool RadiaWorldProbeReadable(uint entry) {
    return (entry & RadiaWorldProbeUnreadable) == 0u;
}

bool RadiaWorldProbePlaced(uint entry) {
    return entry < RadiaWorldProbeMarked;
}

uint RadiaWorldProbeNumber(uint entry) {
    return entry & ~RadiaWorldProbeUnreadable;
}

// 추적한 지 updates번 지난 probe의 급한 정도다(1 – 15, 작을수록 급하다). 먼 clipmap은 덜 급하다.
uint RadiaWorldProbeRankOf(uint updates, uint clipmap) {
    return RadiaWorldProbeRankCount - 1u - min(firstbithigh(max(updates / (clipmap + 1u), 1u)), 14u);
}

struct RadiaWorldProbeRay {
    // probe에서 읽을 방향(단위 벡터)이다.
    float3 direction;
    // 빛에 곱해, 읽는 자리와 probe에서 본 입체각의 차를 맞춘다. 구 전체의 평균은 1이다.
    float scale;
};

// probe에서 offset만큼 떨어진 자리의 광선이 probe 둘레의 구(반지름 radius > |offset|)와 만나는 점을 probe에서 본
// 방향이다. 먼 빛이 그 구에 있다고 보는 셈이다.
RadiaWorldProbeRay ReprojectRadiaWorldProbe(float3 offset, float3 direction, float radius) {
    const float along = dot(offset, direction);
    const float reach = sqrt(max(along * along - dot(offset, offset) + radius * radius, 0.0)) - along;
    const float3 onSphere = offset + direction * reach;
    RadiaWorldProbeRay ray;
    ray.direction = onSphere / max(length(onSphere), 1.0e-6);
    ray.scale = reach * reach / max(radius * dot(onSphere, direction), 1.0e-6);
    return ray;
}
