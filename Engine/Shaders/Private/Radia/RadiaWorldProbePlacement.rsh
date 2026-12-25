// Radia world probe의 자리다(Docs/Design/Renderer 37.5n절 4). 위치는 카메라에 상대적인 world(cm)다.
//
// include하기 전에 Buffer<float4> radiaWorldProbeTable을 선언해야 한다.
#pragma once

#include "/Engine/Private/Radia/RadiaWorldProbeMath.rsh"

struct RadiaWorldProbeClipmap {
    float3 corner;
    float cellSize;
    // 지난 갱신의 칸 = 이번 칸 + moved다.
    int3 moved;
    // probe의 광선이 시작하는 거리(cm)다. 칸의 대각선이다.
    float startDistance;
};

RadiaWorldProbeClipmap LoadRadiaWorldProbeClipmap(uint clipmap) {
    const uint row = RadiaWorldProbeTableHead + clipmap * RadiaWorldProbeClipmapRows;
    const float4 corner = radiaWorldProbeTable.Load(int(row + RadiaWorldProbeClipmapCorner));
    const float4 moved = radiaWorldProbeTable.Load(int(row + RadiaWorldProbeClipmapMoved));
    RadiaWorldProbeClipmap placed;
    placed.corner = corner.xyz;
    placed.cellSize = corner.w;
    placed.moved = int3(moved.xyz);
    placed.startDistance = moved.w;
    return placed;
}

float3 RadiaWorldProbePosition(RadiaWorldProbeClipmap placed, uint3 cell) {
    return placed.corner + (float3(cell) + 0.5) * placed.cellSize;
}

struct RadiaWorldProbeSpot {
    // 덮는 clipmap이 없으면 거짓이다.
    bool inside;
    uint clipmap;
    // 섞는 여덟 probe의 첫 칸과, 그 사이의 비율이다.
    uint3 first;
    float3 between;
};

// position을 덮는 가장 고운 clipmap이다.
RadiaWorldProbeSpot FindRadiaWorldProbeSpot(float3 position) {
    const float4 counts = radiaWorldProbeTable.Load(int(RadiaWorldProbeTableCounts));
    const uint clipmaps = min(uint(counts.x), RadiaWorldProbeMaxClipmaps);
    RadiaWorldProbeSpot spot;
    spot.inside = false;
    spot.clipmap = 0u;
    spot.first = uint3(0u, 0u, 0u);
    spot.between = float3(0.0, 0.0, 0.0);
    [loop]
    for (uint clipmap = 0u; clipmap < clipmaps && !spot.inside; ++clipmap) {
        const RadiaWorldProbeClipmap placed = LoadRadiaWorldProbeClipmap(clipmap);
        const float3 at = (position - placed.corner) / placed.cellSize - 0.5;
        if (all(at > 0.0) && all(at < counts.y - 1.0)) {
            spot.inside = true;
            spot.clipmap = clipmap;
            spot.first = uint3(at);
            spot.between = at - float3(spot.first);
        }
    }

    return spot;
}

RadiaWorldProbeCell RadiaWorldProbeCornerCell(RadiaWorldProbeSpot spot, uint corner) {
    RadiaWorldProbeCell place;
    place.cell = spot.first + uint3(corner & 1u, (corner >> 1u) & 1u, corner >> 2u);
    place.clipmap = spot.clipmap;
    return place;
}
