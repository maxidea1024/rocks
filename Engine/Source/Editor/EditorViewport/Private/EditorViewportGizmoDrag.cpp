#include <EditorViewport/EditorViewportGizmoDrag.h>

#include "EditorViewportGizmoLayout.h"

#include <Core/Math/MathUtility.h>

// gizmo 끌기 수학이다(Docs/Design/RocksStrata 42.8절 4).
namespace rocks::editor {

namespace {

using Part = EditorViewportGizmoPart;

// 광선이 평면과 나란하다고 보는 |cos|다(42.8절 4).
constexpr double DragParallelCos = 0.0001;
// 고리 면이 옆으로 섰다고 보는 |cos|다(UE EditorTRSGizmo DotThreshold 0.2 — 화면 접선 끌기).
constexpr double DragEdgeOnCos = 0.2;
// 크기 비의 시작 거리 최소값(물리 픽셀)이다 — 원점에서 잡은 균일 크기 등.
constexpr double DragMinScaleDistance = 1.0;
// 화면 접선을 찾는 고리 표본 수다.
constexpr uint32 DragRingSamples = 64;

// v의 axis 성분(0 X·1 Y·2 Z)을 value로 둔다.
void SetComponent(Vec3d& v, int32 axis, double value) noexcept {
    if (axis == 0) {
        v.x = value;
    } else if (axis == 1) {
        v.y = value;
    } else {
        v.z = value;
    }
}

double WrapAngle(double radians) noexcept {
    while (radians > math::Pi<double>) {
        radians -= math::TwoPi<double>;
    }

    while (radians < -math::Pi<double>) {
        radians += math::TwoPi<double>;
    }

    return radians;
}

// a에서 b로 axis 둘레로 돈 각(라디안)이다(Quaternion 회전과 같은 Cross·부호 — 돌리면 a가 b 쪽으로
// 간다).
double SignedAngle(const Vec3d& a, const Vec3d& b, const Vec3d& axis) noexcept {
    return math::Atan2(Dot(Cross(a, b), axis), Dot(a, b));
}

} // namespace

bool EditorViewportGizmoDrag::Begin(const EditorViewportProjection& projection,
                                    const EditorViewportGizmoState& state,
                                    EditorViewportGizmoPart part, const Vec2d& pixel) noexcept {
    End();
    if (part == Part::None || !pixel.IsFinite()) {
        return false;
    }

    const Optional<detail::GizmoSpace> made = detail::MakeGizmoSpace(projection, state);
    if (!made) {
        return false;
    }

    const detail::GizmoSpace& space = *made;
    projection_ = projection;
    origin_ = space.origin;
    for (uint32 axis = 0; axis < 3; ++axis) {
        axes_[axis] = space.axes[axis];
    }

    viewDirection_ = space.viewDirection;
    originPixel_ = space.originPixel;
    startPixel_ = pixel;
    unitPixels_ = space.unitPixels;
    part_ = part;

    const int32 axis = detail::GizmoAxisIndexOf(part);
    const int32 normal = detail::GizmoPlaneNormalIndexOf(part);
    const EditorViewportGizmoMode mode = EditorViewportGizmoModeOf(part);
    if (mode == EditorViewportGizmoMode::Translate) {
        if (axis >= 0) {
            // 축을 품고 카메라를 가장 마주 보는 평면이다.
            const Vec3d direction = axes_[axis];
            planeNormal_ = Cross(direction, Cross(viewDirection_, direction))
                               .NormalizedOr(axes_[(axis + 1) % 3]);
        } else if (normal >= 0) {
            planeNormal_ = axes_[normal];
        } else {
            planeNormal_ = viewDirection_;
        }

        const Optional<Vec3d> hit = HitPlane(pixel, planeNormal_);
        startHit_ = hit ? *hit : origin_;
    } else if (mode == EditorViewportGizmoMode::Rotate && axis >= 0) {
        planeNormal_ = axes_[axis];
        tangentPull_ = math::Abs(Dot(planeNormal_, viewDirection_)) < DragEdgeOnCos;
        const Optional<Vec3d> hit =
            tangentPull_ ? Optional<Vec3d>() : HitPlane(pixel, planeNormal_);
        if (hit) {
            startHit_ = *hit;
        } else {
            tangentPull_ = true;
        }

        if (tangentPull_) {
            // 시작 픽셀에 가장 가까운 고리 점의 화면 접선이다.
            const detail::GizmoRingBasis basis = detail::MakeGizmoRingBasis(space, axis);
            const double radius = detail::GizmoRingRadius * space.unitWorld;
            double nearest = -1.0;
            for (uint32 index = 0; index < DragRingSamples; ++index) {
                const double t = math::TwoPi<double> * index / DragRingSamples;
                const Vec3d radial = basis.u * math::Cos(t) + basis.w * math::Sin(t);
                const Vec3d point = origin_ + radial * radius;
                const Optional<Vec2d> at = projection.WorldToPixel(point);
                const Optional<Vec2d> ahead =
                    projection.WorldToPixel(point + Cross(planeNormal_, radial) * radius * 0.01);
                if (!at || !ahead) {
                    continue;
                }

                const double distance = (*at - pixel).LengthSquared();
                if (nearest < 0.0 || distance < nearest) {
                    nearest = distance;
                    screenTangent_ = (*ahead - *at).NormalizedOr(Vec2d(1.0, 0.0));
                }
            }

            if (nearest < 0.0) {
                screenTangent_ = Vec2d(1.0, 0.0);
            }
        }
    }

    return true;
}

EditorViewportGizmoDelta EditorViewportGizmoDrag::Update(const Vec2d& pixel) noexcept {
    if (part_ == Part::None || !pixel.IsFinite()) {
        return last_;
    }

    switch (EditorViewportGizmoModeOf(part_)) {
    case EditorViewportGizmoMode::Rotate:
        last_ = Rotate(pixel);
        break;
    case EditorViewportGizmoMode::Scale:
        last_ = Scale(pixel);
        break;
    case EditorViewportGizmoMode::Translate:
        last_ = Translate(pixel);
        break;
    }

    return last_;
}

void EditorViewportGizmoDrag::End() noexcept {
    projection_.Reset();
    part_ = Part::None;
    tangentPull_ = false;
    angle_ = 0.0;
    lastRawAngle_ = 0.0;
    last_ = EditorViewportGizmoDelta{};
}

Optional<Vec3d> EditorViewportGizmoDrag::HitPlane(const Vec2d& pixel,
                                                  const Vec3d& normal) const noexcept {
    const Ray<double> ray = projection_->PixelToRay(pixel);
    const double facing = Dot(ray.direction, normal);
    if (math::Abs(facing) < DragParallelCos) {
        return Optional<Vec3d>();
    }

    const double t = Dot(origin_ - ray.origin, normal) / facing;
    if (!(t > 0.0) || !math::IsFinite(t)) {
        return Optional<Vec3d>();
    }

    return Optional<Vec3d>(ray.origin + ray.direction * t);
}

Vec3d EditorViewportGizmoDrag::ScreenVector(const Vec2d& offset) const noexcept {
    // 화면 y는 아래로 늘어난다.
    return projection_->Axes().right * offset.x - projection_->Axes().up * offset.y;
}

EditorViewportGizmoDelta EditorViewportGizmoDrag::Translate(const Vec2d& pixel) noexcept {
    const Optional<Vec3d> hit = HitPlane(pixel, planeNormal_);
    if (!hit) {
        return last_;
    }

    EditorViewportGizmoDelta delta;
    const Vec3d moved = *hit - startHit_;
    const int32 axis = detail::GizmoAxisIndexOf(part_);
    delta.translation = axis >= 0 ? axes_[axis] * Dot(moved, axes_[axis]) : moved;
    return delta;
}

EditorViewportGizmoDelta EditorViewportGizmoDrag::Rotate(const Vec2d& pixel) noexcept {
    EditorViewportGizmoDelta delta;
    Vec3d axis = planeNormal_;
    if (part_ == Part::RotateScreen) {
        axis = viewDirection_;
        const Vec3d from = ScreenVector(startPixel_ - originPixel_);
        const Vec3d to = ScreenVector(pixel - originPixel_);
        if (from.LengthSquared() <= 0.0 || to.LengthSquared() <= 0.0) {
            return last_;
        }

        const double raw = SignedAngle(from, to, axis);
        angle_ += WrapAngle(raw - lastRawAngle_);
        lastRawAngle_ = raw;
    } else if (part_ == Part::RotateArcball) {
        // 화면 끌기 방향으로 눈 쪽 면이 따라가게 돈다(축 = 눈 쪽 × 끌기).
        const Vec3d drag = ScreenVector(pixel - startPixel_);
        const double length = drag.Length();
        const double radius = detail::GizmoRingRadius * unitPixels_;
        if (!(length > 0.0) || !(radius > 0.0)) {
            return delta;
        }

        axis = Cross(-viewDirection_, drag).NormalizedOr(projection_->Axes().up);
        angle_ = length / radius;
    } else if (tangentPull_) {
        const double radius = detail::GizmoRingRadius * unitPixels_;
        if (!(radius > 0.0)) {
            return last_;
        }

        angle_ = Dot(pixel - startPixel_, screenTangent_) / radius;
    } else {
        const Optional<Vec3d> hit = HitPlane(pixel, planeNormal_);
        if (!hit) {
            return last_;
        }

        const double raw = SignedAngle(startHit_ - origin_, *hit - origin_, axis);
        angle_ += WrapAngle(raw - lastRawAngle_);
        lastRawAngle_ = raw;
    }

    delta.rotation = Quatd::FromUnitAxisAngle(axis, angle_);
    return delta;
}

EditorViewportGizmoDelta EditorViewportGizmoDrag::Scale(const Vec2d& pixel) const noexcept {
    EditorViewportGizmoDelta delta;
    const int32 axis = detail::GizmoAxisIndexOf(part_);
    const Vec2d start = startPixel_ - originPixel_;
    const Vec2d now = pixel - originPixel_;
    double from = start.Length();
    double to = now.Length();
    if (axis >= 0) {
        // 축 화면 방향 사영이다.
        const Optional<Vec2d> tip = projection_->WorldToPixel(
            origin_ + axes_[axis] * (detail::GizmoPlanarOffset * unitPixels_ *
                                     projection_->WorldPerPixel(origin_)));
        if (!tip) {
            return last_;
        }

        const Vec2d direction = (*tip - originPixel_).NormalizedOr(Vec2d(1.0, 0.0));
        from = Dot(start, direction);
        to = Dot(now, direction);
    }

    if (math::Abs(from) < DragMinScaleDistance) {
        return last_;
    }

    const double ratio = math::Max(0.0, to / from);
    const int32 normal = detail::GizmoPlaneNormalIndexOf(part_);
    if (axis >= 0) {
        SetComponent(delta.scale, axis, ratio);
    } else if (normal >= 0) {
        SetComponent(delta.scale, (normal + 1) % 3, ratio);
        SetComponent(delta.scale, (normal + 2) % 3, ratio);
    } else {
        delta.scale = Vec3d(ratio, ratio, ratio);
    }

    return delta;
}

} // namespace rocks::editor
