// world probe의 광선이다(Docs/Design/Renderer 37.5n절 6). 추적과 필터가 같은 방향을 써야 한다.
#pragma once

#include "/Engine/Private/Math/UnitVectorEncoding.rsh"

// 빗나간 광선의 거리(cm)다. half가 담는 가장 큰 값이다.
static const float RadiaWorldProbeMissDistance = 65504.0;
// 맞은 거리의 상한이다. half에서 빗나간 거리의 바로 아래 값이다.
static const float RadiaWorldProbeMaxHitDistance = 65472.0;

// 구를 side × side칸으로 나눈 칸의 가운데 방향이다.
float3 RadiaWorldProbeRayDirection(uint2 cell, uint side) {
    return DecodeEqualAreaOctahedral((float2(cell) + 0.5) / float(side));
}

// 방향이 드는 칸이다.
uint2 RadiaWorldProbeRayCell(float3 direction, uint side) {
    return min(uint2(EncodeEqualAreaOctahedral(direction) * float(side)), side - 1u);
}
