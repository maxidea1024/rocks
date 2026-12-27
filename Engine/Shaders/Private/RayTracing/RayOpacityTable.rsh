// 불투명도 테이블의 작은 삼각형 번호다(Docs/Design/RayScene 8.2.1절). C++ Renderer/Private/RayOpacityTable.h와 같은 식이다.
//
// 한 변을 n = 2^level로 나눈 자리 (x, y)의 bit 번호는 y * n + x다. x + y < n이면 바로 선 작은 삼각형이고, 아니면
// (n - 1 - x, n - 1 - y) 칸의 뒤집힌 작은 삼각형이다.
//
// 사용 예:
//   const uint bit = RayOpacityBitOf(barycentrics, level);          // 맞은 자리의 bit
//   const float2 center = RayOpacityCenterOf(bit, level);           // 그 작은 삼각형의 가운데
#pragma once

#include "/Engine/Shared/RaySceneLayout.h"

// barycentrics는 정점 1과 2의 무게다.
uint RayOpacityBitOf(float2 barycentrics, uint level) {
    const uint side = 1u << level;
    const float2 scaled = saturate(barycentrics) * float(side);
    uint2 cell = min(uint2(scaled), side - 1u);
    // 빗변 위의 자리는 바깥 칸으로 떨어질 수 있다. 그 칸의 번호는 뒤집힌 작은 삼각형의 것이라 안쪽으로 당긴다.
    cell.y = min(cell.y, side - 1u - cell.x);
    const float2 inside = scaled - float2(cell);
    const bool flipped = inside.x + inside.y > 1.0 && cell.x + cell.y + 1u < side;
    const uint2 place = flipped ? side - 1u - cell : cell;
    return (place.y << level) + place.x;
}

// 작은 삼각형 가운데의 무게다.
float2 RayOpacityCenterOf(uint bit, uint level) {
    const uint side = 1u << level;
    const uint2 place = uint2(bit & (side - 1u), bit >> level);
    const bool flipped = place.x + place.y >= side;
    const float2 cell = float2(flipped ? side - 1u - place : place);
    return (cell + (flipped ? 2.0 / 3.0 : 1.0 / 3.0)) / float(side);
}
