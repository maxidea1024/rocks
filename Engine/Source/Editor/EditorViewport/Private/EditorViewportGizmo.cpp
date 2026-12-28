#include <EditorViewport/EditorViewportGizmo.h>

#include "EditorViewportGizmoLayout.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <RenderData/RenderSimpleElements.h>

// 편집 viewport gizmo 그리기다(Docs/Design/RocksStrata 42.8절 1·3).
namespace rocks::editor {

namespace {

using Part = EditorViewportGizmoPart;

// 끌기 가이드와 같이 쓰는 색이다.
using detail::GizmoAxisColors;
using detail::GizmoInteractColor;
using detail::GizmoWhiteColor;
// 상태 색(선형 — UE FTransformGizmoStyle HoverColor·GreyColor)이다.
constexpr LinearColor GizmoHoverColor{1.0f, 0.552619f, 0.024453f, 1.0f};
constexpr LinearColor GizmoGreyColor{0.6f, 0.6f, 0.6f, 1.0f};
// 원점 점 색(UE Translate Uniform Colors 기본 FLinearColor::White)이다.
constexpr LinearColor GizmoOriginColor{1.0f, 1.0f, 1.0f, 1.0f};
// arcball 테두리 색(UE FGizmoElementRotateArcballStyle LineColors — 0.9 × 0.25)이다.
constexpr LinearColor GizmoArcballLineColor{0.225f, 0.225f, 0.225f, 1.0f};
// 음영 바탕 밝기(UE ShadingAmbient — 42.8절 3 headlight 근사)다.
constexpr float GizmoShadingAmbient = 0.8f;
// 조각 수다(UE 화살표 NumSides 32, 고리 NumSegments 64·NumInnerSlices 8).
constexpr uint32 GizmoArrowSides = 32;
constexpr uint32 GizmoRingSegments = 64;
constexpr uint32 GizmoRingSlices = 8;
constexpr uint32 GizmoDiscSides = 16;
// 선 최소 두께(논리 픽셀 — UE MinLineThickness)다.
constexpr double GizmoMinLineThickness = 1.0;
// 그릴 부위 수 상한(한 모드의 부위 + 원점 점)이다.
constexpr usize GizmoMaxDrawItems = 8;
// 상자 면의 양·음 쪽이다.
constexpr double GizmoFaceSigns[2] = {1.0, -1.0};

// 선형 색을 밝기 factor로 어둡게 해 sRGB 단순 요소 색으로 바꾼다.
uint32 GizmoColor(const LinearColor& color, float factor) noexcept {
    const Color encoded =
        LinearColor(color.r * factor, color.g * factor, color.b * factor, 1.0f).ToSRGB();
    return render::RenderSimpleColor(encoded.r, encoded.g, encoded.b, encoded.a);
}

// gizmo 삼각형·선을 out의 Foreground에 낸다(뒷면 버림·headlight 음영).
class GizmoPainter {
public:
    GizmoPainter(const EditorViewportProjection& projection, const detail::GizmoSpace& space,
                 SceneViewElements& out) noexcept
        : projection_(projection), space_(space), out_(out) {
    }

    // 닫힌 면의 삼각형이다. outward가 눈을 등지면 버린다.
    Result<void> Face(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& outward,
                      const LinearColor& color) noexcept {
        const Vec3d center = (a + b + c) * (1.0 / 3.0);
        const double facing = Dot(outward, ToEye(center));
        if (!(facing > 0.0)) {
            return Result<void>::Success();
        }

        const float shade = GizmoShadingAmbient + (1.0f - GizmoShadingAmbient) *
                                                      static_cast<float>(math::Min(facing, 1.0));
        return out_.AddTriangle(
            render::RenderDepthGroup::Foreground,

            render::RenderSimpleTriangle::Solid(a, b, c, GizmoColor(color, shade)));
    }

    // 화면을 보는 평면 삼각형이다(음영·버림 없음).
    Result<void> Flat(const Vec3d& a, const Vec3d& b, const Vec3d& c,
                      const LinearColor& color) noexcept {
        return out_.AddTriangle(
            render::RenderDepthGroup::Foreground,

            render::RenderSimpleTriangle::Solid(a, b, c, GizmoColor(color, 1.0f)));
    }

