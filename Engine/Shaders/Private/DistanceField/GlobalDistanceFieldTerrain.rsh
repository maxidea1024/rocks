// 한 점에서 지형 표면까지의 거리다(Docs/Design/Renderer 37.5s절 3 — UE HeightfieldLightingShared.ush,
// GlobalDistanceFieldHeightfields.usf의 ComputeHeightfieldDistance). 점의 바로 아래(지형의 local Z 방향) 표면점에서
// 법선 방향으로 잰다. 지형은 두께가 있는 껍질이라 그보다 깊으면 거리가 다시 는다.
//
// CPU 짝은 Renderer/GlobalDistanceFieldTerrain.h다.
//
// include하기 전에 GlobalDistanceFieldUpdate.rsh와 다음 자원의 선언이 있어야 한다:
//   Buffer<float4> globalFieldTerrains            지형마다 GlobalDistanceFieldTerrainFloat4Count개
//   Texture2D globalFieldTerrainHeightmap         R·G가 높이 16 bit다
//   Texture2D globalFieldTerrainHoles(+ Sampler)  구멍의 무게다. 구멍 channel이 없으면 읽지 않는다
#pragma once

#include "/Engine/Private/VertexInput/TerrainHeight.rsh"

// 구멍의 무게가 이만큼이면 표면이 없다(UE와 같다).
static const float GlobalFieldTerrainHoleWeight = 0.5;

struct GlobalFieldTerrain {
    float4 texels;
    float4 quads;
    float4 holeScaleBias;
    float4 worldToLocal[3];
    float4 localToWorld[3];
    float3 center;
    float3 extent;
    // world 1 cm의 local 길이다(X, Y).
    float2 localPerWorld;
    float2 holeOffset;
    float thickness;
    uint sceneRow;
    // GlobalDistanceFieldTerrainInField와 GlobalDistanceFieldTerrainHasCard다.
    uint uses;
};

float4 GlobalFieldTerrainRow(uint terrain, uint slot) {
    return globalFieldTerrains.Load(int(terrain * GlobalDistanceFieldTerrainFloat4Count + slot));
}

GlobalFieldTerrain LoadGlobalFieldTerrain(uint terrain) {
    GlobalFieldTerrain result;
    result.texels = GlobalFieldTerrainRow(terrain, GlobalDistanceFieldTerrainTexels);
    result.quads = GlobalFieldTerrainRow(terrain, GlobalDistanceFieldTerrainQuads);
    result.holeScaleBias = GlobalFieldTerrainRow(terrain, GlobalDistanceFieldTerrainHoleScaleBias);
    result.worldToLocal[0] = GlobalFieldTerrainRow(terrain, GlobalDistanceFieldTerrainWorldToLocal);
    result.worldToLocal[1] = GlobalFieldTerrainRow(terrain, GlobalDistanceFieldTerrainWorldToLocal + 1u);
    result.worldToLocal[2] = GlobalFieldTerrainRow(terrain, GlobalDistanceFieldTerrainWorldToLocal + 2u);
    result.localToWorld[0] = GlobalFieldTerrainRow(terrain, GlobalDistanceFieldTerrainLocalToWorld);
    result.localToWorld[1] = GlobalFieldTerrainRow(terrain, GlobalDistanceFieldTerrainLocalToWorld + 1u);
    result.localToWorld[2] = GlobalFieldTerrainRow(terrain, GlobalDistanceFieldTerrainLocalToWorld + 2u);
    const float4 center = GlobalFieldTerrainRow(terrain, GlobalDistanceFieldTerrainCenter);
    const float4 extent = GlobalFieldTerrainRow(terrain, GlobalDistanceFieldTerrainExtent);
    const float4 hole = GlobalFieldTerrainRow(terrain, GlobalDistanceFieldTerrainHoleOffset);
    const float4 row = GlobalFieldTerrainRow(terrain, GlobalDistanceFieldTerrainRow);
    result.center = center.xyz;
    result.extent = extent.xyz;
    result.localPerWorld = float2(center.w, extent.w);
    result.holeOffset = hole.xy;
    result.thickness = hole.z;
    result.sceneRow = uint(row.x) | (uint(row.y) << 16u);
    result.uses = uint(row.z);
    return result;
}

// 한 변의 local 길이(칸 수)다.
float GlobalFieldTerrainSide(GlobalFieldTerrain terrain) {
    return terrain.quads.y * terrain.quads.z;
}

// local 위치가 드는 subsection이다.
float2 GlobalFieldTerrainSubsection(GlobalFieldTerrain terrain, float2 local) {
    return clamp(floor(local / terrain.quads.y), 0.0, terrain.quads.z - 1.0);
}

float GlobalFieldTerrainTexelHeight(int2 texel) {
    return TerrainDecodeHeight(globalFieldTerrainHeightmap.Load(int3(texel, 0)).xy);
}

// local 위치의 높이다. subsection은 이웃한 변의 texel을 두 번 담으므로 그 안에서만 섞는다. 두 byte로 나눈 높이를
// 필터로 섞으면 GPU의 필터 정밀도만큼 튀므로 texel 넷을 직접 섞는다.
float GlobalFieldTerrainHeight(GlobalFieldTerrain terrain, float2 local) {
    const float2 subsection = GlobalFieldTerrainSubsection(terrain, local);
    const float largest = round(terrain.quads.x * terrain.quads.y);
    const float2 position = clamp((local - subsection * terrain.quads.y) * terrain.quads.x, 0.0, largest);
    const float2 lower = min(floor(position), max(largest - 1.0, 0.0));
    const float2 weight = position - lower;
    const int2 origin = int2(terrain.texels.xy + subsection * terrain.texels.zw + lower + 0.5);
    const int step = largest > 0.0 ? 1 : 0;
    const float top = lerp(GlobalFieldTerrainTexelHeight(origin),
                           GlobalFieldTerrainTexelHeight(origin + int2(step, 0)), weight.x);
    const float bottom = lerp(GlobalFieldTerrainTexelHeight(origin + int2(0, step)),
                              GlobalFieldTerrainTexelHeight(origin + int2(step, step)), weight.x);
    return lerp(top, bottom, weight.y);
}

