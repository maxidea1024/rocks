#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Renderer/VolumetricFog.h>

// 볼륨 머티리얼 voxel화의 CPU 몫이다(Docs/Design/Renderer 40.5i절 VF5 — UE
// VolumetricFogVoxelization.cpp VoxelizeVolumePrimitive). GS 없이 Z slice를 2D atlas의 tile로
// 펼치고(tile = 격자 x × y, slice 번호 순으로 가로로), 인스턴스 하나를 slice 범위만큼 instanced
// 사각형으로 그린다.
//
// 사용 예(view·볼륨 머티리얼 인스턴스 하나):
//   const VolumetricFogVoxelAtlas atlas = ComputeVolumetricFogVoxelAtlas(volume.grid, maxWidth);
//   const VolumetricFogSliceRange slices =
//       ComputeVolumetricFogSliceRange(volume, centerViewDepth, boundsRadius);
//   if (!slices.empty) { /* slices.count 인스턴스로 그린다 */ }
namespace rocks::render {

// atlas 최대 폭(texel)과 slice 사각형 정점 수다(HLSL Shared/VolumetricFogVoxelizeLayout.h와 같다 —
// static_assert로 대조).
inline constexpr uint32 VolumetricFogVoxelAtlasMaxWidth = 4096;
inline constexpr uint32 VolumetricFogVoxelQuadVertices = 6;

// atlas 배치다: tile 크기(격자 x·y), 한 행 tile 수, atlas 크기(texel)다.
struct VolumetricFogVoxelAtlas {
    IntVec2 tileSize;
    uint32 tilesPerRow = 0;
    IntVec2 extent;
};

// 격자를 atlas에 펼친다: 한 행 tile 수 = max(1, floor(최대 폭 ÷ 격자 x)), 행 수 = 격자 z ÷ 한 행
// 올림. 격자가 비면 빈 배치(크기 0)다.
ROCKS_RENDERER_API VolumetricFogVoxelAtlas ComputeVolumetricFogVoxelAtlas(IntVec3 grid,
                                                                          uint32 maxWidth) noexcept;

// slice의 tile 원점(texel)이다.
ROCKS_RENDERER_API IntVec2 VolumetricFogVoxelTileOrigin(const VolumetricFogVoxelAtlas& atlas,
                                                        uint32 slice) noexcept;

// atlas texel의 slice와 tile 안 셀이다(VolumetricFogVoxelTileOrigin의 역).
struct VolumetricFogVoxelCell {
    uint32 slice = 0;
    IntVec2 cell;
};

ROCKS_RENDERER_API VolumetricFogVoxelCell
VolumetricFogVoxelCellAt(const VolumetricFogVoxelAtlas& atlas, IntVec2 texel) noexcept;

// 인스턴스가 덮는 Z slice다(UE: 경계 구 중심 view 깊이 ± 반경 → slice, [0, 격자 z − 1]로 자름).
struct VolumetricFogSliceRange {
    bool empty = true;
    uint32 nearSlice = 0;
    uint32 count = 0;
};

ROCKS_RENDERER_API VolumetricFogSliceRange ComputeVolumetricFogSliceRange(
    const VolumetricFogView& volume, double centerViewDepth, double radius) noexcept;

} // namespace rocks::render
