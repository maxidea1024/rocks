#pragma once

#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Vector3.h>
#include <Renderer/DrawDistance.h>

namespace rocks::render {

struct RaySceneSettings;

// view 하나가 인스턴스를 가려내는 값이다(Docs/Design/RayScene RYD11, UE
// RayTracingInstanceCulling.cpp 방식 3).
//
// 사용 예:
//   const RayCullingView culling = MakeRayCullingView(settings, origin, scene.ViewDistanceScale());
//   if (IsRayInstanceCulled(culling, scene.WorldBounds(row), scene.DrawDistance(row))) { continue;
//   }
struct RayCullingView {
    Vec3d origin;
    double radius = 0.0;
    // 구의 반지름 ÷ 중심 거리의 하한이다(제곱). 0이면 보지 않는다.
    double sizeRatioSquared = 0.0;
    double drawDistanceScale = 1.0;
};

ROCKS_RENDERER_API RayCullingView MakeRayCullingView(const RaySceneSettings& settings,
                                                     const Vec3d& origin,
                                                     double drawDistanceScale) noexcept;

// 그리기 거리만 보는 것이다. 경로 추적 view가 쓴다(10.2절).
ROCKS_RENDERER_API RayCullingView MakeRayKeepingView(const Vec3d& origin,
                                                     double drawDistanceScale) noexcept;

// 장면에서 빼는가다: 상자까지 radius보다 멀거나, 너무 작게 보이거나, 그리기 거리 밖이다. 카메라의
// 앞뒤를 가리지 않는다.
ROCKS_RENDERER_API bool IsRayInstanceCulled(const RayCullingView& view,
                                            const BoxSphereBounds<double>& bounds,
                                            const DrawDistanceRange& drawDistance) noexcept;

} // namespace rocks::render
