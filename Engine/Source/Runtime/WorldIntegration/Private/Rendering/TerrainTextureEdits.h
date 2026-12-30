#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderTerrainDesc.h>

// 지형 텍스처에서 고친 사각형을 component의 정점 범위로 바꾸는 함수다(Docs/Design/VirtualTexture
// 8.3절). 가상 텍스처가 그 자리의 페이지만 다시 그린다.
namespace rocks {

// 삽입 텍스처 한 장의 mip 하나에서 갱신한 사각형이다. 비어 있지 않고 그 mip 안에 있다.
struct TerrainTextureEdit {
    // mip 0의 크기다.
    IntVec2 textureSize;
    uint32 mip = 0;
    uint32 x = 0;
    uint32 y = 0;
    uint32 width = 0;
    uint32 height = 0;
};

// component가 텍스처에서 읽는 영역의 첫 texel(mip 0)이다. scaleBias는 heightmapScaleBias나
// weightmapScaleBias다.
ROCKS_WORLDINTEGRATION_API IntVec2 TerrainAreaTexel(const Vec4& scaleBias,
                                                    IntVec2 textureSize) noexcept;

// 고친 사각형이 component가 읽는 영역에 닿는지다.
ROCKS_WORLDINTEGRATION_API bool TerrainAreaReads(const render::TerrainRenderDesc& desc,
                                                 const Vec4& scaleBias,
                                                 const TerrainTextureEdit& edit) noexcept;

// 고친 사각형이 덮는 정점을 edits에 더한다. 영역 밖이면 아무 일도 없다. mip 0을 먼저 넘긴다. 낮은
// mip은 mip 0에서 만든 것이므로, edits에 이미 있는 정점에서 온 texel뿐이면 넓히지 않는다. 그것까지
// 넣으면 붓을 댈 때마다 component 전체가 된다.
//
// 사용 예(높이 붓이 올린 사각형):
//   AddTerrainTextureEdit(desc, desc.heightmapScaleBias, edit, true, pending);
ROCKS_WORLDINTEGRATION_API void
AddTerrainTextureEdit(const render::TerrainRenderDesc& desc, const Vec4& scaleBias,
                      const TerrainTextureEdit& edit, bool movesSurface,
                      render::RenderTerrainVirtualTextureEdit& edits) noexcept;

} // namespace rocks
