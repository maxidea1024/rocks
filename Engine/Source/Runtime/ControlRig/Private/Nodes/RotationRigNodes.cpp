#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigSpatialMath.h"

#include <ControlRig/RigAngles.h>
#include <ControlRig/RigAxis.generated.h>
#include <ControlRig/RigRotationOrder.generated.h>
#include <Core/Math/MathUtility.h>

// 회전의 노드다(Docs/Design/ControlRig 10.5절).
namespace rocks::rig_nodes {

namespace rotation_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr Type AxisTypes[] = {Type::Quaternion, Type::Transform};

constexpr Vec3d UnitX(1.0, 0.0, 0.0);
constexpr Vec3d UnitY(0.0, 1.0, 0.0);

constexpr RigNodePin RotationResultPin = RigOutputPin("Result", Type::Quaternion);

constexpr RigNodePin CombinePins[] = {RigInputPin("First", Type::Quaternion),
                                      RigInputPin("Then", Type::Quaternion), RotationResultPin};

constexpr RigNodePin FromAxisPins[] = {
    RigInputPin("Axis", Type::Vec3, UnitX),
    Labeled(RigInputPin("Angle", Type::Float), "Angle (Radians)"),
    RotationResultPin,
};

constexpr RigNodePin ToAxisPins[] = {
    RigInputPin("Value", Type::Quaternion),
    RigOutputPin("Axis", Type::Vec3),
    Labeled(RigOutputPin("Angle", Type::Float), "Angle (Radians)"),
};

constexpr RigNodePin FromEulerPins[] = {RigInputPin("Value", Type::Rotator),
                                        RigEnumPin("Order", RigRotationOrder::XYZ),
                                        RotationResultPin};

constexpr RigNodePin ToEulerPins[] = {RigInputPin("Value", Type::Quaternion),
                                      RigEnumPin("Order", RigRotationOrder::XYZ),
                                      RigOutputPin("Result", Type::Rotator)};

constexpr RigNodePin BetweenPins[] = {RigInputPin("A", Type::Vec3, UnitX),
                                      RigInputPin("B", Type::Vec3, UnitX), RotationResultPin};

constexpr RigNodePin LookPins[] = {RigInputPin("Direction", Type::Vec3, UnitX), RotationResultPin};

constexpr RigNodePin RotatePins[] = {RigInputPin("Value", Type::Vec3),
                                     RigInputPin("Rotation", Type::Quaternion),
                                     RigOutputPin("Result", Type::Vec3)};

constexpr RigNodePin GetAxisPins[] = {AnyInputPin("Value"), RigEnumPin("Axis", RigAxis::X),
                                      RigOutputPin("Result", Type::Vec3)};

constexpr RigNodePin SwingTwistPins[] = {
    RigInputPin("Value", Type::Quaternion),
    RigInputPin("Axis", Type::Vec3, UnitX),
    RigOutputPin("Swing", Type::Quaternion),
    RigOutputPin("Twist", Type::Quaternion),
};

constexpr RigNodePin ScalePins[] = {RigInputPin("Value", Type::Quaternion),
                                    RigInputPin("Factor", Type::Float, 1.0), RotationResultPin};

constexpr RigNodePin FromAxesPins[] = {RigInputPin("X", Type::Vec3, UnitX),
                                       RigInputPin("Y", Type::Vec3, UnitY), RotationResultPin};

RigRotationOrder OrderOf(const RigValueView& value) noexcept {
    return static_cast<RigRotationOrder>(value.Get<int32>());
}

void EvaluateCombine(RigNodeContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    Quatd first;
    Quatd then;
    if (ReadRotation(context, inputs[0].Get<Quatd>(), first) &&
        ReadRotation(context, inputs[1].Get<Quatd>(), then)) {
        WriteRotation(context, then * first, outputs[0]);
    }
}

void EvaluateFromAxis(RigNodeContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    Vec3d axis = inputs[0].Get<Vec3d>();
    if (RequireDirection(context, axis)) {
        WriteRotation(context, RotationAround(axis, inputs[1].Get<double>()), outputs[0]);
    }
}

void EvaluateToAxis(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    outputs[0].Get<Vec3d>() = UnitX;
    Quatd rotation;
    if (ReadRotation(context, inputs[0].Get<Quatd>(), rotation)) {
        SplitRotation(rotation, outputs[0].Get<Vec3d>(), outputs[1].Get<double>());
    }
}

void EvaluateFromEuler(RigNodeContext& context, const void*, Inputs inputs,
                       Outputs outputs) noexcept {
    WriteRotation(context,
                  RigRotationFromAngles(inputs[0].Get<Rotator<double>>(), OrderOf(inputs[1])),
                  outputs[0]);
}

void EvaluateToEuler(RigNodeContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    Quatd rotation;
    if (ReadRotation(context, inputs[0].Get<Quatd>(), rotation)) {
        outputs[0].Get<Rotator<double>>() =
            RigAnglesFromRotation(rotation, OrderOf(inputs[1]), Rotator<double>());
    }
}

void EvaluateBetween(RigNodeContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    Vec3d from = inputs[0].Get<Vec3d>();
    Vec3d to = inputs[1].Get<Vec3d>();
    if (RequireDirection(context, from) && RequireDirection(context, to)) {
        WriteRotation(context, RotationBetweenNormals(from, to), outputs[0]);
    }
}

void EvaluateLook(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    Vec3d direction = inputs[0].Get<Vec3d>();
    if (RequireDirection(context, direction)) {
        WriteRotation(context, Rotator<double>::FromDirection(direction).ToQuaternion(),
                      outputs[0]);
    }
}

void EvaluateRotate(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    Quatd rotation;
    if (ReadRotation(context, inputs[1].Get<Quatd>(), rotation)) {
        WriteVector(context, rotation.RotateVector(inputs[0].Get<Vec3d>()), outputs[0]);
    }
}

void EvaluateUnrotate(RigNodeContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    Quatd rotation;
    if (ReadRotation(context, inputs[1].Get<Quatd>(), rotation)) {
        WriteVector(context, rotation.UnrotateVector(inputs[0].Get<Vec3d>()), outputs[0]);
    }
}

void EvaluateGetAxis(RigNodeContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    const Quatd& value = inputs[0].Type() == Type::Transform ? inputs[0].Get<Transform3d>().rotation
                                                             : inputs[0].Get<Quatd>();
    const Vec3d axis = AxisVector(static_cast<RigAxis>(inputs[1].Get<int32>()));
    Quatd rotation;
    if (ReadRotation(context, value, rotation)) {
        WriteVector(context, rotation.RotateVector(axis), outputs[0]);
    }
}

// 축을 도는 것이 Twist이고 나머지가 Swing이다. Twist를 먼저, Swing을 나중에 하면 Value다.
void EvaluateSwingTwist(RigNodeContext& context, const void*, Inputs inputs,
                        Outputs outputs) noexcept {
    Quatd value;
    Vec3d axis = inputs[1].Get<Vec3d>();
    if (!ReadRotation(context, inputs[0].Get<Quatd>(), value) || !RequireDirection(context, axis)) {
        return;
    }

    const double along = value.x * axis.x + value.y * axis.y + value.z * axis.z;
    const Quatd projected(axis.x * along, axis.y * along, axis.z * along, value.w);
    // 축과 직각으로 반 바퀴 돌면 축을 도는 몫을 정할 수 없다. 모두 Swing으로 본다.
    const bool hasTwist = projected.Length() > NearlyZeroNumber;
    const auto unit = projected.TryNormalize();
    const Quatd twist = hasTwist && unit ? unit.Value() : Quatd::Identity();
    WriteRotation(context, value * twist.Conjugate(), outputs[0]);
    WriteRotation(context, twist, outputs[1]);
}

void EvaluateScale(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    Quatd rotation;
    if (ReadRotation(context, inputs[0].Get<Quatd>(), rotation)) {
        WriteRotation(context, ScaledRotation(rotation, inputs[1].Get<double>()), outputs[0]);
    }
}

void EvaluateFromAxes(RigNodeContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    Vec3d x = inputs[0].Get<Vec3d>();
    if (!RequireDirection(context, x)) {
        return;
    }

    Vec3d y = inputs[1].Get<Vec3d>();
    const Quatd turn = RotationBetweenNormals(UnitX, x);
    if (!RequireDirection(context, y)) {
        WriteRotation(context, turn, outputs[0]);
        return;
    }

    // 나란하면 Y를 어디에 둘지 정할 수 없다.
    if (Cross(x, y).Length() <= NearlyZeroLength) {
        context.Fail(RigNodeError::InvalidValue);
        WriteRotation(context, turn, outputs[0]);
        return;
    }

    // X를 맞춘 뒤 X를 축으로 돌려 Y를 맞춘다.
    const Vec3d local = turn.UnrotateVector(y);
    const double half = math::Atan2(local.z, local.y) * 0.5;
    WriteRotation(context, turn * Quatd(math::Sin(half), 0.0, 0.0, math::Cos(half)), outputs[0]);
}

constexpr StringView Category = "Math|Rotation";

constexpr RigNodeType Nodes[] = {
    PureNode("Rig.Math.CombineRotations", "Combine Rotations", Category, CombinePins,
             &EvaluateCombine, "Multiply Quaternion Compose Add *",
             "Turns by First and then by Then. Both use the axes of the rig, so a turn in the axes "
             "of a bone comes before the rotation of the bone."),
    PureNode("Rig.Math.AxisAngleToRotation", "Axis Angle To Rotation", Category, FromAxisPins,
             &EvaluateFromAxis, "From Axis And Angle Quaternion Make",
             "Returns a turn around an axis."),
    PureNode("Rig.Math.RotationToAxisAngle", "Rotation To Axis Angle", Category, ToAxisPins,
             &EvaluateToAxis, "To Axis And Angle Quaternion Break",
             "Returns the axis and the angle of a rotation. The angle is between -pi and pi "
             "radians."),
    PureNode("Rig.Math.EulerToRotation", "Euler To Rotation", Category, FromEulerPins,
             &EvaluateFromEuler, "From Euler Rotator Quaternion Order",
             "Turns by three angles in the chosen order."),
    PureNode("Rig.Math.RotationToEuler", "Rotation To Euler", Category, ToEulerPins,
             &EvaluateToEuler, "To Euler Rotator Quaternion Order",
             "Returns the three angles that give the rotation in the chosen order."),
    PureNode("Rig.Math.RotationBetween", "Rotation Between", Category, BetweenPins,
             &EvaluateBetween, "From Two Vectors Find Between Aim",
             "Returns the shortest turn from direction A to direction B."),
    PureNode("Rig.Math.LookRotation", "Look Rotation", Category, LookPins, &EvaluateLook,
             "From X Vector Aim Direction Look At",
             "Returns a rotation whose X axis faces the direction without a roll."),
    PureNode("Rig.Math.RotateVector", "Rotate Vector", Category, RotatePins, &EvaluateRotate,
             "Quaternion Turn", "Turns the vector by the rotation."),
    PureNode("Rig.Math.UnrotateVector", "Unrotate Vector", Category, RotatePins, &EvaluateUnrotate,
             "Inverse Quaternion Turn Back", "Turns the vector back by the rotation."),
    PureAnyNode("Rig.Math.GetAxis", "Get Axis", Category, GetAxisPins, AxisTypes, &EvaluateGetAxis,
                "Forward Right Up Direction",
                "Returns the direction of one axis after the rotation."),
    PureNode("Rig.Math.SwingTwist", "Swing Twist", Category, SwingTwistPins, &EvaluateSwingTwist,
             "Decompose Split Roll",
             "Splits the rotation into the turn around the axis and the rest. Turning by Twist and "
             "then by Swing gives the rotation back."),
    PureNode("Rig.Math.ScaleRotation", "Scale Rotation", Category, ScalePins, &EvaluateScale,
             "Multiply Amount Quaternion",
             "Multiplies the angle of the rotation. 0 returns no rotation and -1 returns the "
             "opposite one."),
    PureNode("Rig.Math.AxesToRotation", "Axes To Rotation", Category, FromAxesPins,
             &EvaluateFromAxes, "From XY Matrix Make Rot From",
             "Returns a rotation whose X axis faces X and whose Y axis is as close as possible to "
             "Y."),
};

} // namespace

} // namespace rotation_rig_nodes_file

Span<const RigNodeType> RotationNodes() noexcept {
    return rotation_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
