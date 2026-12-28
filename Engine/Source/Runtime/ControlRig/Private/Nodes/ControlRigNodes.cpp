#include "../RigControlTransform.h"
#include "BuiltInRigNodes.h"
#include "RigElementAccess.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"

#include <Base/NumericLimits.h>
#include <ControlRig/RigControlValueProperties.generated.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigRotationOrder.generated.h>
#include <ControlRig/RigSpace.generated.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <NodeGraph/NodePropertyReader.h>

// 컨트롤의 값, 제한, 오프셋, 모양을 다루는 노드다(Docs/Design/ControlRig 9.4절).
namespace rocks::rig_nodes {

namespace {

using Type = RigValueType;

constexpr RigNodePin ControlPin =
    RigInputPin("Control", Type::Element, {RigElementKind::Control, StringView()});
constexpr RigNodePin SpacePin = RigEnumPin("Space", RigSpace::Global);
constexpr RigNodePin MoveChildrenPin =
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children");
constexpr RigNodePin VisiblePin = RigInputPin("Visible", Type::Bool, true);
constexpr RigNodePin ColorPin =
    RigInputPin("Color", Type::Color, LinearColor(1.0f, 0.0f, 0.0f, 1.0f));

constexpr RigNodePin ReadPins[] = {ControlPin};
constexpr RigNodePin GetOffsetPins[] = {ControlPin, SpacePin,
                                        RigInputPin("Initial", Type::Bool, true),
                                        RigOutputPin("Offset", Type::Transform)};
constexpr RigNodePin SetOffsetPins[] = {
    RigExecuteInputPin(),
    ControlPin,
    RigInputPin("Offset", Type::Transform),
    SpacePin,
    MoveChildrenPin,
    RigExecuteOutputPin(),
};
constexpr RigNodePin GetShapePins[] = {
    ControlPin,
    RigOutputPin("Visible", Type::Bool),
    RigOutputPin("Color", Type::Color),
    RigOutputPin("Shape", Type::Name),
    Labeled(RigOutputPin("ShapeTransform", Type::Transform), "Shape Transform"),
};
constexpr RigNodePin SetShapePins[] = {
    RigExecuteInputPin(),
    ControlPin,
    VisiblePin,
    ColorPin,
    RigInputPin("Shape", Type::Name),
    Labeled(RigInputPin("ShapeTransform", Type::Transform), "Shape Transform"),
    RigExecuteOutputPin(),
};
constexpr RigNodePin SetColorPins[] = {RigExecuteInputPin(), ControlPin, ColorPin,
                                       RigExecuteOutputPin()};
constexpr RigNodePin SetVisibilityPins[] = {RigExecuteInputPin(), ControlPin, VisiblePin,
                                            RigExecuteOutputPin()};

Result<void> AddPins(RigNodePinList& pins, Span<const RigNodePin> added) noexcept {
    for (const RigNodePin& pin : added) {
        if (auto result = pins.Add(pin); !result) {
            return result;
        }
    }

    return Result<void>::Success();
}

// 속성이 고른 핀의 타입이다.
Result<Type> ReadPinType(nodegraph::NodePropertyReader& properties) noexcept {
    auto type = properties.ReadInteger("type", static_cast<int64>(RigControlValueType::Float));
    if (!type) {
        return Result<Type>::Failure(type.Error());
    }

    return type.Value() >= 0 && type.Value() < RigControlValueTypeCount
               ? Result<Type>::Success(
                     RigPinValueTypeOf(static_cast<RigControlValueType>(type.Value())))
               : Result<Type>::Failure(ErrorCode::InvalidArgument);
}

Result<void> DescribeGetValuePins(nodegraph::NodePropertyReader& properties,
                                  RigNodePinList& pins) noexcept {
    auto type = ReadPinType(properties);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const RigNodePin added[] = {
        RigInputPin("Initial", Type::Bool), RigOutputPin("Value", type.Value()),
        Labeled(RigEnumPin("RotationOrder", RigRotationOrder::XYZ, RigPinDirection::Output),
                "Rotation Order")};
    return AddPins(pins, Span<const RigNodePin>(added, type.Value() == Type::Rotator ? 3 : 2));
}

Result<void> DescribeSetValuePins(nodegraph::NodePropertyReader& properties,
                                  RigNodePinList& pins) noexcept {
    auto type = ReadPinType(properties);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const RigNodePin added[] = {
        RigExecuteInputPin(),
        ControlPin,
        RigInputPin("Value", type.Value()),
        RigInputPin("Weight", Type::Float, 1.0),
        RigInputPin("Initial", Type::Bool),
        MoveChildrenPin,
        RigExecuteOutputPin(),
    };
    return AddPins(pins, added);
}

Result<void> DescribeLimitPins(nodegraph::NodePropertyReader& properties,
                               RigNodePinList& pins) noexcept {
    auto type = ReadPinType(properties);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (type.Value() != Type::Transform) {
        const RigNodePin added[] = {RigOutputPin("Minimum", type.Value()),
                                    RigOutputPin("Maximum", type.Value())};
        return AddPins(pins, added);
    }

    const RigNodePin added[] = {
        Labeled(RigOutputPin("TranslationMinimum", Type::Vec3), "Translation Minimum"),
        Labeled(RigOutputPin("TranslationMaximum", Type::Vec3), "Translation Maximum"),
        Labeled(RigOutputPin("RotationMinimum", Type::Rotator), "Rotation Minimum"),
        Labeled(RigOutputPin("RotationMaximum", Type::Rotator), "Rotation Maximum"),
        Labeled(RigOutputPin("ScaleMinimum", Type::Vec3), "Scale Minimum"),
        Labeled(RigOutputPin("ScaleMaximum", Type::Vec3), "Scale Maximum"),
    };
    return AddPins(pins, added);
}

// 핀의 타입과 같은 수를 갖는 컨트롤인지다. Transform 핀은 따로 본다.
bool HoldsType(RigControlType control, Type type) noexcept {
    switch (type) {
    case Type::Bool:
        return control == RigControlType::Bool;
    case Type::Int:
        return control == RigControlType::Int;
    case Type::Float:
        return control == RigControlType::Float || control == RigControlType::ScaleFloat;
    case Type::Vec2:
        return control == RigControlType::Vec2;
    case Type::Vec3:
        return control == RigControlType::Position || control == RigControlType::Scale;
    case Type::Rotator:
        return HasRigControlAngles(control);
    case Type::Transform:
        return control == RigControlType::Transform;
    default:
        return false;
    }
}

// 컨트롤의 수 가운데 핀이 가리키는 첫 수의 번호다.
uint32 FirstNumber(RigControlType control, Type type) noexcept {
    return type == Type::Rotator ? RigControlAngleIndex(control) : 0;
}

uint32 FindControl(RigNodeContext& context, const RigValueView& control) noexcept {
    return context.FindElement(control, RigElementKind::Control);
}

// first부터의 수를 핀에 쓴다. Transform은 받지 않는다.
void WriteControlNumbers(RigNodeContext& context, const RigControlValue& value, uint32 first,
                         const RigValueSlot& target) noexcept {
    switch (target.Type()) {
    case Type::Bool:
        target.Get<bool>() = value.AsBool();
        break;
    case Type::Int:
        target.Get<int32>() = value.AsInt();
        break;
    case Type::Float:
        WriteNumber(context, value.numbers[first], false, target);
        break;
    case Type::Vec2:
        target.Get<Vec2d>() = value.AsVec2();
        break;
    case Type::Vec3:
        target.Get<Vec3d>() = value.AsVec3(first);
        break;
    case Type::Rotator:
        target.Get<Rotator<double>>() = value.AsRotator(first);
        break;
    default:
        break;
    }
}

void EvaluateGetValue(RigNodeContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    const uint32 control = FindControl(context, inputs[0]);
    if (control == RigHierarchy::NoElement) {
        return;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    const RigPoseKind pose = ReadPose(inputs[1]);
    if (outputs[0].Type() == Type::Transform) {
        WriteTransform(context, hierarchy.Transform(control, RigSpace::Local, pose), outputs[0]);
        return;
    }

    const RigControlSettings& settings = hierarchy.ControlSettings(control);
    if (!HoldsType(settings.type, outputs[0].Type())) {
        context.Fail(RigNodeError::WrongElementKind, hierarchy.Key(control));
        return;
    }

    WriteControlNumbers(context, hierarchy.ControlValue(control, pose),
                        FirstNumber(settings.type, outputs[0].Type()), outputs[0]);
    if (outputs[0].Type() == Type::Rotator) {
        outputs[1].Get<int32>() = static_cast<int32>(settings.rotationOrder);
    }
}

// 핀의 값을 컨트롤의 수에 넣는다. Transform은 받지 않는다.
void PutControlNumbers(const RigValueView& value, uint32 first, RigControlValue& target) noexcept {
    switch (value.Type()) {
    case Type::Bool:
        target = RigControlValue::FromBool(value.Get<bool>());
        break;
    case Type::Int:
        target = RigControlValue::FromInt(value.Get<int32>());
        break;
    case Type::Float:
        target.numbers[first] = value.Get<double>();
        break;
    case Type::Vec2:
        target = RigControlValue::FromVec2(value.Get<Vec2d>());
        break;
    case Type::Vec3:
        target.SetVec3(first, value.Get<Vec3d>());
        break;
    case Type::Rotator:
        target.SetRotator(first, value.Get<Rotator<double>>());
        break;
    default:
        break;
    }
}

// Control, Value, Weight, Initial, Move Children의 순서다.
void ExecuteSetValue(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    double weight = 0.0;
    if (!ReadWeight(context, inputs[2], weight)) {
        return;
    }

    const uint32 control = FindControl(context, inputs[0]);
    if (control == RigHierarchy::NoElement) {
        return;
    }

    RigHierarchy& hierarchy = context.Hierarchy();
    const RigControlSettings& settings = hierarchy.ControlSettings(control);
    const Type type = inputs[1].Type();
    if (type != Type::Transform && !HoldsType(settings.type, type)) {
        context.Fail(RigNodeError::WrongElementKind, hierarchy.Key(control));
        return;
    }

    Transform3d local;
    if (type == Type::Transform) {
        local = inputs[1].Get<Transform3d>();
        if (!NormalizeTarget(context, control, local)) {
            return;
        }
    }

    // 섞을 수 없는 값은 반이 넘으면 바꾼다.
    const bool isWhole =
        settings.type == RigControlType::Bool || settings.type == RigControlType::Int;
    if (isWhole && weight < 0.5) {
        return;
    }

    // 만들기가 끝나면 Current가 Initial로 돌아가므로 둘 다 써야 값이 남는다.
    constexpr RigPoseKind Both[] = {RigPoseKind::Initial, RigPoseKind::Current};
    const RigPoseKind chosen[] = {ReadPose(inputs[3])};
    const Span<const RigPoseKind> poses = context.Event() == RigEvent::Construction
                                              ? Span<const RigPoseKind>(Both)
                                              : Span<const RigPoseKind>(chosen);
    for (const RigPoseKind pose : poses) {
        const RigControlValue from = hierarchy.ControlValue(control, pose);
        RigControlValue to = from;
        if (type == Type::Transform) {
            to = RigControlFromTransform(settings, local,
                                         HasRigControlAngles(settings.type)
                                             ? from.AsRotator(RigControlAngleIndex(settings.type))
                                             : Rotator<double>());
        } else {
            PutControlNumbers(inputs[1], FirstNumber(settings.type, type), to);
        }

        if (!isWhole && weight < 1.0) {
            // 각도도 수마다 직선이다. 회전으로 섞으면 370°로 가는 도중에 10° 근처를 지난다.
            for (uint32 index = 0; index < RigControlValue::MaxNumbers; ++index) {
                to.numbers[index] = math::Lerp(from.numbers[index], to.numbers[index], weight);
            }
        }

        if (!hierarchy.SetControlValue(control, to, pose, ReadChildMotion(inputs[4]))) {
            context.Fail(RigNodeError::NotFinite, hierarchy.Key(control));
            return;
        }
    }
}

// 제한의 한쪽 끝이다. 켜지 않은 쪽은 타입의 끝값이다.
RigControlValue LimitEnd(const RigControlSettings& settings, bool isMaximum) noexcept {
    constexpr double Highest = NumericLimits<double>::Max();
    RigControlValue end;
    for (uint32 index = 0; index < RigControlValue::MaxNumbers; ++index) {
        const RigControlLimit& limit = settings.limits[index];
        const bool isOn = isMaximum ? limit.hasMaximum : limit.hasMinimum;
        const double unlimited = isMaximum ? Highest : -Highest;
        end.numbers[index] = !isOn ? unlimited : isMaximum ? limit.maximum : limit.minimum;
    }

    if (settings.type == RigControlType::Bool) {
        return RigControlValue::FromBool(isMaximum);
    }

    if (settings.type == RigControlType::Int) {
        // 값이 실제로 닿는 정수다.
        end.numbers[0] = isMaximum ? math::Floor(end.numbers[0]) : math::Ceil(end.numbers[0]);
    }

    return end;
}

void EvaluateGetLimits(RigNodeContext& context, const void*, Inputs inputs,
                       Outputs outputs) noexcept {
    const uint32 control = FindControl(context, inputs[0]);
    if (control == RigHierarchy::NoElement) {
        return;
    }

    const RigControlSettings& settings = context.Hierarchy().ControlSettings(control);
    const bool isTransform = outputs.Size() != 2;
    if (!HoldsType(settings.type, isTransform ? Type::Transform : outputs[0].Type())) {
        context.Fail(RigNodeError::WrongElementKind, context.Hierarchy().Key(control));
        return;
    }

    const RigControlValue minimum = LimitEnd(settings, false);
    const RigControlValue maximum = LimitEnd(settings, true);
    for (uint32 pair = 0; pair < outputs.Size() / 2; ++pair) {
        // 이동, 각도, 크기가 셋씩 이어진다.
        const uint32 first = isTransform ? pair * 3 : FirstNumber(settings.type, outputs[0].Type());
        WriteControlNumbers(context, minimum, first, outputs[pair * 2]);
        WriteControlNumbers(context, maximum, first, outputs[pair * 2 + 1]);
    }
}

void EvaluateGetOffset(RigNodeContext& context, const void*, Inputs inputs,
                       Outputs outputs) noexcept {
    const uint32 control = FindControl(context, inputs[0]);
    if (control != RigHierarchy::NoElement) {
        WriteTransform(
            context,
            context.Hierarchy().ControlOffset(control, ReadSpace(inputs[1]), ReadPose(inputs[2])),
            outputs[0]);
    }
}

void ExecuteSetOffset(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    const uint32 control = FindControl(context, inputs[0]);
    Transform3d offset = inputs[1].Get<Transform3d>();
    if (control == RigHierarchy::NoElement || !NormalizeTarget(context, control, offset)) {
        return;
    }

    constexpr RigPoseKind Poses[] = {RigPoseKind::Initial, RigPoseKind::Current};
    for (const RigPoseKind pose : Poses) {
        if (!context.Hierarchy().SetControlOffset(control, offset, ReadSpace(inputs[2]), pose,
                                                  ReadChildMotion(inputs[3]))) {
            context.Fail(RigNodeError::NotFinite, context.Hierarchy().Key(control));
        }
    }
}

void EvaluateGetShape(RigNodeContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    const uint32 control = FindControl(context, inputs[0]);
    if (control == RigHierarchy::NoElement) {
        return;
    }

    const RigControlShape& shape = context.Hierarchy().ControlSettings(control).shape;
    outputs[0].Get<bool>() = shape.isVisible;
    outputs[1].Get<LinearColor>() = LinearColor::FromSRGB(shape.color);
    outputs[2].Get<Name>() = shape.name;
    WriteTransform(context, shape.transform, outputs[3]);
}

// 모양의 색은 채널마다 1바이트다. 0에서 1 밖의 성분은 자른다. 유한하지 않으면 NotFinite를 알리고
// 거짓이다.
bool ReadShapeColor(RigNodeContext& context, uint32 control, const RigValueView& value,
                    Color& out) noexcept {
    const LinearColor& color = value.Get<LinearColor>();
    if (!math::IsFinite(color.r) || !math::IsFinite(color.g) || !math::IsFinite(color.b) ||
        !math::IsFinite(color.a)) {
        context.Fail(RigNodeError::NotFinite, context.Hierarchy().Key(control));
        return false;
    }

    out = color.ToSRGB();
    return true;
}

void ExecuteSetShape(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    const uint32 control = FindControl(context, inputs[0]);
    if (control == RigHierarchy::NoElement) {
        return;
    }

    RigControlShape shape;
    shape.isVisible = inputs[1].Get<bool>();
    shape.name = inputs[3].Get<Name>();
    shape.transform = inputs[4].Get<Transform3d>();
    if (ReadShapeColor(context, control, inputs[2], shape.color) &&
        NormalizeTarget(context, control, shape.transform)) {
        (void)context.Hierarchy().SetControlShape(control, shape);
    }
}

void ExecuteSetColor(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    const uint32 control = FindControl(context, inputs[0]);
    if (control == RigHierarchy::NoElement) {
        return;
    }

    RigControlShape shape = context.Hierarchy().ControlSettings(control).shape;
    if (ReadShapeColor(context, control, inputs[1], shape.color)) {
        (void)context.Hierarchy().SetControlShape(control, shape);
    }
}

void ExecuteSetVisibility(RigExecutionContext& context, const void*, Inputs inputs,
                          Outputs) noexcept {
    const uint32 control = FindControl(context, inputs[0]);
    if (control != RigHierarchy::NoElement) {
        RigControlShape shape = context.Hierarchy().ControlSettings(control).shape;
        shape.isVisible = inputs[1].Get<bool>();
        (void)context.Hierarchy().SetControlShape(control, shape);
    }
}

constexpr StringView Category = "Control";
constexpr RigPropertiesSchemaFn ValueProperties = &GeneratedType<RigControlValueProperties>::Schema;

constexpr RigNodeType Nodes[] = {
    WithProperties(
        PureNode("Rig.GetControlValue", "Get Control Value", Category, ReadPins, &EvaluateGetValue,
                 "Bool Float Integer Vector Rotator Transform Channel Slider",
                 "Returns the value of a control or channel. Type must match the control. "
                 "Transform reads any control. Rotator returns the angles as they were set, so "
                 "370 degrees stays 370."),
        ValueProperties, &DescribeGetValuePins),
    WithProperties(
        ExecutionNode("Rig.SetControlValue", "Set Control Value", Category,
                      Span<const RigNodePin>(), &ExecuteSetValue,
                      "Bool Float Integer Vector Rotator Transform Channel Slider",
                      "Sets the value of a control or channel. The limits of the control are "
                      "applied. Type must match the control. Transform sets any control and "
                      "ignores the parts that the control does not have. A Bool or Int value "
                      "changes when Weight is 0.5 or more."),
        ValueProperties, &DescribeSetValuePins),
    WithProperties(PureNode("Rig.GetControlLimits", "Get Control Limits", Category, ReadPins,
                            &EvaluateGetLimits, "Minimum Maximum Range Min Max",
                            "Returns the smallest and the largest value of a control. A side "
                            "without a limit returns the end of the range of the type."),
                   ValueProperties, &DescribeLimitPins),
    PureNode("Rig.GetControlOffset", "Get Control Offset", Category, GetOffsetPins,
             &EvaluateGetOffset, "Transform Zero Rest",
             "Returns where the control is when its value is zero."),
    ExecutionNode("Rig.SetControlOffset", "Set Control Offset", Category, SetOffsetPins,
                  &ExecuteSetOffset, "Transform Zero Rest Place",
                  "Sets where the control is when its value is zero. The value does not change, so "
                  "the control moves. The initial and the current offset are both set."),
    PureNode("Rig.GetControlShape", "Get Control Shape", Category, GetShapePins, &EvaluateGetShape,
             "Color Gizmo Visible Display", "Returns how the editor draws the control."),
    ExecutionNode("Rig.SetControlShape", "Set Control Shape", Category, SetShapePins,
                  &ExecuteSetShape, "Color Gizmo Visible Display",
                  "Sets how the editor draws the control. All of the inputs are applied."),
    ExecutionNode("Rig.SetControlColor", "Set Control Color", Category, SetColorPins,
                  &ExecuteSetColor, "Gizmo Shape Display",
                  "Sets the color that the editor draws the control with."),
    ExecutionNode("Rig.SetControlVisibility", "Set Control Visibility", Category, SetVisibilityPins,
                  &ExecuteSetVisibility, "Hide Show Visible Gizmo Shape Display",
                  "Shows or hides the control in the editor."),
};

} // namespace

Span<const RigNodeType> ControlNodes() noexcept {
    return Nodes;
}

} // namespace rocks::rig_nodes