    Result<void> Quad(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& d,
                      const Vec3d& outward, const LinearColor& color) noexcept {
        if (auto first = Face(a, b, c, outward, color); !first) {
            return first;
        }

        return Face(a, c, d, outward, color);
    }

    Result<void> Line(const Vec3d& start, const Vec3d& end, const LinearColor& color,
                      float thickness) noexcept {
        return out_.AddLine(render::RenderDepthGroup::Foreground,
                            {start, end, GizmoColor(color, 1.0f), thickness});
    }

    // 원기둥(축 axis 방향, 시작 from·끝 to 단위 거리, 반지름 radius 단위, 양 끝 막음)이다.
    Result<void> Cylinder(int32 axis, double from, double to, double radius,
                          const LinearColor& color) noexcept {
        const Vec3d direction = space_.axes[axis];
        const Vec3d side = space_.axes[(axis + 1) % 3];
        const Vec3d up = space_.axes[(axis + 2) % 3];
        const Vec3d start = space_.origin + direction * (from * space_.unitWorld);
        const Vec3d end = space_.origin + direction * (to * space_.unitWorld);
        const double r = radius * space_.unitWorld;
        for (uint32 index = 0; index < GizmoArrowSides; ++index) {
            const Vec3d radial0 = Radial(side, up, index, GizmoArrowSides);
            const Vec3d radial1 = Radial(side, up, index + 1, GizmoArrowSides);
            const Vec3d middle = Radial(side, up, 2 * index + 1, 2 * GizmoArrowSides);
            if (auto body = Quad(start + radial0 * r, end + radial0 * r, end + radial1 * r,
                                 start + radial1 * r, middle, color);
                !body) {
                return body;
            }

            if (auto cap = Face(end, end + radial1 * r, end + radial0 * r, direction, color);
                !cap) {
                return cap;
            }

            if (auto cap = Face(start, start + radial0 * r, start + radial1 * r, -direction, color);
                !cap) {
                return cap;
            }
        }

        return Result<void>::Success();
    }

    // 원뿔(밑면 가운데 at 단위 거리, 길이 length, 밑면 반지름 radius — 단위, 밑면 막음)이다.
    Result<void> Cone(int32 axis, double at, double length, double radius,
                      const LinearColor& color) noexcept {
        const Vec3d direction = space_.axes[axis];
        const Vec3d side = space_.axes[(axis + 1) % 3];
        const Vec3d up = space_.axes[(axis + 2) % 3];
        const Vec3d base = space_.origin + direction * (at * space_.unitWorld);
        const Vec3d apex = base + direction * (length * space_.unitWorld);
        const double r = radius * space_.unitWorld;
        for (uint32 index = 0; index < GizmoArrowSides; ++index) {
            const Vec3d radial0 = Radial(side, up, index, GizmoArrowSides);
            const Vec3d radial1 = Radial(side, up, index + 1, GizmoArrowSides);
            const Vec3d middle = Radial(side, up, 2 * index + 1, 2 * GizmoArrowSides);
            // 옆면 법선은 밑면 방향 × 길이 + 축 × 반지름 쪽이다.
            const Vec3d outward = (middle * length + direction * radius).NormalizedOr(middle);
            if (auto face = Face(base + radial0 * r, apex, base + radial1 * r, outward, color);
                !face) {
                return face;
            }

            if (auto cap = Face(base, base + radial1 * r, base + radial0 * r, -direction, color);
                !cap) {
                return cap;
            }
        }

        return Result<void>::Success();
    }

    // 틀 축에 맞춘 상자(가운데 center world, 반 크기 half — 단위)다.
    Result<void> Box(const Vec3d& center, const Vec3d& half, const LinearColor& color) noexcept {
        const Vec3d ex = space_.axes[0] * (half.x * space_.unitWorld);
        const Vec3d ey = space_.axes[1] * (half.y * space_.unitWorld);
        const Vec3d ez = space_.axes[2] * (half.z * space_.unitWorld);
        const Vec3d faces[3][3] = {{ex, ey, ez}, {ey, ez, ex}, {ez, ex, ey}};
        const Vec3d normals[3] = {space_.axes[0], space_.axes[1], space_.axes[2]};
        for (uint32 axis = 0; axis < 3; ++axis) {
            const Vec3d& normal = faces[axis][0];
            const Vec3d& a = faces[axis][1];
            const Vec3d& b = faces[axis][2];
            for (const double sign : GizmoFaceSigns) {
                const Vec3d c = center + normal * sign;
                if (auto quad = Quad(c - a - b, c + a - b, c + a + b, c - a + b,
                                     normals[axis] * sign, color);
                    !quad) {
                    return quad;
                }
            }
        }

        return Result<void>::Success();
    }