bool IsGlobalFieldTerrainHole(GlobalFieldTerrain terrain, float2 local) {
    if (terrain.quads.w < 0.0) {
        return false;
    }

    const float2 subsection = GlobalFieldTerrainSubsection(terrain, local);
    const float2 uv = (local - subsection * terrain.quads.y) * terrain.holeScaleBias.xy + terrain.holeScaleBias.zw +
                      subsection * terrain.holeOffset;
    const float4 weights = globalFieldTerrainHoles.SampleLevel(globalFieldTerrainHolesSampler, uv, 0.0);
    const float4 mask = float4(terrain.quads.w == 0.0 ? 1.0 : 0.0, terrain.quads.w == 1.0 ? 1.0 : 0.0,
                               terrain.quads.w == 2.0 ? 1.0 : 0.0, terrain.quads.w == 3.0 ? 1.0 : 0.0);
    return dot(weights, mask) >= GlobalFieldTerrainHoleWeight;
}

float3 GlobalFieldTerrainVector(GlobalFieldTerrain terrain, float3 local) {
    return float3(dot(terrain.localToWorld[0].xyz, local), dot(terrain.localToWorld[1].xyz, local),
                  dot(terrain.localToWorld[2].xyz, local));
}

// 점의 아래 표면점이다. 지형의 밖이거나 구멍이면 found가 거짓이다.
struct GlobalFieldTerrainSurface {
    float3 position;
    float3 normal;
    bool found;
};

GlobalFieldTerrainSurface FindGlobalFieldTerrainSurface(GlobalFieldTerrain terrain, float3 position) {
    GlobalFieldTerrainSurface surface = (GlobalFieldTerrainSurface)0;
    const float side = GlobalFieldTerrainSide(terrain);
    const float2 local = float2(dot(terrain.worldToLocal[0], float4(position, 1.0)),
                                dot(terrain.worldToLocal[1], float4(position, 1.0)));
    if (all(local >= 0.0) && all(local <= side) && !IsGlobalFieldTerrainHole(terrain, local)) {
        const float height = GlobalFieldTerrainHeight(terrain, local);
        const float3 origin = float3(terrain.localToWorld[0].w, terrain.localToWorld[1].w, terrain.localToWorld[2].w);
        surface.position = origin + GlobalFieldTerrainVector(terrain, float3(local, height));
        // voxel 하나만큼 떨어진 네 높이의 기울기다.
        const float2 reach = GlobalFieldVoxelLength() * terrain.localPerWorld;
        const float2 lower = max(local - reach, 0.0);
        const float2 upper = min(local + reach, side);
        const float slopeX = GlobalFieldTerrainHeight(terrain, float2(upper.x, local.y)) -
                             GlobalFieldTerrainHeight(terrain, float2(lower.x, local.y));
        const float slopeY = GlobalFieldTerrainHeight(terrain, float2(local.x, upper.y)) -
                             GlobalFieldTerrainHeight(terrain, float2(local.x, lower.y));
        const float3 alongX = GlobalFieldTerrainVector(terrain, float3(upper.x - lower.x, 0.0, slopeX));
        const float3 alongY = GlobalFieldTerrainVector(terrain, float3(0.0, upper.y - lower.y, slopeY));
        const float3 up = GlobalFieldTerrainVector(terrain, float3(0.0, 0.0, 1.0));
        const float3 normal = cross(alongX, alongY);
        // 뒤집힌 변환에서도 지형의 위를 본다.
        surface.normal = normalize(dot(normal, up) < 0.0 ? -normal : normal);
        surface.found = true;
    }

    return surface;
}

// 표면에서 점까지의 거리다. 껍질보다 깊으면 껍질의 아래 면에서 잰다.
float GlobalFieldTerrainSurfaceDistance(GlobalFieldTerrain terrain, GlobalFieldTerrainSurface surface,
                                        float3 position) {
    const float distance = dot(surface.normal, position - surface.position);
    return distance < -terrain.thickness ? -terrain.thickness - distance : distance;
}

// 이 pass가 보는 지형 가운데 쓰임새가 use이고 점을 덮는 첫 지형이다. 없으면 found가 거짓이다. reach는 상자의 밖으로
// 더 보는 거리다.
struct GlobalFieldTerrainHit {
    float distance;
    uint sceneRow;
    bool found;
};

GlobalFieldTerrainHit GlobalFieldDistanceToTerrains(float3 position, float reach, uint use) {
    GlobalFieldTerrainHit hit = (GlobalFieldTerrainHit)0;
    const uint2 range = GlobalDistanceFieldUpdateRoot.terrains.xy;
    [loop]
    for (uint index = 0u; index < range.x && !hit.found; ++index) {
        const GlobalFieldTerrain terrain = LoadGlobalFieldTerrain(range.y + index);
        if ((terrain.uses & use) != 0u &&
            GlobalFieldBoxDistanceSquared(terrain.center, terrain.extent, position, 0.0) < reach * reach) {
            const GlobalFieldTerrainSurface surface = FindGlobalFieldTerrainSurface(terrain, position);
            if (surface.found) {
                hit.distance = GlobalFieldTerrainSurfaceDistance(terrain, surface, position);
                hit.sceneRow = terrain.sceneRow;
                hit.found = true;
            }
        }
    }

    return hit;
}
