#include <EditorViewport/EditorViewportProjection.h>

#include <Core/Math/MathUtility.h>
#include <EditorViewport/EditorViewportViewFill.h>

// 편집 viewport 투영이다(Docs/Design/RocksStrata 42.8절 2).
namespace rocks::editor {

namespace {

// 원근에서 눈 앞으로 보는 최소 앞 거리(cm)다.
constexpr double ProjectionMinDepth = 0.01;
// 화각 범위(도 — 끝 제외)다.
constexpr double ProjectionMaxFov = 180.0;

} // namespace

Optional<EditorViewportProjection>
EditorViewportProjection::Make(const EditorViewportCamera& camera, IntVec2 pixelSize) noexcept {
    if (pixelSize.x <= 0 || pixelSize.y <= 0) {
        return Optional<EditorViewportProjection>();
    }

    const Rotator<double> rotation = camera.ViewRotation();
    if (!camera.ViewLocation().IsFinite() || !math::IsFinite(rotation.pitch) ||
        !math::IsFinite(rotation.yaw) || !math::IsFinite(rotation.roll)) {
        return Optional<EditorViewportProjection>();
    }

    EditorViewportProjection projection;
    projection.location_ = camera.ViewLocation();
    projection.axes_ = EditorViewportAxesOf(rotation);
    projection.size_ = pixelSize;
    projection.perspective_ = camera.IsPerspective();
    if (projection.perspective_) {
        if (!math::IsFinite(camera.fovDegrees) || camera.fovDegrees <= 0.0 ||
            camera.fovDegrees >= ProjectionMaxFov) {
            return Optional<EditorViewportProjection>();
        }

        projection.tanHalfFov_ = math::Tan(math::DegreesToRadians(camera.fovDegrees * 0.5));
    } else {
        const double unitsPerPixel = camera.OrthoUnitsPerPixel();
        if (!math::IsFinite(unitsPerPixel) || unitsPerPixel <= 0.0) {
            return Optional<EditorViewportProjection>();
        }

        projection.unitsPerPixel_ = unitsPerPixel;
    }

    return Optional<EditorViewportProjection>(projection);
}

Vec3d EditorViewportProjection::ViewDirectionTo(const Vec3d& point) const noexcept {
    if (!perspective_) {
        return axes_.forward;
    }

    return (point - location_).NormalizedOr(axes_.forward);
}

Optional<Vec2d> EditorViewportProjection::WorldToPixel(const Vec3d& point) const noexcept {
    const Vec3d offset = point - location_;
    const double right = Dot(offset, axes_.right);
    const double up = Dot(offset, axes_.up);
    const double halfWidth = static_cast<double>(size_.x) * 0.5;
    const double halfHeight = static_cast<double>(size_.y) * 0.5;
    if (!perspective_) {
        return Optional<Vec2d>(
            Vec2d(halfWidth + right / unitsPerPixel_, halfHeight - up / unitsPerPixel_));
    }

    const double depth = Dot(offset, axes_.forward);
    if (!(depth > ProjectionMinDepth)) {
        return Optional<Vec2d>();
    }

    // 수평 화각이라 세로도 가로와 같은 픽셀 배율이다(UE 화면 비 — 폭 기준).
    const double scale = halfWidth / (depth * tanHalfFov_);
    return Optional<Vec2d>(Vec2d(halfWidth + right * scale, halfHeight - up * scale));
}

Ray<double> EditorViewportProjection::PixelToRay(const Vec2d& pixel) const noexcept {
    const double halfWidth = static_cast<double>(size_.x) * 0.5;
    const double halfHeight = static_cast<double>(size_.y) * 0.5;
    const double right = pixel.x - halfWidth;
    const double up = halfHeight - pixel.y;
    if (!perspective_) {
        const Vec3d origin = location_ + axes_.right * (right * unitsPerPixel_) +
                             axes_.up * (up * unitsPerPixel_) -
                             axes_.forward * EditorViewportOrthoDepthHalfRange;
        return Ray<double>(origin, axes_.forward);
    }

    const double perPixel = tanHalfFov_ / halfWidth;
    const Vec3d direction =
        (axes_.forward + axes_.right * (right * perPixel) + axes_.up * (up * perPixel))
            .NormalizedOr(axes_.forward);
    return Ray<double>(location_, direction);
}

double EditorViewportProjection::WorldPerPixel(const Vec3d& point) const noexcept {
    if (!perspective_) {
        return unitsPerPixel_;
    }

    const double depth = Dot(point - location_, axes_.forward);
    if (!(depth > ProjectionMinDepth)) {
        return 0.0;
    }

    return depth * tanHalfFov_ / (static_cast<double>(size_.x) * 0.5);
}

Mat4d EditorViewportProjection::ViewProjection() const noexcept {
    const double halfWidth = static_cast<double>(size_.x) * 0.5;
    const double halfHeight = static_cast<double>(size_.y) * 0.5;
    // 앞 거리(직교는 화면 평면)에서 cm 하나의 clip 길이다. 세로도 가로와 같은 픽셀 배율이다.
    const double scaleX = perspective_ ? 1.0 / tanHalfFov_ : 1.0 / (unitsPerPixel_ * halfWidth);
    const double scaleY = scaleX * halfWidth / halfHeight;
    const auto column = [this](const Vec3d& axis) noexcept {
        return Vec4d(axis.x, axis.y, axis.z, -Dot(location_, axis));
    };
    return Mat4d::FromColumns(column(axes_.right * scaleX), column(axes_.up * scaleY),
                              Vec4d(0.0, 0.0, 0.0, 0.0),
                              perspective_ ? column(axes_.forward) : Vec4d(0.0, 0.0, 0.0, 1.0));
}

} // namespace rocks::editor
