// directional 광원의 그림자 격자와 객체의 판정이다(Docs/Design/Renderer 37.5i절). CPU 짝은
// Renderer/RadiaShadowGrid.h다.
//
// 광원 공간: 격자의 두 축과 광원 쪽이 축이고, 첫 view의 카메라가 원점인 직교 공간(cm)이다.
//
// include하기 전에 파라미터 묶음이 아래 이름의 자원을 선언해야 한다:
//   Buffer<float4> radiaLightingViews;     view 표와, 그 뒤의 격자 표
//   Buffer<float4> distanceFieldObjects;   장면 거리장의 객체 표
//   Buffer<uint4> radiaCards;              카드 표(지형 — 37.5s절 5)
#pragma once

#include "/Engine/Private/Radia/RadiaCardCommon.rsh"
#include "/Engine/Shared/DistanceFieldSceneLayout.h"
#include "/Engine/Shared/RadiaLightingLayout.h"
#include "/Engine/Shared/RadiaShadowLayout.h"

// 판정을 넓히는 크기(반 크기 대비)다. float 오차로 경계의 타일을 놓치지 않게 한다.
static const float RadiaShadowSlack = 4.0e-6;

struct RadiaShadowGrid {
    float3 axisX;
    float3 axisY;
    float3 toLight;
    float radius;
    uint tilesPerSide;
    uint firstTile;
    uint light;
};

// table은 radiaLightingViews에서 격자 표의 시작이다.
RadiaShadowGrid LoadRadiaShadowGrid(uint table, uint index) {
    const uint base = table + index * RadiaShadowGridFloat4Count;
    const float4 axisX = radiaLightingViews.Load(base + RadiaShadowGridAxisX);
    const float4 axisY = radiaLightingViews.Load(base + RadiaShadowGridAxisY);
    const float4 toLight = radiaLightingViews.Load(base + RadiaShadowGridToLight);
    RadiaShadowGrid grid;
    grid.axisX = axisX.xyz;
    grid.radius = axisX.w;
    grid.axisY = axisY.xyz;
    grid.tilesPerSide = uint(axisY.w);
    grid.toLight = toLight.xyz;
    grid.firstTile = uint(toLight.w);
    grid.light = uint(radiaLightingViews.Load(base + RadiaShadowGridLight).x);
    return grid;
}

float RadiaShadowTileSize(RadiaShadowGrid grid) {
    return 2.0 * grid.radius / float(grid.tilesPerSide);
}

float3 RadiaShadowFromView(RadiaShadowGrid grid, float3 position) {
    return float3(dot(grid.axisX, position), dot(grid.axisY, position), dot(grid.toLight, position));
}

uint RadiaShadowTileIndex(RadiaShadowGrid grid, uint2 tile) {
    return grid.firstTile + tile.y * grid.tilesPerSide + tile.x;
}

// 광원 공간의 위치가 드는 타일이다. 격자 밖이면 거짓이다.
bool FindRadiaShadowTile(RadiaShadowGrid grid, float3 position, out uint tile) {
    const bool inside = max(abs(position.x), abs(position.y)) < grid.radius && position.z > -grid.radius;
    const float2 coordinate = (position.xy + grid.radius) / RadiaShadowTileSize(grid);
    const uint last = grid.tilesPerSide - 1u;
    tile = RadiaShadowTileIndex(grid, min(uint2(max(coordinate, 0.0)), uint2(last, last)));
    return inside;
}

// 객체의 거리장 상자나 지형의 카드 상자를 광원 공간으로 옮긴 것이다.
struct RadiaShadowBox {
    float3 center;
    // 축에 나란한 상자의 반 크기와, 세 축의 반 모서리다.
    float3 halfSize;
    float3 edges[3];
};

