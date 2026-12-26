// 지형 heightmap texel의 높이 복원이다(Docs/Design/Renderer 45.2.4·45.2.12절 — UE DecodePackedHeight,
// Common.ush:2312–2328, TERRAIN_ZSCALE 1/128, 지형 2.2절). 정점 읽기(TerrainVertexFetch.rsh)와 voxel화
// compute(VoxelizeTerrain.rsf)가 같은 식을 쓴다.
#pragma once

static const float TerrainHeightZero = 32768.0;
static const float TerrainHeightScale = 1.0 / 128.0;

// heightmap texel의 R·G 16 bit를 local 높이로 바꾼다.
float TerrainDecodeHeight(float2 packed) {
    return (packed.x * 255.0 * 256.0 + packed.y * 255.0 - TerrainHeightZero) * TerrainHeightScale;
}
