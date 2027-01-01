#include <Renderer/SurfaceTraceView.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>

namespace rocks::render {

namespace {

// 구간의 앞뒤를 늘리는 거리다(cm).
constexpr double SurfaceTracePadding = 1.0;
// 화면 한 변의 절반이다(cm). 클립 공간의 1과 같다.
constexpr double SurfaceTraceHalfExtent = 1.0;
// 방향이 이보다 +Z에 가까우면(외적 길이의 제곱) 다른 위 벡터를 쓴다.
constexpr double ParallelUpThreshold = 1.0e-6;

} // namespace

void AddSurfaceTraceBounds(const Vec3d& start, const Vec3d& direction,
                           const BoxSphereBounds<double>& bounds,
                           Optional<SurfaceTraceRange>& surfaces) noexcept {
    const double center = Dot(bounds.origin - start, direction);
    const double extent = Dot(bounds.boxExtent, direction.GetAbs());
    const SurfaceTraceRange added{center - extent, center + extent};
    if (!surfaces) {
        surfaces = added;
        return;
    }

    surfaces->nearDistance = math::Min(surfaces->nearDistance, added.nearDistance);
    surfaces->farDistance = math::Max(surfaces->farDistance, added.farDistance);
}

Optional<SurfaceTraceRange> ClipSurfaceTraceRange(const Optional<SurfaceTraceRange>& surfaces,
                                                  double maxDistance) noexcept {
    const double lastDistance = maxDistance + SurfaceTracePadding;
    if (!surfaces || surfaces->farDistance < -SurfaceTracePadding ||
        surfaces->nearDistance > lastDistance) {
        return {};
    }

    return SurfaceTraceRange{
        math::Max(surfaces->nearDistance - SurfaceTracePadding, -SurfaceTracePadding),
        math::Min(surfaces->farDistance + SurfaceTracePadding, lastDistance)};
}

RadiaCardView MakeSurfaceTraceView(const Vec3d& start, const Vec3d& direction,
                                   const SurfaceTraceRange& range) noexcept {
    const Vec3d worldUp(0.0, 0.0, 1.0);
    Vec3d across = Cross(worldUp, direction);
    if (Dot(across, across) < ParallelUpThreshold) {
        across = Cross(Vec3d(0.0, 1.0, 0.0), direction);
    }

    const Vec3d right = across * (1.0 / across.Length());
    const Vec3d up = Cross(direction, right);
    const double depth = range.farDistance - range.nearDistance;

    RadiaCardView view;
    view.cameraLocation = start + direction * range.nearDistance;
    view.rect.width = 1;
    view.rect.height = 1;
    // 행 벡터 p·M이다. 열이 view 공간의 축이다.
    view.translatedWorldToView = Mat4d::FromColumns(
        Vector4<double>(right.x, right.y, right.z, 0.0), Vector4<double>(up.x, up.y, up.z, 0.0),
        Vector4<double>(direction.x, direction.y, direction.z, 0.0),
        Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.viewToTranslatedWorld = view.translatedWorldToView.Transposed();
    // reversed-Z다. 가까운 끝이 1, 먼 끝이 0이다.
    constexpr double Scale = 1.0 / SurfaceTraceHalfExtent;
    view.viewToClip = Mat4d::FromColumns(
        Vector4<double>(Scale, 0.0, 0.0, 0.0), Vector4<double>(0.0, Scale, 0.0, 0.0),
        Vector4<double>(0.0, 0.0, -1.0 / depth, 1.0), Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.clipToView = Mat4d::FromColumns(Vector4<double>(SurfaceTraceHalfExtent, 0.0, 0.0, 0.0),
                                         Vector4<double>(0.0, SurfaceTraceHalfExtent, 0.0, 0.0),
                                         Vector4<double>(0.0, 0.0, -depth, depth),
                                         Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.translatedWorldToClip = view.translatedWorldToView * view.viewToClip;
    view.clipToTranslatedWorld = view.clipToView * view.viewToTranslatedWorld;
    return view;
}

} // namespace rocks::render