RadiaShadowBox LoadRadiaShadowBox(RadiaShadowGrid grid, uint object) {
    const uint base = object * DistanceFieldObjectFloat4Count;
    const float3 cameraHigh = radiaLightingViews.Load(RadiaLightingViewCameraHigh).xyz;
    const float3 cameraLow = radiaLightingViews.Load(RadiaLightingViewCameraLow).xyz;
    const float3 origin = distanceFieldObjects.Load(base + DistanceFieldObjectCenterHigh).xyz - cameraHigh;
    const float4 worldX = distanceFieldObjects.Load(base + DistanceFieldObjectVolumeToWorld);
    const float4 worldY = distanceFieldObjects.Load(base + DistanceFieldObjectVolumeToWorld + 1u);
    const float4 worldZ = distanceFieldObjects.Load(base + DistanceFieldObjectVolumeToWorld + 2u);
    const float3 extent = distanceFieldObjects.Load(base + DistanceFieldObjectVolumeExtent).xyz;
    RadiaShadowBox box;
    box.center = RadiaShadowFromView(grid, origin + (float3(worldX.w, worldY.w, worldZ.w) - cameraLow));
    box.edges[0] = RadiaShadowFromView(grid, float3(worldX.x, worldY.x, worldZ.x) * extent.x);
    box.edges[1] = RadiaShadowFromView(grid, float3(worldX.y, worldY.y, worldZ.y) * extent.y);
    box.edges[2] = RadiaShadowFromView(grid, float3(worldX.z, worldY.z, worldZ.z) * extent.z);
    box.halfSize = abs(box.edges[0]) + abs(box.edges[1]) + abs(box.edges[2]);
    return box;
}

RadiaShadowBox LoadRadiaShadowHeightfieldBox(RadiaShadowGrid grid, uint cardIndex) {
    const RadiaCardData card = LoadRadiaCard(cardIndex);
    const float3 cameraHigh = radiaLightingViews.Load(RadiaLightingViewCameraHigh).xyz;
    const float3 cameraLow = radiaLightingViews.Load(RadiaLightingViewCameraLow).xyz;
    precise const float3 center = (card.originHigh - cameraHigh) + (card.originLow - cameraLow);
    RadiaShadowBox box;
    box.center = RadiaShadowFromView(grid, center);
    box.edges[0] = RadiaShadowFromView(grid, card.axisX * card.halfExtent.x);
    box.edges[1] = RadiaShadowFromView(grid, card.axisY * card.halfExtent.y);
    box.edges[2] = RadiaShadowFromView(grid, card.axisZ * card.halfExtent.z);
    box.halfSize = abs(box.edges[0]) + abs(box.edges[1]) + abs(box.edges[2]);
    return box;
}

// 목록의 번호(객체 번호나 RadiaHeightfieldEntry | 카드 번호)가 가리키는 것의 상자다.
RadiaShadowBox LoadRadiaShadowCasterBox(RadiaShadowGrid grid, uint caster) {
    RadiaShadowBox box;
    [branch]
    if ((caster & RadiaHeightfieldEntry) != 0u) {
        box = LoadRadiaShadowHeightfieldBox(grid, caster & RadiaHeightfieldCardMask);
    } else {
        box = LoadRadiaShadowBox(grid, caster);
    }

    return box;
}

// 광원 평면의 정사각형이 상자의 그림자와 만나는가다. 정사각형의 두 축과, 세 모서리의 수직이 분리축이다.
bool RadiaShadowBoxTouches(RadiaShadowBox box, float2 squareCenter, float squareHalf) {
    const float2 delta = squareCenter - box.center.xy;
    bool touches = all(abs(delta) <= box.halfSize.xy + squareHalf);
    [unroll]
    for (uint axis = 0u; axis < 3u; ++axis) {
        const float2 normal = float2(-box.edges[axis].y, box.edges[axis].x);
        const float reach = abs(dot(box.edges[0].xy, normal)) + abs(dot(box.edges[1].xy, normal)) +
                            abs(dot(box.edges[2].xy, normal)) + squareHalf * (abs(normal.x) + abs(normal.y));
        touches = touches && abs(dot(delta, normal)) <= reach;
    }

    return touches;
}

// corner(타일)에서 시작하는 한 변 tiles개의 정사각형이 상자와 만나는가다.
bool RadiaShadowTilesTouch(RadiaShadowGrid grid, RadiaShadowBox box, uint2 corner, uint tiles) {
    const float tileSize = RadiaShadowTileSize(grid);
    const float squareHalf = 0.5 * tileSize * float(tiles);
    const float2 squareCenter = float2(corner) * tileSize - grid.radius + squareHalf;
    return RadiaShadowBoxTouches(box, squareCenter, squareHalf + grid.radius * RadiaShadowSlack);
}
