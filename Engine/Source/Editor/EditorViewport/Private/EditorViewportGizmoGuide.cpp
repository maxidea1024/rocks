#include <EditorViewport/EditorViewportGizmoGuide.h>

#include "EditorViewportGizmoLayout.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <EditorViewport/EditorViewportProjection.h>

// 끌기 가이드 계산이다(Docs/Design/RocksStrata 42.8절 8). 이름 끝이 Pixels인 값은 논리 픽셀이고
// 쓸 때 DPI를 곱한다. Units는 gizmo 요소 단위다.
namespace rocks::editor {

namespace {

using Part = EditorViewportGizmoPart;
using Guide = EditorViewportGizmoGuide;
using GuideLine = EditorViewportGizmoGuideLine;
using GuideValue = EditorViewportGizmoGuideValue;

// 이동·크기 점선(UE GizmoElementTranslateGroup DeltaLine — 두께 1.5 × 1.5, 점 4)이다.
constexpr double GuideLinePixels = 2.25;
constexpr double GuideDashPixels = 4.0;
// 원점 → 커서 점선(UE GizmoElementRotateAxis)이다.
constexpr double GuideCursorLinePixels = 1.5;
constexpr double GuideCursorDashPixels = 3.0;
constexpr LinearColor GuideCursorColor{0.0f, 0.0f, 0.0f, 1.0f};
// 부채꼴 채움 알파와 테두리다(테두리 색 = 채도 × 0.5·명도 × 2).
constexpr float GuideFanAlpha = 0.4f;
constexpr double GuideFanOutlinePixels = 1.0;
constexpr float GuideOutlineSaturation = 0.5f;
constexpr float GuideOutlineValue = 2.0f;
// arcball 채움 알파다.
constexpr float GuideArcballAlpha = 0.1f;
// 값 글 상자의 반 크기(최소 폭 80·높이 28)다. 폭이 넓은 글은 그만큼 틈이 준다.
constexpr double GuideLabelHalfWidth = 40.0;
constexpr double GuideLabelHalfHeight = 14.0;
// 상자와 축·고리 사이 틈이다.
constexpr double GuideAxisLabelGapPixels = 14.0;
constexpr double GuideRingLabelGapPixels = 8.0;
// 이동 글은 몸통 끝에서 이만큼 안쪽에 붙는다(UE 10 px — 축 크기 비 1이면 원점에서 93.5 px).
constexpr double GuideTranslateLabelInsetUnits = 10.0 / EditorViewportGizmoSizeCoefficient;
// 여러 축의 값을 한 줄에 쓴 글 상자의 너비 절반이다(축 하나마다).
constexpr double GuideAxisValueHalfWidth = 36.0;
// 가운데 손잡이에서 글까지의 시작 거리(요소 단위)다.
constexpr double GuideCenterHandleUnits = detail::GizmoScreenHandleSize;
constexpr uint32 GuideAxisCount = 3;
// 화면 방향으로 보기에 너무 짧은 길이(픽셀)와 돌지 않았다고 보는 각(라디안)이다.
constexpr double GuideMinScreenLength = 1.0e-6;
constexpr double GuideMinAngle = 1.0e-9;
// 점선을 자를 때 화면 밖에 남기는 폭이다.
constexpr double GuideClipMarginPixels = 16.0;
// 0으로 보이는 거리(cm)다(반올림 잡음 — 42.8절 8).
constexpr double GuideZeroDistance = 0.00005;

// 선분의 매개변수 구간([0, 1] 안)이다.
struct SegmentRange {
    double enter = 0.0;
    double leave = 1.0;
};

// 선분 a → b가 상자 [low, high] 안에 있는 구간이다(없으면 빈 값 — Liang–Barsky).
Optional<SegmentRange> ClipSegment(const Vec2d& a, const Vec2d& b, const Vec2d& low,
                                   const Vec2d& high) noexcept {
    SegmentRange range;
    const Vec2d along = b - a;
    const double starts[2] = {a.x, a.y};
    const double steps[2] = {along.x, along.y};
    const double lows[2] = {low.x, low.y};
    const double highs[2] = {high.x, high.y};
    for (uint32 axis = 0; axis < 2; ++axis) {
        if (steps[axis] == 0.0) {
            if (starts[axis] < lows[axis] || starts[axis] > highs[axis]) {
                return Optional<SegmentRange>();
            }

            continue;
        }

        const double first = (lows[axis] - starts[axis]) / steps[axis];
        const double second = (highs[axis] - starts[axis]) / steps[axis];
        range.enter = math::Max(range.enter, math::Min(first, second));
        range.leave = math::Min(range.leave, math::Max(first, second));
    }

    return range.enter <= range.leave ? Optional<SegmentRange>(range) : Optional<SegmentRange>();
}

// 가이드 하나를 짓는 재료다.
struct GuideContext {
    const EditorViewportProjection& projection;
    const detail::GizmoSpace& space;
    const EditorViewportGizmoDragInfo& drag;
    double dpi = 1.0;
};

// start → end 점선을 더한다(화면 밖은 자른다 — 다 벗어나면 더하지 않는다).
void AddLine(const GuideContext& context, Guide& guide, const Vec2d& start, const Vec2d& end,
             const LinearColor& color, double thicknessPixels, double dashPixels) noexcept {
    const double margin = GuideClipMarginPixels * context.dpi;
    const IntVec2 view = context.projection.PixelSize();
    const Optional<SegmentRange> range =
        ClipSegment(start, end, Vec2d(-margin, -margin), Vec2d(view.x + margin, view.y + margin));
    const Vec2d along = end - start;
    const double length = along.Length();
    if (!range || length < GuideMinScreenLength || guide.lineCount >= Guide::MaxLines) {
        return;
    }

    GuideLine& line = guide.lines[guide.lineCount++];
    line.start = start + along * range->enter;
    line.end = start + along * range->leave;
    line.color = color;
    line.thickness = thicknessPixels * context.dpi;
    line.dash = dashPixels * context.dpi;
    line.dashOffset = length * range->enter;
}

// 축 axis를 따라 원점에서 units 떨어진 점의 픽셀이다.
Optional<Vec2d> AxisPixel(const GuideContext& context, int32 axis, double units) noexcept {
    return context.projection.WorldToPixel(
        context.space.origin + context.drag.axes[axis] * (units * context.space.unitWorld));
}

// direction(화면 단위 벡터) 쪽으로 틈 gap을 두고 놓은 글 상자의 가운데까지 거리(물리 픽셀)다.
double LabelDistance(const GuideContext& context, const Vec2d& direction, double gap,
                     double halfWidth = GuideLabelHalfWidth) noexcept {
    return (gap + math::Abs(direction.x) * halfWidth +
            math::Abs(direction.y) * GuideLabelHalfHeight) *
           context.dpi;
}

// 축 위 units 자리 옆의 글이다: 가로에 가까운 축은 아래, 세로에 가까운 축은 오른쪽이다.
void SetAxisLabel(const GuideContext& context, Guide& guide, GuideValue kind, double value,
                  int32 axis, double units) noexcept {
    const Optional<Vec2d> anchor = AxisPixel(context, axis, units);
    const Optional<Vec2d> ahead = AxisPixel(context, axis, detail::GizmoAxisOffset);
    if (!anchor || !ahead) {
        return;
    }

    const Vec2d along = (*ahead - context.space.originPixel).NormalizedOr(Vec2d(1.0, 0.0));
    Vec2d side(-along.y, along.x);
    const bool horizontal = math::Abs(along.x) >= math::Abs(along.y);
    if (horizontal ? side.y < 0.0 : side.x < 0.0) {
        side = side * -1.0;
    }

    guide.label.kind = kind;
    guide.label.value = value;
    guide.label.center = *anchor + side * LabelDistance(context, side, GuideAxisLabelGapPixels);
    guide.label.origin = context.space.originPixel;
}

// 평면 손잡이의 바깥쪽, 가운데 손잡이면 보이는 축들의 반대쪽에 글 자리를 잡는다. halfWidth는
// 상자 너비의 절반(논리 픽셀)이다.
void PlaceCenterLabel(const GuideContext& context, Guide& guide, double halfWidth) noexcept {
    const Vec2d& origin = context.space.originPixel;
    const int32 normal = detail::GizmoPlaneNormalIndexOf(context.drag.part);
    Vec2d anchor = origin;
    Vec2d outward(0.0, 1.0);
    if (normal >= 0) {
        const Vec3d diagonal =
            context.drag.axes[(normal + 1) % 3] + context.drag.axes[(normal + 2) % 3];
        const Optional<Vec2d> handle = context.projection.WorldToPixel(
            context.space.origin +
            diagonal * (detail::GizmoPlanarOffset * context.space.unitWorld));
        if (handle) {
            anchor = *handle;
            outward = (anchor - origin).NormalizedOr(outward);
        }
    } else {
        Vec2d along;
        for (int32 axis = 0; axis < 3; ++axis) {
            const Optional<Vec2d> tip = AxisPixel(context, axis, detail::GizmoAxisOffset);
            along += tip ? *tip - origin : Vec2d();
        }

        // 축 셋이 서로 지워지는 방향이면 아래다.
        outward = along.Length() > context.dpi ? (along * -1.0).NormalizedOr(outward) : outward;
        anchor = origin + outward * (GuideCenterHandleUnits * context.space.unitPixels);
    }

    guide.label.center =
        anchor + outward * LabelDistance(context, outward, GuideAxisLabelGapPixels, halfWidth);
    guide.label.origin = origin;
}

// 평면·가운데 이동의 글이다: 움직일 수 있는 축마다 그 축으로 간 거리다.
void SetMoveLabel(const GuideContext& context, Guide& guide) noexcept {
    const int32 normal = detail::GizmoPlaneNormalIndexOf(context.drag.part);
    uint32 count = 0;
    for (uint32 axis = 0; axis < GuideAxisCount; ++axis) {
        if (static_cast<int32>(axis) == normal) {
            continue;
        }

        guide.label.axes = static_cast<uint8>(guide.label.axes | (1u << axis));
        guide.label.distances[axis] = Dot(context.drag.translation, context.drag.axes[axis]);
        ++count;
    }

    guide.label.kind = GuideValue::AxisDistances;
    PlaceCenterLabel(context, guide, GuideAxisValueHalfWidth * count);
}

void MakeTranslateGuide(const GuideContext& context, Guide& guide) noexcept {
    // 시작 자리가 원근 눈 뒤로 갔으면(끄는 중 카메라 이동) 점선·표시 없이 글만 보인다.
    guide.originMark = context.projection.WorldToPixel(context.drag.origin);
    if (guide.originMark) {
        AddLine(context, guide, *guide.originMark, context.space.originPixel,
                detail::GizmoInteractColor, GuideLinePixels, GuideDashPixels);
    }

    const int32 axis = detail::GizmoAxisIndexOf(context.drag.part);
    if (axis >= 0) {
        SetAxisLabel(context, guide, GuideValue::Distance,
                     Dot(context.drag.translation, context.drag.axes[axis]), axis,
                     detail::GizmoAxisOffset + context.space.translateLength -
                         GuideTranslateLabelInsetUnits);
    } else {
        SetMoveLabel(context, guide);
    }
}

// 부채꼴 테두리 색이다(축 색의 채도 × 0.5·명도 × 2, 최대 1).
LinearColor FanOutlineColor(const LinearColor& color) noexcept {
    LinearColor hsv = color.LinearRGBToHSV();
    hsv.g *= GuideOutlineSaturation;
    hsv.b = math::Min(hsv.b * GuideOutlineValue, 1.0f);
    return hsv.HSVToLinearRGB();
}

void MakeRotateGuide(const GuideContext& context, Guide& guide) noexcept {
    const EditorViewportGizmoDragInfo& drag = context.drag;
    const int32 axis = detail::GizmoAxisIndexOf(drag.part);
    const bool screen = axis < 0;
    const double ringUnits = screen ? context.space.screenRingRadius : context.space.ringRadius;
    const double halfLine =
        screen ? detail::GizmoScreenRingLine * 0.5 : detail::GizmoRingTubeRadius;
    const double ringWorld = ringUnits * context.space.unitWorld;
    // 채움이 고리 선을 덮지 않게 관 안쪽까지만 온다(STD286).
    const double fanWorld = (ringUnits - halfLine) * context.space.unitWorld;
    const LinearColor color = screen ? detail::GizmoWhiteColor : detail::GizmoAxisColors[axis];

    const double angle = math::Clamp(drag.angle, -math::TwoPi<double>, math::TwoPi<double>);
    const uint32 segments =
        math::Abs(angle) < GuideMinAngle
            ? 0
            : static_cast<uint32>(math::Clamp(
                  math::CeilToInt32(math::Abs(angle) / math::TwoPi<double> * Guide::FanSegments), 1,
                  static_cast<int32>(Guide::FanSegments)));
    guide.fan[0] = context.space.originPixel;
    uint32 count = 1;
    for (uint32 index = 0; index <= segments; ++index) {
        const double turned = segments == 0 ? 0.0 : angle * index / segments;
        const Vec3d direction =
            Quatd::FromUnitAxisAngle(drag.arcAxis, turned).RotateVector(drag.arcStart);
        const Optional<Vec2d> point =
            context.projection.WorldToPixel(context.space.origin + direction * fanWorld);
        if (!point) {
            // 고리 일부가 눈 뒤다(원점 바로 앞의 카메라) — 부채꼴 없이 둔다.
            count = 0;
            break;
        }

        guide.fan[count++] = *point;
    }

    guide.fanCount = count;
    guide.fanFill = LinearColor(color.r, color.g, color.b, GuideFanAlpha);
    guide.fanOutline = screen ? color : FanOutlineColor(color);
    guide.fanOutlineThickness = GuideFanOutlinePixels * context.dpi;
    guide.originMark = context.space.originPixel;
    if (drag.followsCursor) {
        AddLine(context, guide, context.space.originPixel, drag.pixel, GuideCursorColor,
                GuideCursorLinePixels, GuideCursorDashPixels);
    }

    // 글은 지금 방향의 고리 밖이다. 부호는 Rotator 값의 부호다(Z 그대로, X·Y는 뒤집음 — 화면
    // 고리는 시계 방향이 양).
    const Vec3d current =
        Quatd::FromUnitAxisAngle(drag.arcAxis, drag.angle).RotateVector(drag.arcStart);
    const Optional<Vec2d> rim =
        context.projection.WorldToPixel(context.space.origin + current * ringWorld);
    if (!rim) {
        return;
    }

    const Vec2d outward = (*rim - context.space.originPixel).NormalizedOr(Vec2d(0.0, -1.0));
    const double sign = drag.part == Part::RotateZ ? 1.0 : -1.0;
    guide.label.kind = GuideValue::Angle;
    guide.label.value = math::RadiansToDegrees(drag.angle) * sign;
    guide.label.center = *rim + outward * LabelDistance(context, outward, GuideRingLabelGapPixels);
    guide.label.origin = context.space.originPixel;
}

void MakeScaleGuide(const GuideContext& context, Guide& guide) noexcept {
    const EditorViewportGizmoDragInfo& drag = context.drag;
    const int32 single = detail::GizmoAxisIndexOf(drag.part);
    // 크기 머리의 시작 자리(몸통 끝)다.
    const double headUnits = detail::GizmoAxisOffset + context.space.scaleLength;
    constexpr Part ScaleAxes[3] = {Part::ScaleX, Part::ScaleY, Part::ScaleZ};
    for (int32 axis = 0; axis < 3; ++axis) {
        if (axis != single && !detail::GizmoScaleDragMovesAxis(drag.part, ScaleAxes[axis])) {
            continue;
        }

        const double moved =
            detail::GizmoComponent(drag.scalePixels, axis) / context.space.unitPixels;
        const double head = headUnits + moved;
        // 원점 쪽 머리 면이다. 늘리면 몸통 끝 쪽, 원점을 지나면 바깥 면이다. 줄였지만 머리가 원점을
        // 다 지나지 않았으면 몸통이 짧아질 뿐이다(장면 쪽).
        const double passed = head + detail::GizmoScaleHeadSize;
        if (moved > 0.0 || passed < 0.0) {
            const Optional<Vec2d> from = AxisPixel(context, axis, moved > 0.0 ? headUnits : 0.0);
            const Optional<Vec2d> to = AxisPixel(context, axis, moved > 0.0 ? head : passed);
            if (from && to) {
                AddLine(context, guide, *from, *to,
                        single >= 0 ? detail::GizmoInteractColor : detail::GizmoAxisColors[axis],
                        GuideLinePixels, GuideDashPixels);
            }
        }

        if (axis == single) {
            SetAxisLabel(context, guide, GuideValue::Ratio,
                         detail::GizmoComponent(drag.scale, axis), axis,
                         headUnits + detail::GizmoScaleHeadSize * 0.5 + moved);
        }
    }

    if (single < 0) {
        // 평면과 균일은 움직이는 축의 비가 모두 같다.
        const int32 normal = detail::GizmoPlaneNormalIndexOf(drag.part);
        guide.label.kind = GuideValue::Ratio;
        guide.label.value = detail::GizmoComponent(drag.scale, normal >= 0 ? (normal + 1) % 3 : 0);
        PlaceCenterLabel(context, guide, GuideLabelHalfWidth);
    }
}

// arcball 안쪽 원 채움이다(화면 원 — 테두리는 장면 쪽이 그린다).
void MakeArcballGuide(const GuideContext& context, Guide& guide) noexcept {
    const double radius = context.space.ringRadius * context.space.unitPixels;
    guide.fan[0] = context.space.originPixel;
    for (uint32 index = 0; index <= Guide::FanSegments; ++index) {
        const double turned = math::TwoPi<double> * index / Guide::FanSegments;
        guide.fan[index + 1] =
            context.space.originPixel + Vec2d(math::Cos(turned), math::Sin(turned)) * radius;
    }

    guide.fanCount = Guide::MaxFanPoints;
    const LinearColor& color = detail::GizmoWhiteColor;
    guide.fanFill = LinearColor(color.r, color.g, color.b, GuideArcballAlpha);
    if (context.drag.part != Part::RotateArcball) {
        return;
    }

    // 끄는 동안 돈 각을 원 아래에 보인다(축이 걸음마다 달라 부호가 없다).
    const Vec2d below(0.0, 1.0);
    guide.label.kind = GuideValue::Angle;
    guide.label.value = math::RadiansToDegrees(context.drag.angle);
    guide.label.center = context.space.originPixel +
                         below * (radius + LabelDistance(context, below, GuideRingLabelGapPixels));
    guide.label.origin = context.space.originPixel;
}

// 소수 digits 자리로 반올림한 값이다(-0은 0 — 부호가 거꾸로 보이지 않는다).
double RoundDigits(double value, int32 digits) noexcept {
    double unit = 1.0;
    for (int32 index = 0; index < digits; ++index) {
        unit *= 10.0;
    }

    const double rounded = math::Round(value * unit) / unit;
    return rounded == 0.0 ? 0.0 : rounded;
}

// 거리 단위 하나다(cm 기준 — 큰 것부터).
struct DistanceUnit {
    StringView name;
    double centimeters = 1.0;
    int32 digits = 1;
};

constexpr DistanceUnit DistanceUnits[] = {
    {"km", 100000.0, 2}, {"m", 100.0, 2}, {"cm", 1.0, 1}, {"mm", 0.1, 1}, {"µm", 0.0001, 1}};
// 잡음 크기의 거리를 보이는 단위(cm)의 자리다.
constexpr usize DistanceDefaultUnit = 2;

Result<void> AppendDistance(double value, StringBuilderBase& out) noexcept {
    const double magnitude = math::Abs(value);
    if (magnitude < GuideZeroDistance) {
        return out.TryAppendFormat("{:.1f} {}", 0.0, DistanceUnits[DistanceDefaultUnit].name);
    }

    // 맞는 단위가 없으면 가장 작은 단위다.
    const DistanceUnit* chosen = nullptr;
    for (const DistanceUnit& unit : DistanceUnits) {
        chosen = &unit;
        // 표시 자릿수로 반올림하면 1이 되는 값도 그 단위다("1000.00 m" 대신 "1.00 km").
        if (RoundDigits(magnitude / unit.centimeters, unit.digits) >= 1.0) {
            break;
        }
    }

    const double shown = RoundDigits(value / chosen->centimeters, chosen->digits);
    return chosen->digits == 2 ? out.TryAppendFormat("{:.2f} {}", shown, chosen->name)
                               : out.TryAppendFormat("{:.1f} {}", shown, chosen->name);
}

// "X 120.0 cm   Y -30.0 cm"처럼 축마다 쓴다.
Result<void> AppendAxisDistances(const EditorViewportGizmoGuideLabel& label,
                                 StringBuilderBase& out) noexcept {
    constexpr StringView AxisNames[GuideAxisCount] = {"X", "Y", "Z"};
    bool first = true;
    for (uint32 axis = 0; axis < GuideAxisCount; ++axis) {
        if ((label.axes & (1u << axis)) == 0) {
            continue;
        }

        if (auto named = out.TryAppendFormat("{}{} ", first ? StringView() : StringView("   "),
                                             AxisNames[axis]);
            !named) {
            return named;
        }

        if (auto written = AppendDistance(label.distances[axis], out); !written) {
            return written;
        }

        first = false;
    }

    return Result<void>::Success();
}

} // namespace

Optional<EditorViewportGizmoGuide>
MakeEditorViewportGizmoGuide(const EditorViewportProjection& projection,
                             const EditorViewportGizmoState& state,
                             const EditorViewportGizmoDragInfo& drag) noexcept {
    const bool dragging = drag.part != Part::None;
    const Part shown = dragging ? drag.part : state.hovered;
    if (shown == Part::None || (!dragging && shown != Part::RotateArcball)) {
        return Optional<Guide>();
    }

    const Optional<detail::GizmoSpace> space = detail::MakeGizmoSpace(projection, state);
    if (!space) {
        return Optional<Guide>();
    }

    const GuideContext context{projection, *space, drag, static_cast<double>(state.dpiScale)};
    Guide guide;
    if (shown == Part::RotateArcball) {
        MakeArcballGuide(context, guide);
        return Optional<Guide>(guide);
    }

    switch (EditorViewportGizmoModeOf(shown)) {
    case EditorViewportGizmoMode::Translate:
        MakeTranslateGuide(context, guide);
        break;
    case EditorViewportGizmoMode::Rotate:
        MakeRotateGuide(context, guide);
        break;
    case EditorViewportGizmoMode::Scale:
        MakeScaleGuide(context, guide);
        break;
    case EditorViewportGizmoMode::Select:
        // Select에는 부위가 없다.
        break;
    }

    return Optional<Guide>(guide);
}

Result<void> AppendEditorViewportGizmoGuideText(const EditorViewportGizmoGuideLabel& label,
                                                StringBuilderBase& out) noexcept {
    switch (label.kind) {
    case GuideValue::Distance:
        return AppendDistance(label.value, out);
    case GuideValue::AxisDistances:
        return AppendAxisDistances(label, out);
    case GuideValue::Angle:
        return out.TryAppendFormat("{:+.1f}°", RoundDigits(label.value, 1));
    case GuideValue::Ratio:
        return out.TryAppendFormat("{:+.2f}x", RoundDigits(label.value, 2));
    case GuideValue::None:
        break;
    }

    return Result<void>::Success();
}

Vec2d PlaceEditorViewportGizmoGuideLabel(const Vec2d& center, const Vec2d& origin,
                                         const Vec2d& size, const Vec2d& view,
                                         double padding) noexcept {
    Vec2d low = size * 0.5 + Vec2d(padding, padding);
    Vec2d high = view - low;
    if (low.x > high.x) {
        low.x = high.x = view.x * 0.5;
    }

    if (low.y > high.y) {
        low.y = high.y = view.y * 0.5;
    }

    const Vec2d clamped(math::Clamp(center.x, low.x, high.x), math::Clamp(center.y, low.y, high.y));
    if (clamped == center) {
        return center;
    }

    const Optional<SegmentRange> range = ClipSegment(origin, center, low, high);
    return range ? origin + (center - origin) * range->leave : clamped;
}

} // namespace rocks::editor
