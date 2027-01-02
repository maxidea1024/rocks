#include "EditorViewportGizmoLayout.h"

#include <Core/Math/MathUtility.h>

// gizmo 치수·틀 계산이다(Docs/Design/RocksStrata 42.8절 1).
namespace rocks::editor::detail {

namespace {

using Part = EditorViewportGizmoPart;

// 모드별 부위 목록이다(평면·화면 손잡이를 축보다 앞에 둔다 — 같은 거리면 작은 손잡이가 이긴다).
constexpr Part TranslateParts[] = {Part::TranslateScreen, Part::TranslateXY, Part::TranslateYZ,
                                   Part::TranslateXZ,     Part::TranslateX,  Part::TranslateY,
                                   Part::TranslateZ};
constexpr Part RotateParts[] = {Part::RotateX, Part::RotateY, Part::RotateZ, Part::RotateScreen};
constexpr Part ScaleParts[] = {Part::ScaleUniform, Part::ScaleXY, Part::ScaleYZ, Part::ScaleXZ,
                               Part::ScaleX,       Part::ScaleY,  Part::ScaleZ};

} // namespace

Optional<GizmoSpace> MakeGizmoSpace(const EditorViewportProjection& projection,
                                    const EditorViewportGizmoState& state) noexcept {
    const EditorViewportGizmoFrame& frame = state.frame;
    if (!frame.origin.IsFinite() || !frame.axisX.IsFinite() || !frame.axisY.IsFinite() ||
        !frame.axisZ.IsFinite() || !math::IsFinite(state.dpiScale) || state.dpiScale <= 0.0f ||
        !math::IsFinite(state.axisScale) || state.axisScale <= 0.0f) {
        return Optional<GizmoSpace>();
    }

    const Optional<Vec2d> pixel = projection.WorldToPixel(frame.origin);
    const double worldPerPixel = projection.WorldPerPixel(frame.origin);
    if (!pixel || !(worldPerPixel > 0.0)) {
        return Optional<GizmoSpace>();
    }

    GizmoSpace space;
    space.origin = frame.origin;
    space.axes[0] = frame.axisX;
    space.axes[1] = frame.axisY;
    space.axes[2] = frame.axisZ;
    space.viewDirection = projection.ViewDirectionTo(frame.origin);
    space.unitPixels = static_cast<double>(state.dpiScale) * EditorViewportGizmoSizeCoefficient;
    space.unitWorld = worldPerPixel * space.unitPixels;
    space.translateLength = GizmoTranslateAxisLength * state.axisScale;
    space.scaleLength = GizmoScaleAxisLength * state.axisScale;
    space.ringRadius = GizmoRingRadius * state.axisScale;
    space.screenRingRadius = GizmoScreenRingRadius * state.axisScale;
    space.originPixel = *pixel;
    return Optional<GizmoSpace>(space);
}

int32 GizmoAxisIndexOf(EditorViewportGizmoPart part) noexcept {
    switch (part) {
    case Part::TranslateX:
    case Part::RotateX:
    case Part::ScaleX:
        return 0;
    case Part::TranslateY:
    case Part::RotateY:
    case Part::ScaleY:
        return 1;
    case Part::TranslateZ:
    case Part::RotateZ:
    case Part::ScaleZ:
        return 2;
    default:
        return -1;
    }
}

int32 GizmoPlaneNormalIndexOf(EditorViewportGizmoPart part) noexcept {
    switch (part) {
    case Part::TranslateYZ:
    case Part::ScaleYZ:
        return 0;
    case Part::TranslateXZ:
    case Part::ScaleXZ:
        return 1;
    case Part::TranslateXY:
    case Part::ScaleXY:
        return 2;
    default:
        return -1;
    }
}

bool GizmoScaleDragMovesAxis(EditorViewportGizmoPart active,
                             EditorViewportGizmoPart part) noexcept {
    if (part != Part::ScaleX && part != Part::ScaleY && part != Part::ScaleZ) {
        return false;
    }

    if (active == Part::ScaleUniform) {
        return true;
    }

    const int32 normal = GizmoPlaneNormalIndexOf(active);
    return normal >= 0 && EditorViewportGizmoModeOf(active) == EditorViewportGizmoMode::Scale &&
           GizmoAxisIndexOf(part) != normal;
}

bool IsGizmoAxisVisible(const GizmoSpace& space, int32 axis) noexcept {
    return math::Abs(Dot(space.axes[axis], space.viewDirection)) < GizmoAxialHideCos;
}

bool IsGizmoPlaneVisible(const GizmoSpace& space, int32 normalAxis) noexcept {
    return math::Abs(Dot(space.axes[normalAxis], space.viewDirection)) > GizmoPlanarHideCos;
}

GizmoRingBasis MakeGizmoRingBasis(const GizmoSpace& space, int32 normalAxis) noexcept {
    GizmoRingBasis basis;
    basis.normal = space.axes[normalAxis];
    // 고리 면 축(UE GetAxisBasis — X 고리 Y·Z, Y 고리 Z·X, Z 고리 X·Y)이다.
    const Vec3d planeU = space.axes[(normalAxis + 1) % 3];
    const Vec3d planeW = space.axes[(normalAxis + 2) % 3];
    const double facing = Dot(basis.normal, space.viewDirection);
    if (math::Abs(facing) >= GizmoAxialHideCos) {
        basis.full = true;
        basis.u = planeU;
        basis.w = planeW;
        return basis;
    }

    // 카메라 쪽(보는 방향의 반대)을 고리 면에 사영한 방향이 반원 가운데다.
    const Vec3d toEye = -space.viewDirection;
    const Vec3d inPlane = toEye - basis.normal * Dot(toEye, basis.normal);
    basis.u = inPlane.NormalizedOr(planeU);
    basis.w =
        (planeU * Dot(planeW, basis.u) * -1.0 + planeW * Dot(planeU, basis.u)).NormalizedOr(planeW);
    return basis;
}

Span<const EditorViewportGizmoPart> GizmoPartsOf(EditorViewportGizmoMode mode) noexcept {
    switch (mode) {
    case EditorViewportGizmoMode::Select:
        return Span<const Part>();
    case EditorViewportGizmoMode::Rotate:
        return Span<const Part>(RotateParts);
    case EditorViewportGizmoMode::Scale:
        return Span<const Part>(ScaleParts);
    case EditorViewportGizmoMode::Translate:
        break;
    }

    return Span<const Part>(TranslateParts);
}

} // namespace rocks::editor::detail
