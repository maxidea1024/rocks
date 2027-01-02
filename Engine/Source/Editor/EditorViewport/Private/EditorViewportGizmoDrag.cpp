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
// 균일 크기 화면 방향이다(UE ScaleInteraction.Direction (1, 1) × (1, −1) — 오른쪽 위).
constexpr double DragUniformScaleX = 1.0;
constexpr double DragUniformScaleY = -1.0;
// 화면 축 방향을 재는 world 길이(요소 단위)다(UE GetScreenProjectedAxis는 64 world — 방향만 쓴다).
constexpr double DragScreenAxisProbe = 64.0;
// 화면 방향으로 보기에 너무 짧은 길이(픽셀)다.
constexpr double DragMinScreenLength = 1e-6;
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

// v를 단위 축 셋 frame의 성분으로 본 값이다.
Vec3d FrameComponents(const Vec3d& v, const Vec3d (&frame)[3]) noexcept {
    return Vec3d(Dot(v, frame[0]), Dot(v, frame[1]), Dot(v, frame[2]));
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
    pixel_ = pixel;
    unitPixels_ = space.unitPixels;
    ringRadius_ = space.ringRadius;
    // UE InteractionDeltaDivisor = AxisOffsetFromCenter + AxisLength × SizeCoefficient다
    // (EditorTRSGizmo.cpp OnClickPressScale — 앞 항은 배율 없음, DPI도 곱하지 않는다).
    scaleDivisor_ =
        detail::GizmoAxisOffset + space.scaleLength * EditorViewportGizmoSizeCoefficient;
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
        if (!hit) {
            End();
            return false;
        }

        startHit_ = *hit;
    } else if (mode == EditorViewportGizmoMode::Scale) {
        // UE OnClickPressScale: 축은 그 축의 화면 방향, 평면은 두 축 화면 방향의 합, 균일은 고정
        // 방향이다(모두 정규화).
        Vec2d direction(DragUniformScaleX, DragUniformScaleY);
        if (axis >= 0 || normal >= 0) {
            direction = Vec2d();
            for (int32 index = 0; index < 3; ++index) {
                const bool used = axis >= 0 ? index == axis : index != normal;
                if (!used) {
                    continue;
                }

                const Optional<Vec2d> tip = projection.WorldToPixel(
                    origin_ + axes_[index] * (DragScreenAxisProbe * space.unitWorld));
                if (!tip) {
                    End();
                    return false;
                }

                const Vec2d along = *tip - originPixel_;
                if (along.Length() < DragMinScreenLength) {
                    End();
                    return false;
                }

                direction += along / along.Length();
            }
        }

        if (direction.Length() < DragMinScreenLength) {
            End();
            return false;
        }

        scaleDirection_ = direction / direction.Length();
    } else if (mode == EditorViewportGizmoMode::Rotate && axis >= 0) {
        planeNormal_ = axes_[axis];
        tangentPull_ = math::Abs(Dot(planeNormal_, viewDirection_)) < DragEdgeOnCos;
        const Optional<Vec3d> hit =
            tangentPull_ ? Optional<Vec3d>() : HitPlane(pixel, planeNormal_);
        if (hit) {
            startHit_ = *hit;
            arcStart_ = (startHit_ - origin_).NormalizedOr(axes_[(axis + 1) % 3]);
        } else {
            tangentPull_ = true;
        }

        if (tangentPull_) {
            // 시작 픽셀에 가장 가까운 고리 점의 화면 접선이다.
            const detail::GizmoRingBasis basis = detail::MakeGizmoRingBasis(space, axis);
            const double radius = space.ringRadius * space.unitWorld;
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

                // 화면에서 점으로 줄어든 표본은 방향이 없다 — 건너뛴다.
                const Vec2d tangent = *ahead - *at;
                const double distance = (*at - pixel).LengthSquared();
                if (tangent.Length() < DragMinScreenLength) {
                    continue;
                }

                if (nearest < 0.0 || distance < nearest) {
                    nearest = distance;
                    screenTangent_ = tangent / tangent.Length();
                    arcStart_ = radial;
                }
            }

            if (nearest < 0.0) {
                End();
                return false;
            }
        }
    } else if (part == Part::RotateScreen) {
        arcStart_ = ScreenVector(pixel - originPixel_).NormalizedOr(projection.Axes().right);
    }

    return true;
}