    // 고리 관(torus — 반지름 radius·관 반지름 tube, 단위)이다. basis.full이 아니면 카메라 쪽
    // 반원만이다.
    Result<void> Torus(const detail::GizmoRingBasis& basis, double radius, double tube,
                       const LinearColor& color) noexcept {
        const uint32 segments = basis.full ? GizmoRingSegments : GizmoRingSegments / 2;
        const double start = basis.full ? 0.0 : -math::HalfPi<double>;
        const double sweep = basis.full ? math::TwoPi<double> : math::Pi<double>;
        const double ringWorld = radius * space_.unitWorld;
        const double tubeWorld = tube * space_.unitWorld;
        for (uint32 segment = 0; segment < segments; ++segment) {
            const double t0 = start + sweep * static_cast<double>(segment) / segments;
            const double t1 = start + sweep * static_cast<double>(segment + 1) / segments;
            const Vec3d e0 = basis.u * math::Cos(t0) + basis.w * math::Sin(t0);
            const Vec3d e1 = basis.u * math::Cos(t1) + basis.w * math::Sin(t1);
            const Vec3d c0 = space_.origin + e0 * ringWorld;
            const Vec3d c1 = space_.origin + e1 * ringWorld;
            for (uint32 slice = 0; slice < GizmoRingSlices; ++slice) {
                const double p0 = math::TwoPi<double> * slice / GizmoRingSlices;
                const double p1 = math::TwoPi<double> * (slice + 1) / GizmoRingSlices;
                const double pm = (p0 + p1) * 0.5;
                const Vec3d n00 = e0 * math::Cos(p0) + basis.normal * math::Sin(p0);
                const Vec3d n01 = e0 * math::Cos(p1) + basis.normal * math::Sin(p1);
                const Vec3d n10 = e1 * math::Cos(p0) + basis.normal * math::Sin(p0);
                const Vec3d n11 = e1 * math::Cos(p1) + basis.normal * math::Sin(p1);
                const Vec3d outward =
                    ((e0 + e1) * 0.5 * math::Cos(pm) + basis.normal * math::Sin(pm))
                        .NormalizedOr(e0);
                if (auto quad = Quad(c0 + n00 * tubeWorld, c1 + n10 * tubeWorld,
                                     c1 + n11 * tubeWorld, c0 + n01 * tubeWorld, outward, color);
                    !quad) {
                    return quad;
                }
            }
        }

        return Result<void>::Success();
    }

    // 화면을 보는 원판(가운데 원점, 반지름 radius 단위)이다.
    Result<void> Disc(double radius, const LinearColor& color) noexcept {
        const Vec3d right = projection_.Axes().right * (radius * space_.unitWorld);
        const Vec3d up = projection_.Axes().up * (radius * space_.unitWorld);
        for (uint32 index = 0; index < GizmoDiscSides; ++index) {
            const double a0 = math::TwoPi<double> * index / GizmoDiscSides;
            const double a1 = math::TwoPi<double> * (index + 1) / GizmoDiscSides;
            if (auto flat =
                    Flat(space_.origin, space_.origin + right * math::Cos(a0) + up * math::Sin(a0),
                         space_.origin + right * math::Cos(a1) + up * math::Sin(a1), color);
                !flat) {
                return flat;
            }
        }

        return Result<void>::Success();
    }

