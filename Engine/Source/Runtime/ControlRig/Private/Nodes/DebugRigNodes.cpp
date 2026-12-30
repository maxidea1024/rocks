#include "BuiltInRigNodes.h"
#include "RigArrayOperation.h"
#include "RigDebugLines.h"
#include "RigDebugText.h"
#include "RigElementAccess.h"
#include "RigModuleScopes.h"
#include "RigNodeTable.h"
#include "RigSpatialMath.h"

#include <ControlRig/RigDebugOutput.h>
#include <ControlRig/RigExecutionContext.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

// 화면에 그리고 적는 노드다(Docs/Design/ControlRig 9.11절). 계층과 값을 바꾸지 않는다. 그리는 곳이
// 없으면 틀린 입력도 알리지 않고 바로 돌아간다.
namespace rocks::rig_nodes {

namespace debug_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin TransformPin = RigInputPin("Transform", Type::Transform);
constexpr RigNodePin PositionsPin = RigArrayPin(RigInputPin("Positions", Type::Vec3));
constexpr RigNodePin RadiusPin = RigInputPin("Radius", Type::Float, 10.0);
constexpr RigNodePin ScalePin = RigInputPin("Scale", Type::Float, 10.0);
constexpr RigNodePin SegmentsPin = RigInputPin("Segments", Type::Int, 16);
constexpr RigNodePin ColorPin = RigInputPin("Color", Type::Color, LinearColor::Red());
// 부모를 잇는 선의 색이다. 축의 빨강과 구별한다.
constexpr RigNodePin ParentColorPin = RigInputPin("Color", Type::Color, LinearColor::White());
constexpr RigNodePin ThicknessPin = RigInputPin("Thickness", Type::Float);
constexpr RigNodePin SizePin = RigInputPin("Size", Type::Float, 10.0);
constexpr RigNodePin SpacePin = RigInputPin("Space", Type::Element);
constexpr RigNodePin EnabledPin = RigInputPin("Enabled", Type::Bool, true);

constexpr RigNodePin PointPins[] = {RigExecuteInputPin(),
                                    RigInputPin("Position", Type::Vec3),
                                    ColorPin,
                                    SizePin,
                                    SpacePin,
                                    EnabledPin,
                                    RigExecuteOutputPin()};
constexpr RigNodePin PointsPins[] = {
    RigExecuteInputPin(), PositionsPin,         ColorPin, SizePin, SpacePin,
    EnabledPin,           RigExecuteOutputPin()};
constexpr RigNodePin LinePins[] = {RigExecuteInputPin(),
                                   RigInputPin("Start", Type::Vec3),
                                   RigInputPin("End", Type::Vec3),
                                   ColorPin,
                                   ThicknessPin,
                                   SpacePin,
                                   EnabledPin,
                                   RigExecuteOutputPin()};
constexpr RigNodePin StripPins[] = {RigExecuteInputPin(), PositionsPin, ColorPin,
                                    ThicknessPin,         SpacePin,     EnabledPin,
                                    RigExecuteOutputPin()};
constexpr RigNodePin SplinePins[] = {RigExecuteInputPin(),
                                     RigArrayPin(RigInputPin("Spline", Type::Transform)),
                                     ColorPin,
                                     ThicknessPin,
                                     SpacePin,
                                     EnabledPin,
                                     RigExecuteOutputPin()};
constexpr RigNodePin AxesPins[] = {RigExecuteInputPin(), TransformPin, ScalePin,
                                   ThicknessPin,         SpacePin,     EnabledPin,
                                   RigExecuteOutputPin()};
constexpr RigNodePin BoxPins[] = {RigExecuteInputPin(),
                                  TransformPin,
                                  RigInputPin("Extent", Type::Vec3, Vec3d(10.0, 10.0, 10.0)),
                                  ColorPin,
                                  ThicknessPin,
                                  SpacePin,
                                  EnabledPin,
                                  RigExecuteOutputPin()};
constexpr RigNodePin RectanglePins[] = {RigExecuteInputPin(),
                                        TransformPin,
                                        RigInputPin("Extent", Type::Vec2, Vec2d(10.0, 10.0)),
                                        ColorPin,
                                        ThicknessPin,
                                        SpacePin,
                                        EnabledPin,
                                        RigExecuteOutputPin()};
constexpr RigNodePin SpherePins[] = {
    RigExecuteInputPin(), TransformPin, RadiusPin,  SegmentsPin,          ColorPin,
    ThicknessPin,         SpacePin,     EnabledPin, RigExecuteOutputPin()};
constexpr RigNodePin ArcPins[] = {
    RigExecuteInputPin(),
    TransformPin,
    RadiusPin,
    SegmentsPin,
    Labeled(RigInputPin("StartDegrees", Type::Float), "Start Degrees"),
    Labeled(RigInputPin("EndDegrees", Type::Float, 360.0), "End Degrees"),
    ColorPin,
    ThicknessPin,
    SpacePin,
    EnabledPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin HierarchyPins[] = {
    RigExecuteInputPin(),
    Labeled(RigInputPin("AllItems", Type::Bool, true), "All Items"),
    RigArrayPin(RigInputPin("Items", Type::Element)),
    ScalePin,
    RigInputPin("Initial", Type::Bool),
    ParentColorPin,
    ThicknessPin,
    SpacePin,
    EnabledPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin PrintPins[] = {RigExecuteInputPin(), RigInputPin("Label", Type::Name),
                                    AnyInputPin("Value"), EnabledPin, RigExecuteOutputPin()};

// 노드의 끝에 있는 핀의 값이다.
struct DrawStyle {
    LinearColor color = LinearColor::Red();
    // 선의 두께나 점의 크기다.
    double width = 0.0;
    Transform3d space;
};

// 끝의 세 핀 두께(크기), Space, Enabled를 읽는다. 거짓이면 그리지 않는다. 그리려는데 틀린
// 입력이면 오류를 알렸다.
bool ReadStyle(RigExecutionContext& context, Inputs inputs, DrawStyle& out) noexcept {
    if (context.Debug() == nullptr || !inputs.Last().Get<bool>()) {
        return false;
    }

    out.width = math::Max(inputs.Last(2).Get<double>(), 0.0);
    if (!math::IsFinite(inputs.Last(2).Get<double>())) {
        context.Fail(RigNodeError::NotFinite);
        return false;
    }

    const RigValueView& space = inputs.Last(1);
    if (space.Get<RigElementRef>().key.name.IsNone()) {
        // 빈 이름은 rig의 원점이다.
        return true;
    }

    const uint32 element = FindPlacedElement(context, space);
    if (element == RigHierarchy::NoElement) {
        return false;
    }

    out.space = ReadElement(context.Hierarchy(), element, RigSpace::Global, RigPoseKind::Current);
    return true;
}

// 앞에 Color가 더 있는 노드다.
bool ReadColoredStyle(RigExecutionContext& context, Inputs inputs, DrawStyle& out) noexcept {
    if (!ReadStyle(context, inputs, out)) {
        return false;
    }

    out.color = inputs.Last(3).Get<LinearColor>();
    if (!out.color.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return false;
    }

    return true;
}

// Transform 핀에 놓인 도형을 그린다.
class ShapeLines {
public:
    ShapeLines(RigExecutionContext& context, const DrawStyle& style,
               const Transform3d& place) noexcept
        : lines_(context, style.color, style.width, style.space), place_(place) {
    }

    void Add(const Vec3d& from, const Vec3d& to) noexcept {
        lines_.Add(place_.TransformPoint(from), place_.TransformPoint(to));
    }

    // right에서 up 쪽으로 도는 호다. 각은 라디안이다.
    void AddArc(const Vec3d& right, const Vec3d& up, double start, double sweep,
                uint32 segments) noexcept {
        Vec3d from = OnCircle(right, up, start);
        for (uint32 index = 1; index <= segments; ++index) {
            const Vec3d to = OnCircle(right, up, start + sweep * index / segments);
            Add(from, to);
            from = to;
        }
    }

private:
    static Vec3d OnCircle(const Vec3d& right, const Vec3d& up, double angle) noexcept {
        double sine = 0.0;
        double cosine = 0.0;
        math::SinCos(angle, sine, cosine);
        return right * cosine + up * sine;
    }

    RigDebugLines lines_;
    Transform3d place_;
};

// 모든 도형의 첫 입력이 Transform이다.
bool ReadShape(RigExecutionContext& context, Inputs inputs, DrawStyle& style,
               Transform3d& place) noexcept {
    return ReadColoredStyle(context, inputs, style) &&
           ReadTransform(context, inputs[0].Get<Transform3d>(), place);
}

uint32 ReadSegments(const RigValueView& value) noexcept {
    return static_cast<uint32>(math::Clamp(value.Get<int32>(), 3, 64));
}

void DrawPositions(RigExecutionContext& context, Span<const Vec3d> positions,
                   const DrawStyle& style) noexcept {
    Vec3d points[RigDebugLines::MaxPoints];
    usize count = 0;
    const auto send = [&]() noexcept {
        if (count != 0) {
            context.Debug()->DrawPoints(Span<const Vec3d>(points, count), style.color, style.width);
            count = 0;
        }
    };
    for (const Vec3d& position : positions) {
        const Vec3d point = style.space.TransformPoint(position);
        if (!point.IsFinite()) {
            context.Fail(RigNodeError::NotFinite);
            continue;
        }

        if (count == RigDebugLines::MaxPoints) {
            send();
        }

        points[count++] = point;
    }

    send();
}

void ExecutePoint(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    DrawStyle style;
    if (ReadColoredStyle(context, inputs, style)) {
        DrawPositions(context, Span<const Vec3d>(&inputs[0].Get<Vec3d>(), 1), style);
    }
}

void ExecutePoints(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    DrawStyle style;
    const Span<const Vec3d> positions = inputs[0].Values<Vec3d>();
    if (ReadColoredStyle(context, inputs, style) && context.Spend(positions.Size())) {
        DrawPositions(context, positions, style);
    }
}

void ExecuteLine(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    DrawStyle style;
    if (ReadColoredStyle(context, inputs, style)) {
        RigDebugLines lines(context, style.color, style.width, style.space);
        lines.Add(inputs[0].Get<Vec3d>(), inputs[1].Get<Vec3d>());
    }
}

void ExecuteStrip(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    DrawStyle style;
    const Span<const Vec3d> positions = inputs[0].Values<Vec3d>();
    if (!ReadColoredStyle(context, inputs, style) || !context.Spend(positions.Size())) {
        return;
    }

    RigDebugLines lines(context, style.color, style.width, style.space);
    for (usize index = 1; index < positions.Size(); ++index) {
        lines.Add(positions[index - 1], positions[index]);
    }
}

void ExecuteSpline(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    DrawStyle style;
    const Span<const Transform3d> samples = inputs[0].Values<Transform3d>();
    if (!ReadColoredStyle(context, inputs, style) || !context.Spend(samples.Size())) {
        return;
    }

    RigDebugLines lines(context, style.color, style.width, style.space);
    for (usize index = 1; index < samples.Size(); ++index) {
        lines.Add(samples[index - 1].translation, samples[index].translation);
    }
}

// 축 셋을 색마다 모아 그린다.
class AxisLines {
public:
    AxisLines(RigExecutionContext& context, const DrawStyle& style, double scale) noexcept
        : x_(context, LinearColor::Red(), style.width, style.space),
          y_(context, LinearColor::Green(), style.width, style.space),
          z_(context, LinearColor::Blue(), style.width, style.space), scale_(scale) {
    }

    void Add(const Transform3d& place) noexcept {
        x_.Add(place.translation, place.TransformPoint(Vec3d(scale_, 0.0, 0.0)));
        y_.Add(place.translation, place.TransformPoint(Vec3d(0.0, scale_, 0.0)));
        z_.Add(place.translation, place.TransformPoint(Vec3d(0.0, 0.0, scale_)));
    }

private:
    RigDebugLines x_;
    RigDebugLines y_;
    RigDebugLines z_;
    double scale_;
};

void ExecuteAxes(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    DrawStyle style;
    Transform3d place;
    if (ReadStyle(context, inputs, style) &&
        ReadTransform(context, inputs[0].Get<Transform3d>(), place)) {
        AxisLines(context, style, inputs[1].Get<double>()).Add(place);
    }
}

void ExecuteBox(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    DrawStyle style;
    Transform3d place;
    if (!ReadShape(context, inputs, style, place)) {
        return;
    }

    const Vec3d& extent = inputs[1].Get<Vec3d>();
    // corner의 비트마다 축 하나의 앞뒤다. 비트 하나만 다른 두 꼭짓점이 모서리다.
    const auto cornerAt = [&extent](uint32 corner) noexcept {
        return Vec3d((corner & 1) != 0 ? extent.x : -extent.x,
                     (corner & 2) != 0 ? extent.y : -extent.y,
                     (corner & 4) != 0 ? extent.z : -extent.z);
    };
    ShapeLines lines(context, style, place);
    for (uint32 corner = 0; corner < 8; ++corner) {
        for (uint32 axis = 1; axis < 8; axis <<= 1) {
            if ((corner & axis) == 0) {
                lines.Add(cornerAt(corner), cornerAt(corner | axis));
            }
        }
    }
}

void ExecuteRectangle(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    DrawStyle style;
    Transform3d place;
    if (!ReadShape(context, inputs, style, place)) {
        return;
    }

    const Vec2d& extent = inputs[1].Get<Vec2d>();
    const Vec3d corners[] = {
        {-extent.x, -extent.y, 0.0},
        {extent.x, -extent.y, 0.0},
        {extent.x, extent.y, 0.0},
        {-extent.x, extent.y, 0.0},
    };
    ShapeLines lines(context, style, place);
    for (uint32 index = 0; index < 4; ++index) {
        lines.Add(corners[index], corners[(index + 1) % 4]);
    }
}

void ExecuteSphere(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    DrawStyle style;
    Transform3d place;
    if (!ReadShape(context, inputs, style, place)) {
        return;
    }

    const double radius = inputs[1].Get<double>();
    const uint32 segments = ReadSegments(inputs[2]);
    if (!context.Spend(3 * segments)) {
        return;
    }

    const Vec3d x(radius, 0.0, 0.0);
    const Vec3d y(0.0, radius, 0.0);
    const Vec3d z(0.0, 0.0, radius);
    ShapeLines lines(context, style, place);
    lines.AddArc(x, y, 0.0, math::TwoPi<double>, segments);
    lines.AddArc(x, z, 0.0, math::TwoPi<double>, segments);
    lines.AddArc(y, z, 0.0, math::TwoPi<double>, segments);
}

void ExecuteArc(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    DrawStyle style;
    Transform3d place;
    if (!ReadShape(context, inputs, style, place)) {
        return;
    }

    const double start = inputs[3].Get<double>();
    const double end = inputs[4].Get<double>();
    if (!math::IsFinite(start) || !math::IsFinite(end)) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    const uint32 segments = ReadSegments(inputs[2]);
    if (!context.Spend(segments)) {
        return;
    }

    const double radius = inputs[1].Get<double>();
    // 한 바퀴를 넘으면 같은 선을 다시 그린다.
    const double sweep = math::Clamp(end - start, -360.0, 360.0);
    ShapeLines(context, style, place)
        .AddArc(Vec3d(radius, 0.0, 0.0), Vec3d(0.0, radius, 0.0),
                math::DegreesToRadians(math::Fmod(start, 360.0)), math::DegreesToRadians(sweep),
                segments);
}

// All Items, Items, Scale, Initial의 순서다.
void ExecuteHierarchy(RigExecutionContext& context, const void* settings, Inputs inputs,
                      Outputs) noexcept {
    DrawStyle style;
    if (!ReadColoredStyle(context, inputs, style)) {
        return;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    const RigPoseKind pose = ReadPose(inputs[3]);
    RigDebugLines parents(context, style.color, style.width, style.space);
    AxisLines axes(context, style, inputs[2].Get<double>());
    // isShown은 부모까지 선을 이을지다. 거짓을 주면 명령의 한도를 넘은 것이다.
    const auto draw = [&](uint32 element, auto&& isShown) noexcept {
        // 채널은 자리가 없다.
        if (hierarchy.IsChannel(element)) {
            return true;
        }

        if (!context.Spend(hierarchy.ParentCount(element))) {
            return false;
        }

        const Transform3d place = hierarchy.Transform(element, RigSpace::Global, pose);
        axes.Add(place);
        for (uint32 index = 0; index < hierarchy.ParentCount(element); ++index) {
            const uint32 parent = hierarchy.Parent(element, index);
            if (isShown(parent) && hierarchy.ParentWeight(element, index, pose).AffectsAny()) {
                parents.Add(place.translation,
                            hierarchy.Transform(parent, RigSpace::Global, pose).translation);
            }
        }

        return true;
    };

    if (inputs[0].Get<bool>()) {
        const auto& scope = *static_cast<const RigItemScopeProperties*>(settings);
        const uint32 count = hierarchy.ElementCount();
        if (!context.Spend(count)) {
            return;
        }

        for (uint32 element = 0; element < count; ++element) {
            if (HasRigTransform(hierarchy.Kind(element)) && IsInScope(context, scope, element) &&
                !draw(element, [](uint32) noexcept { return true; })) {
                return;
            }
        }

        return;
    }

    const Span<const RigElementRef> items = inputs[1].Values<RigElementRef>();
    const uint32 count = hierarchy.ElementCount();
    if (items.IsEmpty() || !context.Spend(items.Size() + count / 32)) {
        return;
    }

    // 고른 것끼리만 잇는다. 요소마다 한 번만 그린다.
    const Span<uint8> isListed = context.Scratch<uint8>(count);
    if (isListed.Size() != count) {
        return;
    }

    platform::MemoryZero(isListed.Data(), count);
    for (const RigElementRef& item : items) {
        const uint32 element = FindPlacedElement(context, item);
        if (element != RigHierarchy::NoElement) {
            isListed[element] = 1;
        }
    }

    for (uint32 element = 0; element < count; ++element) {
        if (isListed[element] != 0 &&
            !draw(element, [&](uint32 parent) noexcept { return isListed[parent] != 0; })) {
            return;
        }
    }
}

void ExecutePrint(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    if (context.Debug() == nullptr || !inputs[2].Get<bool>()) {
        return;
    }

    // 넘치는 글은 잘린다. 자세 하나와 가장 긴 이름 둘이 든다.
    char storage[1024];
    FixedStringBuilder text{Span<char>(storage)};
    const Name label = inputs[0].Get<Name>();
    if (!label.IsNone()) {
        AppendDebugName(context, label, text);
        (void)text.TryAppend(": ");
    }

    AppendDebugValue(context, inputs[1], text);
    context.Debug()->Print(context.Module(), context.NodeIndex(), context.Iteration(), text.View());
}

constexpr StringView Category = "Debug";

constexpr RigNodeType DebugNode(StringView key, StringView displayName, Span<const RigNodePin> pins,
                                RigExecuteFn execute, StringView keywords,
                                StringView tooltip) noexcept {
    RigNodeType type = ExecutionNode(key, displayName, Category, pins, execute, keywords, tooltip);
    type.isDebug = true;
    return type;
}

constexpr RigNodeType PrintNode() noexcept {
    RigNodeType type =
        DebugNode("Rig.Debug.Print", "Print", PrintPins, &ExecutePrint,
                  "Log String Text Value Output Trace Watch",
                  "Shows a value as text. Inside a loop each iteration has its own line.");
    type.anyTypes = ArrayTypes;
    return type;
}

constexpr RigNodeType Nodes[] = {
    DebugNode("Rig.Debug.DrawPoint", "Draw Point", PointPins, &ExecutePoint, "Dot Position Vector",
              "Draws a point. Size is in pixels."),
    DebugNode("Rig.Debug.DrawPoints", "Draw Points", PointsPins, &ExecutePoints,
              "Dot Positions Vector Array", "Draws every position as a point. Size is in pixels."),
    DebugNode("Rig.Debug.DrawLine", "Draw Line", LinePins, &ExecuteLine, "Segment Vector",
              "Draws a line from Start to End. A Thickness of 0 is one pixel wide."),
    DebugNode("Rig.Debug.DrawLineStrip", "Draw Line Strip", StripPins, &ExecuteStrip,
              "Polyline Path Chain Array", "Draws lines that connect the positions in order."),
    DebugNode("Rig.Debug.DrawSpline", "Draw Spline", SplinePins, &ExecuteSpline,
              "Curve Path Transforms Array",
              "Draws a spline as lines between its samples. A Thickness of 0 is one pixel wide."),
    DebugNode("Rig.Debug.DrawAxes", "Draw Axes", AxesPins, &ExecuteAxes,
              "Transform Gizmo Orientation Frame",
              "Draws the axes of a transform: X red, Y green, Z blue. Scale is their length."),
    DebugNode("Rig.Debug.DrawBox", "Draw Box", BoxPins, &ExecuteBox, "Cube Bounds Primitive",
              "Draws the edges of a box. Extent is half of its size."),
    DebugNode("Rig.Debug.DrawRectangle", "Draw Rectangle", RectanglePins, &ExecuteRectangle,
              "Square Plane Primitive",
              "Draws a rectangle on the XY plane of Transform. Extent is half of its size."),
    DebugNode("Rig.Debug.DrawSphere", "Draw Sphere", SpherePins, &ExecuteSphere,
              "Ball Radius Primitive", "Draws a sphere as three circles."),
    DebugNode("Rig.Debug.DrawArc", "Draw Arc", ArcPins, &ExecuteArc,
              "Circle Angle Limit Cone Primitive",
              "Draws a part of a circle on the XY plane of Transform. 0 degrees is the X axis and "
              "90 degrees is the Y axis."),
    WithItemScope(DebugNode(
        "Rig.Debug.DrawHierarchy", "Draw Hierarchy", HierarchyPins, &ExecuteHierarchy,
        "Bones Skeleton Controls Pose Items",
        "Draws the axes of the elements and lines to the parents they follow. With Items, only "
        "parents that are also in Items are linked. In a module, All Items leaves out the "
        "elements of other modules unless Whole Rig is on.")),
    PrintNode(),
};

} // namespace

} // namespace debug_rig_nodes_file

Span<const RigNodeType> DebugNodes() noexcept {
    return debug_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