EditorViewportGizmoDelta EditorViewportGizmoDrag::Update(const Vec2d& pixel,
                                                         const EditorViewportSnap& snap) noexcept {
    if (part_ == Part::None || !pixel.IsFinite()) {
        return last_;
    }

    pixel_ = pixel;
    shownTranslation_.Reset();
    switch (EditorViewportGizmoModeOf(part_)) {
    case EditorViewportGizmoMode::Rotate:
        last_ = Rotate(pixel, snap.rotation);
        break;
    case EditorViewportGizmoMode::Scale:
        last_ = Scale(pixel, snap.scale);
        break;
    case EditorViewportGizmoMode::Translate:
        last_ = Translate(pixel, snap.location);
        break;
    case EditorViewportGizmoMode::Select:
        // 부위의 모드는 Select가 아니다(EditorViewportGizmoModeOf — Select에는 부위가 없다).
        break;
    }

    return last_;
}

EditorViewportGizmoDragInfo EditorViewportGizmoDrag::Info() const noexcept {
    EditorViewportGizmoDragInfo info;
    if (part_ == Part::None) {
        return info;
    }

    info.part = part_;
    info.origin = origin_;
    for (uint32 axis = 0; axis < 3; ++axis) {
        info.axes[axis] = axes_[axis];
    }

    info.pixel = pixel_;
    info.translation = shownTranslation_ ? *shownTranslation_ : last_.translation;
    info.scale = last_.scale;
    info.scalePixels = (last_.scale - Vec3d(1.0, 1.0, 1.0)) * scaleDivisor_;
    if (EditorViewportGizmoModeOf(part_) == EditorViewportGizmoMode::Rotate &&
        part_ != Part::RotateArcball) {
        // 화면 고리는 화면 평면에서 돈다(그린 고리와 같은 평면).
        info.arcAxis = part_ == Part::RotateScreen ? projection_->Axes().forward : planeNormal_;
        info.arcStart = arcStart_;
        info.angle = appliedAngle_;
        info.followsCursor = !tangentPull_;
    } else if (part_ == Part::RotateArcball) {
        info.angle = appliedAngle_;
    }

    return info;
}

