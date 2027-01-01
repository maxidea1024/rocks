#pragma once

#include <Base/Types.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Renderer/RadiaCardView.h>

// 광선이 맞은 표면의 물리 재질을 찍는 카메라다(Docs/Design/MaterialSystem 21.6절 — UE
// RenderTrace의 1 × 1 orthographic view). 광선을 따라 보는 직교 카메라이고, 화면은 광선 둘레의
// 2 cm × 2 cm다. 광선은 픽셀 가운데를 지난다.
//
// 사용 예(요청마다):
//   Optional<SurfaceTraceRange> surfaces;
//   for (행마다) {
//       AddSurfaceTraceBounds(start, direction, scene.WorldBounds(row), surfaces);
//   }
//   if (const auto range = ClipSurfaceTraceRange(surfaces, maxDistance)) {
//       const RadiaCardView view = MakeSurfaceTraceView(start, direction, *range);
//   }
namespace rocks::render {

// 광선 시작점에서 잰 구간이다(cm). 음수는 시작점 뒤다.
struct SurfaceTraceRange {
    double nearDistance = 0.0;
    double farDistance = 0.0;
};

// bounds의 상자가 광선 방향에서 차지하는 구간을 surfaces에 합친다. direction은 단위 벡터다.
ROCKS_RENDERER_API void AddSurfaceTraceBounds(const Vec3d& start, const Vec3d& direction,
                                              const BoxSphereBounds<double>& bounds,
                                              Optional<SurfaceTraceRange>& surfaces) noexcept;

// 그릴 깊이 범위다. surfaces와 0–maxDistance를 앞뒤로 1 cm씩 늘린 뒤 겹치는 곳이고, 길이는 1 cm
// 이상이다(광선에 수직인 판과 시작점에 닿은 표면도 그린다). 겹치지 않거나 surfaces가 비었으면
// 비어 있다.
ROCKS_RENDERER_API Optional<SurfaceTraceRange>
ClipSurfaceTraceRange(const Optional<SurfaceTraceRange>& surfaces, double maxDistance) noexcept;

// range를 reversed-Z 깊이 1–0에 놓는 카메라다. 위치는 range의 가까운 끝이고, 위쪽은 월드 +Z(방향과
// 나란하면 +Y)다. View 상수는 MakeRadiaCardViewConstants로 만든다(atlas 한 변 1).
ROCKS_RENDERER_API RadiaCardView MakeSurfaceTraceView(const Vec3d& start, const Vec3d& direction,
                                                      const SurfaceTraceRange& range) noexcept;

} // namespace rocks::render
