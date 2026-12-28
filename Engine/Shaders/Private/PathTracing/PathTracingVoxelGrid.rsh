// 경로가 지나는 이질 볼륨의 격자다(Docs/Design/RayScene 13.8절, UE PathTracingHeterogeneousVolumes.ush와
// HeterogeneousVolumesVoxelGridTraversal.ush).
//
// 볼륨들의 상자를 큰 칸으로 나누고, 큰 칸마다 소멸의 가장 큰 값을 안다. 광선은 큰 칸의 경계마다 멈춘다. 격자의 배치와 칸 값은
// HeterogeneousVolumes/HeterogeneousVolumeVoxelGridSampling.rsh의 것이다.
//
// 버퍼는 PathTracingParameters의 것을 읽는다. 다른 곳에서 읽으려면 include 전에 PATH_GRID_TOP, PATH_GRID_INDIRECTION,
// PATH_GRID_DENSEST, PATH_GRID_EXTINCTION을 정의한다. 산란과 발광은 PATH_TRACING_GRID_MEDIUM을 정의한 셰이더만 읽고, 그때
// PATH_GRID_SCATTERING과 PATH_GRID_EMISSION도 바꿀 수 있다.
//
// 사용 예:
//   const PathVoxelGrid grid = LoadPathVoxelGrid(pathTracingVolumes);
//   const float2 span = PathVoxelGridSpan(grid, start, direction);
//   int3 cell = PathVoxelCellAt(grid, start + direction * span.x);
//   const float edge = NextPathVoxelEdge(grid, start, direction, cell);   // 다음 칸까지의 거리
#pragma once

#ifndef PATH_GRID_TOP
#define PATH_GRID_TOP pathTracingGridTop
#define PATH_GRID_INDIRECTION pathTracingGridIndirection
#define PATH_GRID_DENSEST pathTracingGridDensest
#define PATH_GRID_EXTINCTION pathTracingGridExtinction
#define PATH_GRID_SCATTERING pathTracingGridScattering
#define PATH_GRID_EMISSION pathTracingGridEmission
#endif

#define HETEROGENEOUS_VOLUME_GRID_TOP PATH_GRID_TOP
#define HETEROGENEOUS_VOLUME_GRID_INDIRECTION PATH_GRID_INDIRECTION
#define HETEROGENEOUS_VOLUME_GRID_EXTINCTION PATH_GRID_EXTINCTION
#include "/Engine/Private/HeterogeneousVolumes/HeterogeneousVolumeVoxelGridSampling.rsh"
#include "/Engine/Private/PathTracing/PathTracingAtmosphere.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

struct PathVoxelGrid {
    // 상자의 가장 작은 꼭짓점(카메라에 상대적)과 크기(cm)다.
    float3 low;
    float3 size;
    int3 cells;
    bool indirection;
};

// 격자 안의 한 자리다(1/cm). 산란과 발광은 PATH_TRACING_GRID_MEDIUM을 정의한 셰이더에서만 0이 아니다.
struct PathVoxelMedium {
    float3 extinction;
    float3 scattering;
    float3 emission;
};

PathVoxelGrid LoadPathVoxelGrid(ByteAddressBuffer volumes) {
    const float4 first = asfloat(volumes.Load4(PathVolumeGridRow * 16u));
    PathVoxelGrid grid;
    grid.low = first.xyz;
    grid.size = asfloat(volumes.Load3(PathVolumeGridRow * 16u + 16u));
    grid.cells = int3(asfloat(volumes.Load3(PathVolumeGridRow * 16u + 32u)));
    grid.indirection = first.w > 0.0;
    return grid;
}

float PathVoxelSlope(float direction) {
    return abs(direction) < 1.0e-20 ? 1.0e-20 : direction;
}

