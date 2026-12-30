// 이종 볼륨 voxel 격자 칸 값·표본이다(Docs/Design/Renderer 47.5f절 HV7b1 — UE HeterogeneousVolumesVoxelGridTypes.ush·
// HeterogeneousVolumesVoxelGridUtils.ush·HeterogeneousVolumesVoxelGridRenderingUtils.ush EvalExtinctionOutOfFrustum). C++
// Renderer/HeterogeneousVolumeVoxelGrid.h(PackHeterogeneousVolumeGridCell·SampleHeterogeneousVolumeGridReference)와 같은
// 식이다.
//   - top·indirection 칸 = (번호 << 3) | 해상도(3 bit), 번호 0x1FFFFFFF = 할당되지 않음, 해상도 0 = 빈 칸이다.
//   - bottom voxel = uint 둘(half x | y << 16, half z)이다.
//
// 표본(HeterogeneousVolumeGridExtinction)을 쓰려면 include 전에 buffer 이름 셋을 정의한다:
//   #define HETEROGENEOUS_VOLUME_GRID_TOP heterogeneousVolumeGridTopInput                 // top 칸(uint Buffer)
//   #define HETEROGENEOUS_VOLUME_GRID_INDIRECTION heterogeneousVolumeGridIndirectionInput // indirection 칸
//   #define HETEROGENEOUS_VOLUME_GRID_EXTINCTION heterogeneousVolumeGridExtinctionInput   // bottom 소멸
#pragma once

#include "/Engine/Private/Math/MortonOrder.rsh"

// 빈 번호(UE EMPTY_VOXEL_INDEX — C++ HeterogeneousVolumeVoxelGridEmptyIndex)다.
#define HETEROGENEOUS_VOLUME_GRID_EMPTY_INDEX 0x1FFFFFFFu

uint HeterogeneousVolumeGridPackCell(uint index, uint resolution) {
    return (index << 3u) | (resolution & 7u);
}

uint HeterogeneousVolumeGridCellIndex(uint cell) {
    return cell >> 3u;
}

uint HeterogeneousVolumeGridCellResolution(uint cell) {
    return cell & 7u;
}

bool HeterogeneousVolumeGridCellAllocated(uint cell) {
    return HeterogeneousVolumeGridCellIndex(cell) != HETEROGENEOUS_VOLUME_GRID_EMPTY_INDEX;
}

// half 셋 묶기·풀기다(UE SetExtinction·GetExtinction).
uint2 HeterogeneousVolumeGridPackHalf3(float3 value) {
    return uint2(f32tof16(value.x) | (f32tof16(value.y) << 16u), f32tof16(value.z));
}

float3 HeterogeneousVolumeGridUnpackHalf3(uint2 packed) {
    return float3(f16tof32(packed.x), f16tof32(packed.x >> 16u), f16tof32(packed.y));
}

// top 칸 선형 번호와 그 반대다(UE GetLinearIndex·GetVoxelIndex — x가 가장 빠르다).
uint HeterogeneousVolumeGridLinearIndex(uint3 cell, uint3 resolution) {
    return cell.x + resolution.x * (cell.y + resolution.y * cell.z);
}

uint3 HeterogeneousVolumeGridCellOf(uint linearIndex, uint3 resolution) {
    return uint3(linearIndex % resolution.x, (linearIndex / resolution.x) % resolution.y, linearIndex / (resolution.x * resolution.y));
}

// top 칸 box다(UE CalcVoxelBounds — min + 크기 × (번호 ÷ 해상도)).
void HeterogeneousVolumeGridCellBounds(uint3 cell, float3 gridMin, float3 gridSize, uint3 resolution, out float3 low,
                                       out float3 high) {
    low = gridMin + gridSize * (float3(cell) / float3(resolution));
    high = gridMin + gridSize * (float3(cell + 1u) / float3(resolution));
}

#if defined(HETEROGENEOUS_VOLUME_GRID_TOP) && defined(HETEROGENEOUS_VOLUME_GRID_INDIRECTION) && \
    defined(HETEROGENEOUS_VOLUME_GRID_EXTINCTION)
// 점 P(격자 min과 같은 공간)의 bottom voxel 번호다(UE EvalExtinctionOutOfFrustum — 상수 보간). u = (P − min) ÷ 크기가
// [0, 1] 밖이거나 칸이 할당되지 않았으면 거짓이다. top 칸 = min(trunc(u·R), R − 1)(47.5f절 결정 — u = 1)이다.
bool HeterogeneousVolumeGridVoxel(float3 P, float3 gridMin, float3 gridSize, uint3 resolution, bool indirection,
                                  out uint voxel) {
    voxel = 0u;
    const float3 u = (P - gridMin) / gridSize;
    if (any(u < 0.0) || any(u > 1.0)) {
        return false;
    }

    const float3 scaled = u * float3(resolution);
    const uint3 cell = min(uint3(scaled), resolution - 1u);
    const uint top = HETEROGENEOUS_VOLUME_GRID_TOP[HeterogeneousVolumeGridLinearIndex(cell, resolution)];
    if (!HeterogeneousVolumeGridCellAllocated(top)) {
        return false;
    }

    float3 at = frac(scaled);
    uint bottom = top;
    if (indirection) {
        const uint indirectionResolution = max(HeterogeneousVolumeGridCellResolution(top), 1u);
        const float3 q = at * float(indirectionResolution);
        const uint3 indirectionCell = min(uint3(q), uint3(indirectionResolution - 1u, indirectionResolution - 1u,
                                                          indirectionResolution - 1u));
        bottom = HETEROGENEOUS_VOLUME_GRID_INDIRECTION[HeterogeneousVolumeGridCellIndex(top) +
                                                        MortonEncode3D(indirectionCell)];
        if (!HeterogeneousVolumeGridCellAllocated(bottom)) {
            return false;
        }

        at = frac(q);
    }

    const uint bottomResolution = max(HeterogeneousVolumeGridCellResolution(bottom), 1u);
    const uint3 bottomCell =
        min(uint3(at * float(bottomResolution)),
            uint3(bottomResolution - 1u, bottomResolution - 1u, bottomResolution - 1u));
    voxel = HeterogeneousVolumeGridCellIndex(bottom) + MortonEncode3D(bottomCell);
    return true;
}

// 점 P의 격자 소멸이다(밖·빈 칸은 0).
float3 HeterogeneousVolumeGridExtinction(float3 P, float3 gridMin, float3 gridSize, uint3 resolution, bool indirection) {
    uint voxel;
    if (!HeterogeneousVolumeGridVoxel(P, gridMin, gridSize, resolution, indirection, voxel)) {
        return float3(0.0, 0.0, 0.0);
    }

    return HeterogeneousVolumeGridUnpackHalf3(
        uint2(HETEROGENEOUS_VOLUME_GRID_EXTINCTION[2u * voxel], HETEROGENEOUS_VOLUME_GRID_EXTINCTION[2u * voxel + 1u]));
}
#endif
