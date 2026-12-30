#include <EditorViewport/EditorViewportGizmo.h>

#include "EditorViewportGizmoLayout.h"

#include <Core/Math/MathUtility.h>

// 편집 viewport gizmo 잡기다(Docs/Design/RocksStrata 42.8절 1 — UE 요소별 화면 거리 판정,
// PixelHitDistanceThreshold).
namespace rocks::editor {

namespace {

using Part = EditorViewportGizmoPart;

// 고리 잡기 표본 수(한 바퀴)다.
constexpr uint32 HitRingSamples = 64;
// 거리를 셀 수 없는 부위의 값이다.
constexpr double HitUnreachable = 1.0e30;

// 선분 a–b에서 p까지의 화면 거리다.
double SegmentDistance(const Vec2d& p, const Vec2d& a, const Vec2d& b) noexcept {
    const Vec2d ab = b - a;
    const double length = ab.LengthSquared();
    double t = 0.0;
    if (length > 0.0) {
        t = math::Clamp(Dot(p - a, ab) / length, 0.0, 1.0);
    }

    return (p - (a + ab * t)).Length();
}

double Cross2(const Vec2d& a, const Vec2d& b) noexcept {
    return a.x * b.y - a.y * b.x;
}

// world 선분(축 axis 방향 from–to 단위)의 화면 거리에서 반지름(단위 → 픽셀)을 뺀 값이다.
double AxisSegmentDistance(const EditorViewportProjection& projection,
                           const detail::GizmoSpace& space, int32 axis, double from, double to,
                           double radius, const Vec2d& pixel) noexcept {
    const Optional<Vec2d> a =
        projection.WorldToPixel(space.origin + space.axes[axis] * (from * space.unitWorld));
    const Optional<Vec2d> b =
        projection.WorldToPixel(space.origin + space.axes[axis] * (to * space.unitWorld));
    if (!a || !b) {
        return HitUnreachable;
    }

    return math::Max(0.0, SegmentDistance(pixel, *a, *b) - radius * space.unitPixels);
}

// 평면 손잡이(법선 축 normal)의 화면 거리다(안이면 0).
double PlanarDistance(const EditorViewportProjection& projection, const detail::GizmoSpace& space,
                      int32 normal, const Vec2d& pixel) noexcept {
    const Vec3d a = space.axes[(normal + 1) % 3];
    const Vec3d b = space.axes[(normal + 2) % 3];
    const Vec3d center = space.origin + (a + b) * (detail::GizmoPlanarOffset * space.unitWorld);
    const double half = detail::GizmoPlanarSize * 0.5 * space.unitWorld;
    const Vec3d corners[4] = {center - a * half - b * half, center + a * half - b * half,
                              center + a * half + b * half, center - a * half + b * half};
    Vec2d projected[4];
    for (uint32 index = 0; index < 4; ++index) {
        const Optional<Vec2d> at = projection.WorldToPixel(corners[index]);
        if (!at) {
            return HitUnreachable;
        }

        projected[index] = *at;
    }

    // 볼록 사각형 안이면 네 변의 cross 부호가 같다.
    bool positive = true;
    bool negative = true;
    double nearest = HitUnreachable;
    for (uint32 index = 0; index < 4; ++index) {
        const Vec2d& start = projected[index];
        const Vec2d& end = projected[(index + 1) % 4];
        const double side = Cross2(end - start, pixel - start);
        positive = positive && side >= 0.0;
        negative = negative && side <= 0.0;
        nearest = math::Min(nearest, SegmentDistance(pixel, start, end));
    }

    return positive || negative ? 0.0 : nearest;
}

// 원점 가운데 화면 정사각형(반 변 half 단위)의 화면 거리다(안이면 0).
double ScreenSquareDistance(const detail::GizmoSpace& space, double half,
                            const Vec2d& pixel) noexcept {
    const Vec2d offset = pixel - space.originPixel;
    const double reach = math::Max(math::Abs(offset.x), math::Abs(offset.y));
    return math::Max(0.0, reach - half * space.unitPixels);
}

// 회전 고리(법선 축 normal — 보이는 반원·전체)의 화면 거리다.
double RingDistance(const EditorViewportProjection& projection, const detail::GizmoSpace& space,
                    int32 normal, double tube, const Vec2d& pixel) noexcept {
    const detail::GizmoRingBasis basis = detail::MakeGizmoRingBasis(space, normal);
    const uint32 samples = basis.full ? HitRingSamples : HitRingSamples / 2;
    const double start = basis.full ? 0.0 : -math::HalfPi<double>;
    const double sweep = basis.full ? math::TwoPi<double> : math::Pi<double>;
    const double radius = detail::GizmoRingRadius * space.unitWorld;
    double nearest = HitUnreachable;
    Optional<Vec2d> previous;
    for (uint32 index = 0; index <= samples; ++index) {
        const double t = start + sweep * static_cast<double>(index) / samples;
        const Optional<Vec2d> at = projection.WorldToPixel(
            space.origin + (basis.u * math::Cos(t) + basis.w * math::Sin(t)) * radius);
        if (at && previous) {
            nearest = math::Min(nearest, SegmentDistance(pixel, *previous, *at));
        }

        previous = at;
    }

    return math::Max(0.0, nearest - tube * space.unitPixels);
}

double PartDistance(const EditorViewportProjection& projection, const detail::GizmoSpace& space,
                    Part part, const Vec2d& pixel) noexcept {
    const int32 axis = detail::GizmoAxisIndexOf(part);
    const int32 normal = detail::GizmoPlaneNormalIndexOf(part);
    switch (part) {
    case Part::TranslateX:
    case Part::TranslateY:
    case Part::TranslateZ: {
        if (!detail::IsGizmoAxisVisible(space, axis)) {
            return HitUnreachable;
        }

        const double bodyEnd = detail::GizmoAxisOffset + detail::GizmoTranslateAxisLength;
        const double body = AxisSegmentDistance(projection, space, axis, detail::GizmoAxisOffset,
                                                bodyEnd, detail::GizmoAxisRadius, pixel);
        const double head = AxisSegmentDistance(projection, space, axis, bodyEnd,
                                                bodyEnd + detail::GizmoArrowLength,
                                                detail::GizmoArrowRadius, pixel);
        return math::Min(body, head);
    }
    case Part::ScaleX:
    case Part::ScaleY:
    case Part::ScaleZ: {
        if (!detail::IsGizmoAxisVisible(space, axis)) {
            return HitUnreachable;
        }

        const double bodyEnd = detail::GizmoAxisOffset + detail::GizmoScaleAxisLength;
        const double body = AxisSegmentDistance(projection, space, axis, detail::GizmoAxisOffset,
                                                bodyEnd, detail::GizmoAxisRadius, pixel);
        const double head = AxisSegmentDistance(projection, space, axis, bodyEnd,
                                                bodyEnd + detail::GizmoScaleHeadSize,
                                                detail::GizmoScaleHeadSize * 0.5, pixel);
        return math::Min(body, head);
    }
    case Part::TranslateXY:
    case Part::TranslateYZ:
    case Part::TranslateXZ:
    case Part::ScaleXY:
    case Part::ScaleYZ:
    case Part::ScaleXZ:
        if (!detail::IsGizmoPlaneVisible(space, normal)) {
            return HitUnreachable;
        }

        return PlanarDistance(projection, space, normal, pixel);
    case Part::TranslateScreen:
        return ScreenSquareDistance(
            space, (detail::GizmoScreenHandleSize + detail::GizmoScreenHandleLine) * 0.5, pixel);
    case Part::ScaleUniform:
        return ScreenSquareDistance(space, detail::GizmoScaleUniformSize * 0.5, pixel);
    case Part::RotateX:
    case Part::RotateY:
    case Part::RotateZ:
        return RingDistance(projection, space, axis, detail::GizmoRingTubeRadius, pixel);
    case Part::RotateScreen: {
        const double reach = (pixel - space.originPixel).Length();
        return math::Abs(reach - detail::GizmoScreenRingRadius * space.unitPixels);
    }
    default:
        return HitUnreachable;
    }
}

} // namespace

EditorViewportGizmoPart HitTestEditorViewportGizmo(const EditorViewportProjection& projection,
                                                   const EditorViewportGizmoState& state,
                                                   const Vec2d& pixel) noexcept {
    const Optional<detail::GizmoSpace> made = detail::MakeGizmoSpace(projection, state);
    if (!made || !pixel.IsFinite()) {
        return Part::None;
    }

    const detail::GizmoSpace& space = *made;
    const double threshold =
        EditorViewportGizmoHitThreshold * space.unitPixels / EditorViewportGizmoSizeCoefficient;
    Part best = Part::None;
    double bestDistance = threshold;
    for (const Part part : detail::GizmoPartsOf(state.mode)) {
        if ((state.hiddenParts & EditorViewportGizmoPartBit(part)) != 0) {
            continue;
        }

        const double distance = PartDistance(projection, space, part, pixel);
        // 같은 거리면 앞 순서가 이긴다(문턱과 같으면 잡는다).
        if (distance < bestDistance || (best == Part::None && distance <= bestDistance)) {
            best = part;
            bestDistance = distance;
        }
    }

    // arcball은 다른 부위가 없을 때만 고리 안쪽에서 잡힌다(UE HitPriority −10).
    if (best == Part::None && state.mode == EditorViewportGizmoMode::Rotate &&
        (state.hiddenParts & EditorViewportGizmoPartBit(Part::RotateArcball)) == 0 &&
        (pixel - space.originPixel).Length() <= detail::GizmoRingRadius * space.unitPixels) {
        return Part::RotateArcball;
    }

    return best;
}

} // namespace rocks::editor
