#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"

#include <Core/Math/Color.h>
#include <Core/Math/Rotator.h>

// 성분을 값으로 묶고 값을 성분으로 나누는 노드다(Docs/Design/ControlRig 10.4절).
namespace rocks::rig_nodes {

namespace make_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin MakeVector2DPins[] = {RigInputPin("X", Type::Float),
                                           RigInputPin("Y", Type::Float),
                                           RigOutputPin("Result", Type::Vec2)};

constexpr RigNodePin MakeVectorPins[] = {
    RigInputPin("X", Type::Float),
    RigInputPin("Y", Type::Float),
    RigInputPin("Z", Type::Float),
    RigOutputPin("Result", Type::Vec3),
};

constexpr RigNodePin MakeRotatorPins[] = {
    RigInputPin("Pitch", Type::Float),
    RigInputPin("Yaw", Type::Float),
    RigInputPin("Roll", Type::Float),
    RigOutputPin("Result", Type::Rotator),
};

constexpr RigNodePin MakeColorPins[] = {
    RigInputPin("R", Type::Float),       RigInputPin("G", Type::Float),
    RigInputPin("B", Type::Float),       RigInputPin("A", Type::Float, 1.0),
    RigOutputPin("Result", Type::Color),
};

constexpr RigNodePin MakeTransformPins[] = {
    RigInputPin("Translation", Type::Vec3),
    RigInputPin("Rotation", Type::Quaternion),
    RigInputPin("Scale", Type::Vec3, Vec3d(1.0, 1.0, 1.0)),
    RigOutputPin("Result", Type::Transform),
};

constexpr RigNodePin BreakVector2DPins[] = {RigInputPin("Value", Type::Vec2),
                                            RigOutputPin("X", Type::Float),
                                            RigOutputPin("Y", Type::Float)};

constexpr RigNodePin BreakVectorPins[] = {
    RigInputPin("Value", Type::Vec3),
    RigOutputPin("X", Type::Float),
    RigOutputPin("Y", Type::Float),
    RigOutputPin("Z", Type::Float),
};

constexpr RigNodePin BreakRotatorPins[] = {
    RigInputPin("Value", Type::Rotator),
    RigOutputPin("Pitch", Type::Float),
    RigOutputPin("Yaw", Type::Float),
    RigOutputPin("Roll", Type::Float),
};

constexpr RigNodePin BreakColorPins[] = {
    RigInputPin("Value", Type::Color), RigOutputPin("R", Type::Float),
    RigOutputPin("G", Type::Float),    RigOutputPin("B", Type::Float),
    RigOutputPin("A", Type::Float),
};

constexpr RigNodePin BreakTransformPins[] = {
    RigInputPin("Value", Type::Transform),
    RigOutputPin("Translation", Type::Vec3),
    RigOutputPin("Rotation", Type::Quaternion),
    RigOutputPin("Scale", Type::Vec3),
};

void EvaluateMake(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    RigNumbers numbers;
    numbers.count = static_cast<uint32>(inputs.Size());
    for (uint32 index = 0; index < numbers.count; ++index) {
        numbers.values[index] = inputs[index].Get<double>();
    }

    WriteNumbers(context, numbers, false, outputs[0]);
}

void EvaluateMakeTransform(RigNodeContext& context, const void*, Inputs inputs,
                           Outputs outputs) noexcept {
    WriteTransform(
        context,
        Transform3d(inputs[1].Get<Quatd>(), inputs[0].Get<Vec3d>(), inputs[2].Get<Vec3d>()),
        outputs[0]);
}

void EvaluateBreak(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const RigNumbers numbers = ReadNumbers(inputs[0]);
    for (uint32 index = 0; index < numbers.count; ++index) {
        WriteNumber(context, numbers.values[index], false, outputs[index]);
    }
}

void EvaluateBreakTransform(RigNodeContext& context, const void*, Inputs inputs,
                            Outputs outputs) noexcept {
    const auto& value = inputs[0].Get<Transform3d>();
    WriteNumbers(context, ReadNumbers(Type::Vec3, &value.translation), false, outputs[0]);
    WriteNumbers(context, ReadNumbers(Type::Quaternion, &value.rotation), false, outputs[1]);
    WriteNumbers(context, ReadNumbers(Type::Vec3, &value.scale), false, outputs[2]);
}

constexpr StringView Category = "Math|Make";

constexpr RigNodeType Nodes[] = {
    PureNode("Rig.Math.MakeVector2D", "Make Vector 2D", Category, MakeVector2DPins, &EvaluateMake,
             "Vector2 Vec2 From Float", "Joins two numbers."),
    PureNode("Rig.Math.MakeVector", "Make Vector", Category, MakeVectorPins, &EvaluateMake,
             "Vector3 Vec3 From Float", "Joins three numbers."),
    PureNode("Rig.Math.MakeRotator", "Make Rotator", Category, MakeRotatorPins, &EvaluateMake,
             "Euler Angles Degrees From Float", "Joins three angles in degrees."),
    PureNode("Rig.Math.MakeColor", "Make Color", Category, MakeColorPins, &EvaluateMake,
             "RGBA Linear From Float", "Joins the channels of a linear color."),
    PureNode("Rig.Math.MakeTransform", "Make Transform", Category, MakeTransformPins,
             &EvaluateMakeTransform, "SRT Position Rotation Scale",
             "Joins a translation, a rotation, and a scale."),
    PureNode("Rig.Math.BreakVector2D", "Break Vector 2D", Category, BreakVector2DPins,
             &EvaluateBreak, "Vector2 Vec2 Split Component",
             "Splits a vector into its components."),
    PureNode("Rig.Math.BreakVector", "Break Vector", Category, BreakVectorPins, &EvaluateBreak,
             "Vector3 Vec3 Split Component", "Splits a vector into its components."),
    PureNode("Rig.Math.BreakRotator", "Break Rotator", Category, BreakRotatorPins, &EvaluateBreak,
             "Euler Angles Degrees Split Component",
             "Splits a rotator into its angles in degrees."),
    PureNode("Rig.Math.BreakColor", "Break Color", Category, BreakColorPins, &EvaluateBreak,
             "RGBA Linear Split Channel", "Splits a linear color into its channels."),
    PureNode("Rig.Math.BreakTransform", "Break Transform", Category, BreakTransformPins,
             &EvaluateBreakTransform, "SRT Split Position Rotation Scale",
             "Splits a transform into its translation, rotation, and scale."),
};

} // namespace

} // namespace make_rig_nodes_file

Span<const RigNodeType> MakeNodes() noexcept {
    return make_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