    // 화면을 보는 정사각형 테두리(한 변 size, 선 두께 line — 단위)다.
    Result<void> ScreenSquare(double size, double line, const LinearColor& color) noexcept {
        const double outer = (size + line) * 0.5 * space_.unitWorld;
        const double inner = (size - line) * 0.5 * space_.unitWorld;
        const Vec3d right = projection_.Axes().right;
        const Vec3d up = projection_.Axes().up;
        const Vec3d o = space_.origin;
        // 네 모서리를 바깥·안 사각형 띠로 잇는다.
        const Vec3d outerCorners[4] = {o + (-right - up) * outer, o + (right - up) * outer,
                                       o + (right + up) * outer, o + (-right + up) * outer};
        const Vec3d innerCorners[4] = {o + (-right - up) * inner, o + (right - up) * inner,
                                       o + (right + up) * inner, o + (-right + up) * inner};
        for (uint32 index = 0; index < 4; ++index) {
            const uint32 next = (index + 1) % 4;
            if (auto first =
                    Flat(outerCorners[index], outerCorners[next], innerCorners[next], color);
                !first) {
                return first;
            }

            if (auto second =
                    Flat(outerCorners[index], innerCorners[next], innerCorners[index], color);
                !second) {
                return second;
            }
        }

        return Result<void>::Success();
    }

    // 화면을 보는 원 선(반지름 radius 단위, 두께 thickness 물리 픽셀)이다.
    Result<void> ScreenCircle(double radius, float thickness, const LinearColor& color) noexcept {
        const Vec3d right = projection_.Axes().right * (radius * space_.unitWorld);
        const Vec3d up = projection_.Axes().up * (radius * space_.unitWorld);
        for (uint32 index = 0; index < GizmoRingSegments; ++index) {
            const double a0 = math::TwoPi<double> * index / GizmoRingSegments;
            const double a1 = math::TwoPi<double> * (index + 1) / GizmoRingSegments;
            if (auto line = Line(space_.origin + right * math::Cos(a0) + up * math::Sin(a0),
                                 space_.origin + right * math::Cos(a1) + up * math::Sin(a1), color,
                                 thickness);
                !line) {
                return line;
            }
        }

        return Result<void>::Success();
    }

private:
    Vec3d ToEye(const Vec3d& point) const noexcept {
        if (!projection_.IsPerspective()) {
            return -projection_.Axes().forward;
        }

        return (projection_.ViewLocation() - point).NormalizedOr(-projection_.Axes().forward);
    }

    static Vec3d Radial(const Vec3d& side, const Vec3d& up, uint32 index, uint32 count) noexcept {
        const double angle = math::TwoPi<double> * static_cast<double>(index) / count;
        return side * math::Cos(angle) + up * math::Sin(angle);
    }