// 광선이 상자에 들어가고 나오는 거리다. 만나지 않으면 끝이 시작보다 작다.
float2 PathVoxelGridSpan(PathVoxelGrid grid, float3 start, float3 direction) {
    const float3 slope =
        float3(PathVoxelSlope(direction.x), PathVoxelSlope(direction.y), PathVoxelSlope(direction.z));
    const float3 first = (grid.low - start) / slope;
    const float3 last = (grid.low + grid.size - start) / slope;
    const float3 entering = min(first, last);
    const float3 leaving = max(first, last);
    return float2(max(max(entering.x, max(entering.y, entering.z)), 0.0), min(leaving.x, min(leaving.y, leaving.z)));
}

int3 PathVoxelCellAt(PathVoxelGrid grid, float3 position) {
    const float3 at = (position - grid.low) / grid.size * float3(grid.cells);
    return clamp(int3(floor(at)), int3(0, 0, 0), grid.cells - 1);
}

// 한 축에서 칸 cell을 나가는 면까지의 거리다. low와 size는 상자의 것이다. 상자의 면은 PathVoxelGridSpan이 막으므로
// PathNoDistance다.
float PathVoxelPlane(float low, float size, int cells, float start, float direction, int cell) {
    const int side = direction > 0.0 ? cell + 1 : cell;
    const bool inner = side > 0 && side < cells && abs(direction) >= 1.0e-20;
    return inner ? (low + size * (float(side) / float(cells)) - start) / direction : PathNoDistance;
}

float3 PathVoxelPlanes(PathVoxelGrid grid, float3 start, float3 direction, int3 cell) {
    return float3(PathVoxelPlane(grid.low.x, grid.size.x, grid.cells.x, start.x, direction.x, cell.x),
                  PathVoxelPlane(grid.low.y, grid.size.y, grid.cells.y, start.y, direction.y, cell.y),
                  PathVoxelPlane(grid.low.z, grid.size.z, grid.cells.z, start.z, direction.z, cell.z));
}

float NextPathVoxelEdge(PathVoxelGrid grid, float3 start, float3 direction, int3 cell) {
    const float3 planes = PathVoxelPlanes(grid, start, direction, cell);
    return min(planes.x, min(planes.y, planes.z));
}

int AdvancePathVoxelAxis(int cell, float direction, float plane, float along) {
    return plane <= along ? (direction > 0.0 ? cell + 1 : cell - 1) : cell;
}

// along까지 온 광선이 있는 칸이다. 면에 닿은 축만 옮긴다.
int3 AdvancePathVoxelCell(PathVoxelGrid grid, float3 start, float3 direction, int3 cell, float along) {
    const float3 planes = PathVoxelPlanes(grid, start, direction, cell);
    return int3(AdvancePathVoxelAxis(cell.x, direction.x, planes.x, along),
                AdvancePathVoxelAxis(cell.y, direction.y, planes.y, along),
                AdvancePathVoxelAxis(cell.z, direction.z, planes.z, along));
}

float PathVoxelDensest(PathVoxelGrid grid, int3 cell) {
    const uint number = HeterogeneousVolumeGridLinearIndex(uint3(cell), uint3(grid.cells));
    return asfloat(PATH_GRID_DENSEST[2u * number + 1u]);
}

PathVoxelMedium PathVoxelMediumAt(PathVoxelGrid grid, float3 position) {
    PathVoxelMedium medium = (PathVoxelMedium)0;
    uint voxel;
    if (HeterogeneousVolumeGridVoxel(position, grid.low, grid.size, uint3(grid.cells), grid.indirection, voxel)) {
        const uint first = 2u * voxel;
        medium.extinction = HeterogeneousVolumeGridUnpackHalf3(
            uint2(PATH_GRID_EXTINCTION[first], PATH_GRID_EXTINCTION[first + 1u]));
#ifdef PATH_TRACING_GRID_MEDIUM
        medium.scattering = HeterogeneousVolumeGridUnpackHalf3(
            uint2(PATH_GRID_SCATTERING[first], PATH_GRID_SCATTERING[first + 1u]));
        medium.emission =
            HeterogeneousVolumeGridUnpackHalf3(uint2(PATH_GRID_EMISSION[first], PATH_GRID_EMISSION[first + 1u]));
#endif
    }

    return medium;
}
