#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderTerrainDesc.h>

namespace rocks::render {

class RenderTerrainTable;

// view LOD 블록의 빈 칸(빠진 이웃) 값이다(정점 셰이더가 자기 LOD로 바꾼다 — 45.2.3절).
inline constexpr float TerrainMissingLod = -1.0f;

// 지형 LOD 계산이다(Docs/Design/Renderer 45.2.5·45.2.7절 TNR1b1 — UE FLandscapeRenderSystem·
// FLandscapeComponentSceneProxy::ComputeLODForView). 렌더 lane에서 view마다 component마다 연속
// LOD를 구해 view LOD 블록(LOD 그룹 격자 칸마다 float)에 쓰고, 정점 입력 Terrain이 그 블록에서
// 자기·이웃 LOD를 읽는다.
//
// 사용 예(view 하나):
//   TerrainLodOverrides overrides;
//   overrides.view = viewDesc.forcedLod;
//   FillTerrainLodBlock(scene.Terrains(), viewOrigin, viewToClip, overrides, block);

// bounds 구의 화면 반경²이다(UE ComputeBoundsScreenRadiusSquared — SceneManagement.cpp:933). 거리²
// = |origin − viewOrigin|² × viewToClip[2][3](정사영이면 0이라 원근 축소를 무시한다), 배율 =
// max(0.5 × viewToClip[0][0], 0.5 × viewToClip[1][1]), 결과 = (배율 × 반경)² / max(1, 거리²).
ROCKS_RENDERER_API float ComputeBoundsScreenRadiusSquared(const Vec3d& boundsOrigin,
                                                          double sphereRadius,
                                                          const Vec3d& viewOrigin,
                                                          const Mat4d& viewToClip) noexcept;

// 화면 반경²에서 연속 LOD를 구한다(UE ComputeLODFromScreenSize — LandscapeRender.cpp:575). 마지막
// LOD 값 이하면 lastLodIndex, LOD1 값보다 크면 LOD0·LOD1 사이 선형 비율 [0, 1], 그 밖은 1 +
// log_{분포²}(LOD1² / s)다. desc는 RenderTerrainTable::ValidateDesc를 통과한 값이다.
ROCKS_RENDERER_API float ComputeTerrainLodFromScreenSize(const TerrainRenderDesc& desc,
                                                         float screenSizeSquared) noexcept;

// component 강제 LOD 위에 얹는 강제 값이다(−1 = 없음 — 뒤가 이긴다: component → system → view).
struct TerrainLodOverrides {
    // 렌더러 설정 강제 LOD(UE render system ForcedLODOverride — terrain.forced_lod)다.
    int32 system = NoTerrainForcedLod;
    // view 강제 LOD(UE GetViewLodOverride — ViewDesc::forcedLod)다.
    int32 view = NoTerrainForcedLod;
};

// view 하나에서 component의 연속 LOD다(UE ComputeLODForView — LandscapeRender.cpp:4479). 강제 값이
// 있으면 그 값(lastLodIndex로 자른다), 없으면 world bounds의 화면 반경²으로 구한다(LOD 배율 1 —
// 45.2.7절). 결과는 0 이상이다.
ROCKS_RENDERER_API float ComputeTerrainLodForView(const TerrainRenderDesc& desc,
                                                  const Vec3d& viewOrigin, const Mat4d& viewToClip,
                                                  TerrainLodOverrides overrides) noexcept;

// view LOD 블록을 채운다. block 크기는 table.LodCellCount()여야 하고(아니면 아무것도 쓰지 않는다 —
// 호출자 계약), 빈 칸은 −1(정점 셰이더가 자기 LOD로 바꾼다 — 45.2.3절), 그리는 component 칸은 그
// view의 연속 LOD다.
ROCKS_RENDERER_API void FillTerrainLodBlock(const RenderTerrainTable& table,
                                            const Vec3d& viewOrigin, const Mat4d& viewToClip,
                                            TerrainLodOverrides overrides,
                                            Span<float> block) noexcept;

} // namespace rocks::render