    const EditorViewportProjection& projection_;
    const detail::GizmoSpace& space_;
    SceneViewElements& out_;
};

// 그릴 부위 하나와 그 깊이(먼 것부터 낸다)다.
struct GizmoDrawItem {
    Part part = Part::None;
    double depth = 0.0;
};

// 부위의 대표 자리(깊이 정렬용, world)다.
Vec3d GizmoAnchorOf(const detail::GizmoSpace& space, Part part) noexcept {
    const int32 axis = detail::GizmoAxisIndexOf(part);
    if (axis >= 0 && EditorViewportGizmoModeOf(part) != EditorViewportGizmoMode::Rotate) {
        return space.origin + space.axes[axis] * (detail::GizmoPlanarOffset * space.unitWorld);
    }

    if (axis >= 0) {
        // 회전 고리는 카메라 쪽 반원의 가운데 점이다(셋이 모두 원점이면 순서가 정해지지 않는다).
        const detail::GizmoRingBasis basis = detail::MakeGizmoRingBasis(space, axis);
        return space.origin + basis.u * (detail::GizmoRingRadius * space.unitWorld);
    }

    const int32 normal = detail::GizmoPlaneNormalIndexOf(part);
    if (normal >= 0) {
        const Vec3d a = space.axes[(normal + 1) % 3];
        const Vec3d b = space.axes[(normal + 2) % 3];
        return space.origin + (a + b) * (detail::GizmoPlanarOffset * space.unitWorld);
    }

    return space.origin;
}

// 부위 색이다(끄는 부위는 노랑, hover는 주황, 아니면 기본 — 끄는 부위와 함께 움직이는 크기 축도
// 기본이다).
LinearColor GizmoPartColor(const EditorViewportGizmoState& state, Part part,
                           const LinearColor& normal) noexcept {
    if (state.active != Part::None) {
        return state.active == part ? GizmoInteractColor : normal;
    }

    return state.hovered == part ? GizmoHoverColor : normal;
}

Result<void> DrawGizmoPart(GizmoPainter& painter, const detail::GizmoSpace& space,
                           const EditorViewportGizmoState& state, Part part) noexcept {
    const bool hovered = state.active == Part::None && state.hovered == part;
    const int32 axis = detail::GizmoAxisIndexOf(part);
    const int32 normal = detail::GizmoPlaneNormalIndexOf(part);
    switch (part) {
    case Part::TranslateX:
    case Part::TranslateY:
    case Part::TranslateZ: {
        const LinearColor color = GizmoPartColor(state, part, GizmoAxisColors[axis]);
        const double bodyEnd = detail::GizmoAxisOffset + detail::GizmoTranslateAxisLength;
        if (auto body = painter.Cylinder(axis, detail::GizmoAxisOffset, bodyEnd,
                                         detail::GizmoAxisRadius, color);
            !body) {
            return body;
        }

        return painter.Cone(axis, bodyEnd, detail::GizmoArrowLength, detail::GizmoArrowRadius,
                            color);
    }
    case Part::ScaleX:
    case Part::ScaleY:
    case Part::ScaleZ: {
        const LinearColor color = GizmoPartColor(state, part, GizmoAxisColors[axis]);
        // 끄는 동안 머리는 끈 거리만큼 옮겨 가고, 줄이면 몸통이 그만큼 짧아진다(42.8절 8 — UE
        // UGizmoElementScaleAxis::Render).
        const double shift = detail::GizmoComponent(state.scaleDrag, axis) / space.unitPixels;
        const double bodyEnd = detail::GizmoAxisOffset + detail::GizmoScaleAxisLength;
        const double bodyLength = detail::GizmoScaleAxisLength + math::Min(shift, 0.0);
        if (bodyLength > 0.0) {
            if (auto body = painter.Cylinder(axis, detail::GizmoAxisOffset,
                                             detail::GizmoAxisOffset + bodyLength,
                                             detail::GizmoAxisRadius, color);
                !body) {
                return body;
            }
        }

        const double half = detail::GizmoScaleHeadSize * 0.5;
        const Vec3d center =
            space.origin + space.axes[axis] * ((bodyEnd + half + shift) * space.unitWorld);
        return painter.Box(center, Vec3d(half, half, half), color);
    }
    case Part::TranslateXY:
    case Part::TranslateYZ:
    case Part::TranslateXZ:
    case Part::ScaleXY:
    case Part::ScaleYZ:
    case Part::ScaleXZ: {
        const LinearColor color = GizmoPartColor(state, part, GizmoAxisColors[normal]);
        const Vec3d center = GizmoAnchorOf(space, part);
        Vec3d half(detail::GizmoPlanarSize * 0.5, detail::GizmoPlanarSize * 0.5,
                   detail::GizmoPlanarSize * 0.5);
        const double thin = detail::GizmoPlanarThickness * 0.5;
        if (normal == 0) {
            half.x = thin;
        } else if (normal == 1) {
            half.y = thin;
        } else {
            half.z = thin;
        }

        return painter.Box(center, half, color);
    }
    case Part::TranslateScreen: {
        const LinearColor color = GizmoPartColor(state, part, GizmoGreyColor);
        const double line =
            detail::GizmoScreenHandleLine * (hovered ? detail::GizmoHoverThickness : 1.0);
        return painter.ScreenSquare(detail::GizmoScreenHandleSize, line, color);
    }
    case Part::ScaleUniform: {
        const LinearColor color = GizmoPartColor(state, part, GizmoWhiteColor);
        const double half = detail::GizmoScaleUniformSize * 0.5;
        return painter.Box(space.origin, Vec3d(half, half, half), color);
    }
    case Part::RotateX:
    case Part::RotateY:
    case Part::RotateZ: {
        const LinearColor color = GizmoPartColor(state, part, GizmoAxisColors[axis]);
        const double tube =
            detail::GizmoRingTubeRadius * (hovered ? detail::GizmoHoverThickness : 1.0);
        return painter.Torus(detail::MakeGizmoRingBasis(space, axis), detail::GizmoRingRadius, tube,
                             color);
    }
    case Part::RotateScreen: {
        const LinearColor color = GizmoPartColor(state, part, GizmoWhiteColor);
        const double logical =
            math::Max(GizmoMinLineThickness,
                      detail::GizmoScreenRingLine * EditorViewportGizmoSizeCoefficient) *
            (hovered ? detail::GizmoHoverThickness : 1.0);
        const float thickness =
            static_cast<float>(logical * space.unitPixels / EditorViewportGizmoSizeCoefficient);
        return painter.ScreenCircle(detail::GizmoScreenRingRadius, thickness, color);
    }
    default:
        return Result<void>::Success();
    }
}

// 부위가 이 view에서 보이는가다(42.8절 1 보기 따라 숨김).
bool IsGizmoPartVisible(const detail::GizmoSpace& space, Part part) noexcept {
    const int32 normal = detail::GizmoPlaneNormalIndexOf(part);
    if (normal >= 0) {
        return detail::IsGizmoPlaneVisible(space, normal);
    }

    const int32 axis = detail::GizmoAxisIndexOf(part);
    if (axis >= 0 && EditorViewportGizmoModeOf(part) != EditorViewportGizmoMode::Rotate) {
        return detail::IsGizmoAxisVisible(space, axis);
    }

    return true;
}

} // namespace

EditorViewportGizmoMode EditorViewportGizmoModeOf(EditorViewportGizmoPart part) noexcept {
    switch (part) {
    case Part::RotateX:
    case Part::RotateY:
    case Part::RotateZ:
    case Part::RotateScreen:
    case Part::RotateArcball:
        return EditorViewportGizmoMode::Rotate;
    case Part::ScaleX:
    case Part::ScaleY:
    case Part::ScaleZ:
    case Part::ScaleXY:
    case Part::ScaleYZ:
    case Part::ScaleXZ:
    case Part::ScaleUniform:
        return EditorViewportGizmoMode::Scale;
    default:
        return EditorViewportGizmoMode::Translate;
    }
}

Result<void> AppendEditorViewportGizmo(const EditorViewportProjection& projection,
                                       const EditorViewportGizmoState& state,
                                       SceneViewElements& out) noexcept {
    const Optional<detail::GizmoSpace> made = detail::MakeGizmoSpace(projection, state);
    if (!made) {
        return Result<void>::Success();
    }

    const detail::GizmoSpace& space = *made;
    GizmoDrawItem items[GizmoMaxDrawItems];
    usize count = 0;
    for (const Part part : detail::GizmoPartsOf(state.mode)) {
        if ((state.hiddenParts & EditorViewportGizmoPartBit(part)) != 0) {
            continue;
        }

        if (state.active != Part::None && state.active != part &&
            !detail::GizmoScaleDragMovesAxis(state.active, part)) {
            continue;
        }

        if (!IsGizmoPartVisible(space, part) && state.active != part) {
            continue;
        }

        const Vec3d anchor = GizmoAnchorOf(space, part);
        const double depth = projection.IsPerspective()
                                 ? DistanceSquared(anchor, projection.ViewLocation())
                                 : Dot(anchor, projection.Axes().forward);
        // 먼 것이 앞에 오도록 끼워 넣는다(같은 깊이는 목록 순서).
        usize at = count;
        while (at > 0 && items[at - 1].depth < depth) {
            items[at] = items[at - 1];
            --at;
        }

        items[at] = GizmoDrawItem{part, depth};
        ++count;
    }

    GizmoPainter painter(projection, space, out);
    // arcball 테두리는 고리 뒤다(UE ViewDepthOffset 100 — 채움은 UI 층 가이드가 그린다, 42.8절 8).
    if (state.mode == EditorViewportGizmoMode::Rotate &&
        (state.hiddenParts & EditorViewportGizmoPartBit(Part::RotateArcball)) == 0 &&
        (state.active == Part::None || state.active == Part::RotateArcball)) {
        const float thickness = static_cast<float>(detail::GizmoArcballLinePixels) * state.dpiScale;
        if (auto circle =
                painter.ScreenCircle(detail::GizmoRingRadius, thickness, GizmoArcballLineColor);
            !circle) {
            return circle;
        }
    }

    for (usize index = 0; index < count; ++index) {
        if (auto drawn = DrawGizmoPart(painter, space, state, items[index].part); !drawn) {
            return drawn;
        }
    }

    // 이동 원점 점은 맨 위다(UE OriginElement — 끄는 동안에도 점선이 닿는 지금 원점을 보인다).
    if (state.mode == EditorViewportGizmoMode::Translate) {
        return painter.Disc(detail::GizmoOriginRadius, GizmoOriginColor);
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
