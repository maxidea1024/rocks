// 볼륨 머티리얼 voxel화 atlas 배치다(Docs/Design/Renderer 40.5i절 VF5 — C++ 짝 Renderer/VolumetricFogVoxelize.h).
// slice를 격자 x × y tile로 펼쳐 한 행에 floor(최대 폭 ÷ 격자 x)개씩 놓는다. 격자는 공유 slot Fog의
// volumetricFogGridSize다(include하는 쪽이 VolumetricFogCommon.rsh를 먼저 include한다). 그리기 하나의 instance는
// (묶음 인스턴스 × 격자 z)이고 instance 번호 = 인스턴스 번호 × 격자 z + slice다.
#ifndef ROCKS_VOLUMETRIC_FOG_VOXELIZE_COMMON_RSH
#define ROCKS_VOLUMETRIC_FOG_VOXELIZE_COMMON_RSH

#include "/Engine/Shared/VolumetricFogVoxelizeLayout.h"

uint VolumetricFogVoxelTilesPerRow() {
    return max(uint(VOLUMETRIC_FOG_VOXEL_ATLAS_MAX_WIDTH) / max(volumetricFogGridSize.x, 1u), 1u);
}

// slice의 tile 원점(texel)이다.
uint2 VolumetricFogVoxelTileOrigin(uint slice) {
    const uint tiles = VolumetricFogVoxelTilesPerRow();
    return uint2(slice % tiles, slice / tiles) * volumetricFogGridSize.xy;
}

// atlas 크기(texel)다.
uint2 VolumetricFogVoxelAtlasExtent() {
    const uint tiles = VolumetricFogVoxelTilesPerRow();
    const uint columns = min(tiles, volumetricFogGridSize.z);
    const uint rows = (volumetricFogGridSize.z + tiles - 1u) / tiles;
    return uint2(columns, rows) * volumetricFogGridSize.xy;
}

// atlas texel의 (셀 x, 셀 y, slice)다.
uint3 VolumetricFogVoxelCellAt(uint2 texel) {
    const uint2 tile = texel / volumetricFogGridSize.xy;
    return uint3(texel % volumetricFogGridSize.xy, tile.y * VolumetricFogVoxelTilesPerRow() + tile.x);
}

#endif