void EditorViewportGizmoDrag::End() noexcept {
    projection_.Reset();
    part_ = Part::None;
    tangentPull_ = false;
    arcStart_ = Vec3d();
    angle_ = 0.0;
    lastRawAngle_ = 0.0;
    applied_ = Vec3d();
    appliedAngle_ = 0.0;
    wasSnapped_ = false;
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

EditorViewportGizmoDelta EditorViewportGizmoDrag::Translate(const Vec2d& pixel,
                                                            double grid) noexcept {
    const Optional<Vec3d> hit = HitPlane(pixel, planeNormal_);
    if (!hit) {
        return last_;
    }

    EditorViewportGizmoDelta delta;
    const Vec3d moved = *hit - startHit_;
    const int32 axis = detail::GizmoAxisIndexOf(part_);
    if (!(grid > 0.0)) {
        delta.translation = axis >= 0 ? axes_[axis] * Dot(moved, axes_[axis]) : moved;
        wasSnapped_ = false;
        return delta;
    }

    // 잡은 좌표계 틀의 축마다 이미 옮긴 자리에서 남은 거리를 맞춘다(42.11절 5). 화면 이동은 화면
    // 틀이다.
    Vec3d frame[3] = {axes_[0], axes_[1], axes_[2]};
    if (part_ == Part::TranslateScreen) {
        frame[0] = projection_->Axes().forward;
        frame[1] = projection_->Axes().right;
        frame[2] = projection_->Axes().up;
    }

    if (!wasSnapped_) {
        // 끄는 중에 켜면 그때까지 옮긴 양을 먼저 맞춘다.
        applied_ = SnapToIncrement(FrameComponents(last_.translation, frame), grid);
        wasSnapped_ = true;
    }

    const int32 normal = detail::GizmoPlaneNormalIndexOf(part_);
    const Vec3d wanted = FrameComponents(moved, frame);
    for (int32 index = 0; index < 3; ++index) {
        // 끄는 축만 옮긴다(평면의 법선과 화면의 앞 성분은 광선 계산의 잡음뿐이다).
        const bool used = axis >= 0 ? index == axis : normal >= 0 ? index != normal : index != 0;
        const double done = detail::GizmoComponent(applied_, index);
        const double left = used ? detail::GizmoComponent(wanted, index) - done : 0.0;
        const double now = used ? done + SnapToIncrement(left, grid) : 0.0;
        SetComponent(applied_, index, now);
        delta.translation += frame[index] * now;
    }

    return delta;
}

EditorViewportGizmoDelta EditorViewportGizmoDrag::Rotate(const Vec2d& pixel, double grid) noexcept {
    EditorViewportGizmoDelta delta;
    Vec3d axis = planeNormal_;
    if (part_ == Part::RotateScreen) {
        axis = viewDirection_;
        const Vec3d from = ScreenVector(startPixel_ - originPixel_);
        const Vec3d to = ScreenVector(pixel - originPixel_);
        if (from.LengthSquared() <= 0.0 || to.LengthSquared() <= 0.0) {
            return last_;
        }

        // 두 벡터는 화면 평면에 있다 — 각은 그 법선(앞)으로 잰다(화면에 보이는 각).
        const double raw = SignedAngle(from, to, projection_->Axes().forward);
        angle_ += WrapAngle(raw - lastRawAngle_);
        lastRawAngle_ = raw;
    } else if (part_ == Part::RotateArcball) {
        // 화면 끌기 방향으로 눈 쪽 면이 따라가게 돈다(축 = 눈 쪽 × 끌기).
        const Vec3d drag = ScreenVector(pixel - startPixel_);
        const double length = drag.Length();
        const double radius = ringRadius_ * unitPixels_;
        if (!(length > 0.0) || !(radius > 0.0)) {
            // 제자리로 돌아왔다.
            angle_ = 0.0;
            appliedAngle_ = 0.0;
            return delta;
        }

        axis = Cross(-viewDirection_, drag).NormalizedOr(projection_->Axes().up);
        angle_ = length / radius;
    } else if (tangentPull_) {
        const double radius = ringRadius_ * unitPixels_;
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

    if (grid > 0.0) {
        if (!wasSnapped_) {
            appliedAngle_ = SnapToIncrement(appliedAngle_, grid);
        }

        appliedAngle_ += SnapToIncrement(angle_ - appliedAngle_, grid);
    } else {
        appliedAngle_ = angle_;
    }

    wasSnapped_ = grid > 0.0;
    delta.rotation = Quatd::FromUnitAxisAngle(axis, appliedAngle_);
    return delta;
}

EditorViewportGizmoDelta EditorViewportGizmoDrag::Scale(const Vec2d& pixel,
                                                        double grid) const noexcept {
    // UE FromStart·Directional·PercentageBased: 변화 = 화면 방향 끈 거리 / 나눗수, 목표 = 시작 ×
    // (1 + 변화). 비는 0을 지나 음수가 될 수 있다(UE처럼 거울 — 쓰는 쪽이 0 근처만 자른다, 42.8절
    // 4).
    EditorViewportGizmoDelta delta;
    const int32 axis = detail::GizmoAxisIndexOf(part_);
    const double ratio =
        1.0 + SnapScaleChange(Dot(scaleDirection_, pixel - startPixel_) / scaleDivisor_, grid);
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
