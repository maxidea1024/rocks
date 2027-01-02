#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportProjection.h>

// gizmo 치수·틀 계산이다(Docs/Design/RocksStrata 42.8절 1 — 값은 UE 요소 단위, 논리 픽셀 =
// 단위 × EditorViewportGizmoSizeCoefficient). 그리기·잡기·끌기가 같이 쓴다.
namespace rocks::editor::detail {

// 이동 축(UE FGizmoElementTranslateAxisStyle — AxisOffsetFromCenter·AxisLength·LineThickness·
// ArrowHeight·ArrowRadius)이다.
inline constexpr double GizmoAxisOffset = 20.0;
inline constexpr double GizmoTranslateAxisLength = 49.0;
inline constexpr double GizmoAxisRadius = 0.75;
inline constexpr double GizmoArrowLength = 20.0;
inline constexpr double GizmoArrowRadius = 5.0;
// 크기 축(UE FGizmoElementScaleAxisStyle — AxisLength·HeadSize)이다.
inline constexpr double GizmoScaleAxisLength = 62.0;
inline constexpr double GizmoScaleHeadSize = 8.0;
// 평면 손잡이(UE PlanarAxisOffsetFromOrigin·Size·Thickness)다.
inline constexpr double GizmoPlanarOffset = 50.0;
inline constexpr double GizmoPlanarSize = 10.0;
inline constexpr double GizmoPlanarThickness = 0.75;
// 화면 이동 손잡이(UE Translate Uniform Size·LineThickness)와 원점 점(OriginRadius)이다.
inline constexpr double GizmoScreenHandleSize = 12.0;
inline constexpr double GizmoScreenHandleLine = 1.5;
inline constexpr double GizmoOriginRadius = 1.5;
// 균일 크기 정육면체(UE Scale Uniform Size)다.
inline constexpr double GizmoScaleUniformSize = 10.0;
// 회전 고리(UE FGizmoElementRotateAxisStyle — Radius·LineThickness)와 화면 고리(Radius +
// ScreenSpaceRadiusOffset, ScreenSpaceLineThickness)다.
inline constexpr double GizmoRingRadius = 70.0;
inline constexpr double GizmoRingTubeRadius = 0.75;
inline constexpr double GizmoScreenRingRadius = 82.6;
inline constexpr double GizmoScreenRingLine = 0.625;
// arcball 테두리 두께(논리 픽셀 — UE UpdateArcballCircleHandle: LineThickness 1.5, 1.5배 없음)다.
inline constexpr double GizmoArcballLinePixels = 1.5;
// hover 선·관 굵기 배율(UE HoverLineThicknessMultiplier)이다.
inline constexpr double GizmoHoverThickness = 1.5;
// 보기 따라 숨김 문턱(UE GizmoElementBase.h DefaultViewDependentAxialMaxCosAngleTol·
// DefaultViewDependentPlanarMinCosAngleTol)이다.
inline constexpr double GizmoAxialHideCos = 0.998;
inline constexpr double GizmoPlanarHideCos = 0.052;
// 축 색(선형 — UE AxisDisplayInfo::GetAxisColor)이다.
inline constexpr LinearColor GizmoAxisColors[3] = {
    {0.594f, 0.0197f, 0.0f, 1.0f}, {0.1349f, 0.3959f, 0.0f, 1.0f}, {0.0251f, 0.207f, 0.85f, 1.0f}};
// 끄는 부위 색과 화면 고리·손잡이 색(선형 — UE FTransformGizmoStyle InteractColor·WhiteColor)이다.
inline constexpr LinearColor GizmoInteractColor{1.0f, 1.0f, 0.0f, 1.0f};
inline constexpr LinearColor GizmoWhiteColor{0.9f, 0.9f, 0.9f, 1.0f};

// 한 view에서 본 gizmo 틀이다.
struct GizmoSpace {
    Vec3d origin{};
    // 축 셋(X·Y·Z)이다.
    Vec3d axes[3]{};
    // 원점에서 보는 방향(눈 → 원점, 단위)이다.
    Vec3d viewDirection{};
    // UE 요소 단위 하나의 world 길이(cm)다.
    double unitWorld = 0.0;
    // UE 요소 단위 하나의 물리 픽셀이다(dpi × 1.5).
    double unitPixels = 0.0;
    // axisScale을 곱한 축 길이와 고리 반지름(요소 단위)이다.
    double translateLength = GizmoTranslateAxisLength;
    double scaleLength = GizmoScaleAxisLength;
    double ringRadius = GizmoRingRadius;
    double screenRingRadius = GizmoScreenRingRadius;
    // 원점의 픽셀 자리다.
    Vec2d originPixel{};
};

// state 틀을 projection에서 본다. 틀이 유한하지 않거나 원점이 원근 눈 앞이 아니거나 배율이
// 양수가 아니면 빈 값이다.
Optional<GizmoSpace> MakeGizmoSpace(const EditorViewportProjection& projection,
                                    const EditorViewportGizmoState& state) noexcept;

// 요소 단위 좌표(축 셋 기준)의 world 점이다.
inline Vec3d GizmoPoint(const GizmoSpace& space, double x, double y, double z) noexcept {
    return space.origin +
           (space.axes[0] * x + space.axes[1] * y + space.axes[2] * z) * space.unitWorld;
}

// 축 부위·평면 부위의 축 번호다(X 0, Y 1, Z 2 — 평면은 법선 축). 해당 없으면 -1이다.
int32 GizmoAxisIndexOf(EditorViewportGizmoPart part) noexcept;
int32 GizmoPlaneNormalIndexOf(EditorViewportGizmoPart part) noexcept;

// 크기 끌기 부위 active가 크기 축 부위 part를 함께 움직이는가다(평면은 두 축, 균일은 세 축 —
// 42.8절 8 STD287).
bool GizmoScaleDragMovesAxis(EditorViewportGizmoPart active, EditorViewportGizmoPart part) noexcept;

// v의 axis 성분(0 X·1 Y·2 Z)이다.
inline double GizmoComponent(const Vec3d& v, int32 axis) noexcept {
    return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
}

// 축이 보는 방향과 거의 나란하지 않은가(축 요소가 보인다)다.
bool IsGizmoAxisVisible(const GizmoSpace& space, int32 axis) noexcept;
// 평면이 보는 방향과 거의 나란하지 않은가(평면 요소가 보인다)다.
bool IsGizmoPlaneVisible(const GizmoSpace& space, int32 normalAxis) noexcept;

// 회전 고리의 앞쪽 반원 기준이다: 고리 위 점 = 원점 + (u cos t + w sin t) × 반지름, full이면
// t ∈ [0, 2π), 아니면 t ∈ [−π/2, π/2](카메라 쪽 반원 — UE PartialViewDependent).
struct GizmoRingBasis {
    Vec3d normal{};
    Vec3d u{};
    Vec3d w{};
    bool full = false;
};

GizmoRingBasis MakeGizmoRingBasis(const GizmoSpace& space, int32 normalAxis) noexcept;

// 모드의 부위 목록(잡기·그리기 순서)이다. Select는 빈 목록이다(gizmo 없음 — 42.8절 5).
Span<const EditorViewportGizmoPart> GizmoPartsOf(EditorViewportGizmoMode mode) noexcept;

} // namespace rocks::editor::detail
