#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderTerrainDesc.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::render {

class RenderTerrainTable;

// view LOD 블록의 빈 칸(빠진 이웃) 값이다(정점 셰이더가 자기 LOD로 바꾼다 — 45.2.3절).
inline constexpr float TerrainMissingLod = -1.0f;
// LOD 블록을 행 범위로 나눠 worker에 맡기는 최소 행 수다(45.2.9절 — terrain.async_lod_computation).
inline constexpr usize TerrainLodMinBatchRows = 64;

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

// 행 [rowBegin, rowEnd)의 LOD 칸만 쓴다(45.2.9절 TNR1b3 — 칸이 행마다 독립이라 범위를 나눠 불러도
// 결과가 같다). 빈 칸은 쓰지 않는다. block 크기는 table.LodCellCount()여야 하고(아니면 아무것도
// 쓰지 않는다), rowEnd는 table.RowCount() 이하다.
ROCKS_RENDERER_API void FillTerrainLodRows(const RenderTerrainTable& table, const Vec3d& viewOrigin,
                                           const Mat4d& viewToClip, TerrainLodOverrides overrides,
                                           uint32 rowBegin, uint32 rowEnd,
                                           Span<float> block) noexcept;

// FillTerrainLodBlock과 같은 결과를 만들되 행 범위를 ParallelFor로 나눈다(TerrainLodMinBatchRows씩
// — UE r.LandscapeUseAsyncTasksForLODComputation에 대응, 같은 프레임 안 나눔). scratch는
// ParallelFor 작업 본문을 할당한다(여러 스레드 해제 지원). 오류: 할당 실패(블록은 빈 칸만 채워져
// 있다).
ROCKS_RENDERER_API Result<void>
FillTerrainLodBlockParallel(const RenderTerrainTable& table, const Vec3d& viewOrigin,
                            const Mat4d& viewToClip, TerrainLodOverrides overrides,
                            WorkerScheduler& scheduler, Allocator& scratch,
                            Span<float> block) noexcept;

// 칸 값에서 그리는 LOD다(floor(min(칸 값, lastLodIndex)), 음수는 0 — 셰이더 TerrainSectionLod와
// 같은 식). ComputeTerrainLodForView는 강제 값이 아니면 lastLodIndex로 자르지 않으므로 여기서
// 자른다.
ROCKS_RENDERER_API uint32 TerrainDrawLod(const TerrainRenderDesc& desc, float cell) noexcept;

} // namespace rocks::render
