#include <Renderer/RaySceneCulling.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RaySceneSettings.h>

namespace rocks::render {

RayCullingView MakeRayCullingView(const RaySceneSettings& settings, const Vec3d& origin,
                                  double drawDistanceScale) noexcept {
    // 90도에서 tan이 끝없이 커진다. 그 앞에서 자른다.
    constexpr double LargestAngleDegrees = 89.0;
    RayCullingView view;
    view.origin = origin;
    view.radius = settings.cullingRadius;
    view.drawDistanceScale = drawDistanceScale;
    const double radians =
        math::DegreesToRadians(math::Clamp(settings.cullingAngleDegrees, 0.0, LargestAngleDegrees));
    view.sizeRatioSquared = math::Square(math::Tan(radians));
    return view;
}

RayCullingView MakeRayKeepingView(const Vec3d& origin, double drawDistanceScale) noexcept {
    RayCullingView view;
    view.origin = origin;
    view.radius = platform::PlatformMath::Infinity<double>();
    view.drawDistanceScale = drawDistanceScale;
    return view;
}

bool IsRayInstanceCulled(const RayCullingView& view, const BoxSphereBounds<double>& bounds,
                         const DrawDistanceRange& drawDistance) noexcept {
    const Vec3d offset = bounds.origin - view.origin;
    if (!IsWithinDrawDistance(offset, drawDistance, view.drawDistanceScale)) {
        return true;
    }

    const Vec3d outside(math::Max(math::Abs(offset.x) - bounds.boxExtent.x, 0.0),
                        math::Max(math::Abs(offset.y) - bounds.boxExtent.y, 0.0),
                        math::Max(math::Abs(offset.z) - bounds.boxExtent.z, 0.0));
    return outside.LengthSquared() > math::Square(view.radius) ||
           math::Square(bounds.sphereRadius) < offset.LengthSquared() * view.sizeRatioSquared;
}

} // namespace rocks::render
