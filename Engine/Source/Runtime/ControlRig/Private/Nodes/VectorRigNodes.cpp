#include "BuiltInRigNodes.h"
#include "RigNodeOperation.h"

#include <Core/Math/MathUtility.h>

// 길이, 방향, 벡터 둘의 관계를 구하는 노드다(Docs/Design/ControlRig 10.3절).
namespace rocks::rig_nodes {

namespace vector_rig_nodes_file {

namespace {

using Type = RigValueType;

// 약 1°다(UE의 THRESH_NORMALS_ARE_ORTHOGONAL).
constexpr double DefaultAngleTolerance = 0.0175;

constexpr Type VectorTypes[] = {Type::Vec2, Type::Vec3};
constexpr Type DirectionTypes[] = {Type::Vec2, Type::Vec3, Type::Quaternion};

constexpr RigNodePin AnyPairPins[] = {AnyInputPin("A"), AnyInputPin("B"),
                                      RigOutputPin("Result", Type::Float)};

constexpr RigNodePin CrossPins[] = {RigInputPin("A", Type::Vec3), RigInputPin("B", Type::Vec3),
                                    RigOutputPin("Result", Type::Vec3)};

constexpr RigNodePin LengthPins[] = {AnyInputPin("Value"), RigOutputPin("Result", Type::Float)};

constexpr RigNodePin NormalizePins[] = {AnyInputPin("Value"), AnyResultPin};

constexpr RigNodePin SetLengthPins[] = {AnyInputPin("Value"),
                                        RigInputPin("Length", Type::Float, 1.0), AnyResultPin};

constexpr RigNodePin ClampLengthPins[] = {
    AnyInputPin("Value"),
    RigInputPin("Minimum", Type::Float),
    RigInputPin("Maximum", Type::Float, 1.0),
    AnyResultPin,
};

constexpr RigNodePin ReflectPins[] = {RigInputPin("Value", Type::Vec3),
                                      RigInputPin("Normal", Type::Vec3, Vec3d(1.0, 0.0, 0.0)),
                                      RigOutputPin("Result", Type::Vec3)};

constexpr RigNodePin AnglePins[] = {
    RigInputPin("A", Type::Vec3),
    RigInputPin("B", Type::Vec3),
    Labeled(RigOutputPin("Angle", Type::Float), "Angle (Radians)"),
};

constexpr RigNodePin RelationPins[] = {
    RigInputPin("A", Type::Vec3),
    RigInputPin("B", Type::Vec3),
    RigInputPin("Tolerance", Type::Float, DefaultAngleTolerance),
    RigOutputPin("Result", Type::Bool),
};

constexpr RigNodePin BezierPins[] = {
    RigInputPin("A", Type::Vec3),        RigInputPin("B", Type::Vec3),
    RigInputPin("C", Type::Vec3),        RigInputPin("D", Type::Vec3),
    RigInputPin("Ratio", Type::Float),   RigOutputPin("Position", Type::Vec3),
    RigOutputPin("Tangent", Type::Vec3),
};

RigNumbers NumbersOf(const Vec3d& value) noexcept {
    return RigNumbers{{value.x, value.y, value.z}, 3};
}

// 길이를 1로 한다. 거짓이면 방향이 없다. 유한하지 않은 값은 그대로 두어 쓰는 쪽이 알린다.
bool TryNormalize(RigNumbers& numbers) noexcept {
    const double length = LengthOf(numbers);
    if (length <= NearlyZeroLength) {
        return false;
    }

    for (uint32 index = 0; index < numbers.count; ++index) {
        numbers.values[index] /= length;
    }

    return true;
}

void EvaluateDot(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    WriteNumber(context, DotNumbers(ReadNumbers(inputs[0]), ReadNumbers(inputs[1])), false,
                outputs[0]);
}

void EvaluateCross(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    WriteNumbers(context, NumbersOf(Cross(inputs[0].Get<Vec3d>(), inputs[1].Get<Vec3d>())), false,
                 outputs[0]);
}

void EvaluateLength(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    WriteNumber(context, LengthOf(ReadNumbers(inputs[0])), false, outputs[0]);
}

void EvaluateLengthSquared(RigNodeContext& context, const void*, Inputs inputs,
                           Outputs outputs) noexcept {
    const RigNumbers value = ReadNumbers(inputs[0]);
    WriteNumber(context, DotNumbers(value, value), false, outputs[0]);
}

void EvaluateDistance(RigNodeContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    RigNumbers difference = ReadNumbers(inputs[0]);
    const RigNumbers other = ReadNumbers(inputs[1]);
    for (uint32 index = 0; index < difference.count; ++index) {
        difference.values[index] -= other.values[index];
    }

    WriteNumber(context, LengthOf(difference), false, outputs[0]);
}

void EvaluateNormalize(RigNodeContext& context, const void*, Inputs inputs,
                       Outputs outputs) noexcept {
    RigNumbers value = ReadNumbers(inputs[0]);
    const bool hasDirection = TryNormalize(value);
    WriteNumbers(context, value, !hasDirection, outputs[0]);
}

void WriteWithLength(RigNodeContext& context, RigNumbers value, double length,
                     const RigValueSlot& target) noexcept {
    const bool hasDirection = TryNormalize(value);
    for (uint32 index = 0; index < value.count; ++index) {
        value.values[index] *= length;
    }

    WriteNumbers(context, value, !hasDirection, target);
}

void EvaluateSetLength(RigNodeContext& context, const void*, Inputs inputs,
                       Outputs outputs) noexcept {
    WriteWithLength(context, ReadNumbers(inputs[0]), inputs[1].Get<double>(), outputs[0]);
}

// 범위 안이면 그대로다. 0벡터도 최소가 0이면 고칠 것이 없어 오류가 아니다.
void EvaluateClampLength(RigNodeContext& context, const void*, Inputs inputs,
                         Outputs outputs) noexcept {
    RigNumbers value = ReadNumbers(inputs[0]);
    const double minimum = math::MaxPropagateNaN(inputs[1].Get<double>(), 0.0);
    const double maximum = math::MaxPropagateNaN(inputs[2].Get<double>(), minimum);
    if (math::IsNaN(maximum)) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    const double length = LengthOf(value);
    if (length < minimum) {
        WriteWithLength(context, value, minimum, outputs[0]);
        return;
    }

    if (length > maximum) {
        for (uint32 index = 0; index < value.count; ++index) {
            value.values[index] *= maximum / length;
        }
    }

    WriteNumbers(context, value, false, outputs[0]);
}

void EvaluateReflect(RigNodeContext& context, const void*, Inputs inputs,
                     Outputs outputs) noexcept {
    RigNumbers value = NumbersOf(inputs[0].Get<Vec3d>());
    RigNumbers normal = NumbersOf(inputs[1].Get<Vec3d>());
    const bool hasDirection = TryNormalize(normal);
    const double depth = 2.0 * DotNumbers(value, normal);
    for (uint32 index = 0; index < value.count; ++index) {
        value.values[index] -= normal.values[index] * depth;
    }

    WriteNumbers(context, value, !hasDirection, outputs[0]);
}

// 두 방향의 sin과 cos이다. 거짓이면 어느 하나에 방향이 없거나 유한하지 않고, 오류를 알렸다.
bool TryCompare(RigNodeContext& context, Inputs inputs, double& sine, double& cosine) noexcept {
    RigNumbers a = NumbersOf(inputs[0].Get<Vec3d>());
    RigNumbers b = NumbersOf(inputs[1].Get<Vec3d>());
    if (!TryNormalize(a) || !TryNormalize(b)) {
        context.Fail(RigNodeError::InvalidValue);
        return false;
    }

    const Vec3d first(a.values[0], a.values[1], a.values[2]);
    const Vec3d second(b.values[0], b.values[1], b.values[2]);
    sine = LengthOf(NumbersOf(Cross(first, second)));
    cosine = DotNumbers(a, b);
    if (!math::IsFinite(sine) || !math::IsFinite(cosine)) {
        context.Fail(RigNodeError::NotFinite);
        return false;
    }

    return true;
}

void EvaluateAngleBetween(RigNodeContext& context, const void*, Inputs inputs,
                          Outputs outputs) noexcept {
    double sine = 0.0;
    double cosine = 0.0;
    if (TryCompare(context, inputs, sine, cosine)) {
        // cos만 쓰면 나란할 때 작은 각이 뭉개진다.
        outputs[0].Get<double>() = math::Atan2(sine, cosine);
    }
}

void EvaluateIsParallel(RigNodeContext& context, const void*, Inputs inputs,
                        Outputs outputs) noexcept {
    double sine = 0.0;
    double cosine = 0.0;
    outputs[0].Get<bool>() =
        TryCompare(context, inputs, sine, cosine) && sine <= inputs[2].Get<double>();
}

void EvaluateIsOrthogonal(RigNodeContext& context, const void*, Inputs inputs,
                          Outputs outputs) noexcept {
    double sine = 0.0;
    double cosine = 0.0;
    outputs[0].Get<bool>() =
        TryCompare(context, inputs, sine, cosine) && math::Abs(cosine) <= inputs[2].Get<double>();
}

// 접은 점들이 한 점이면 접선은 0벡터다. 쉬는 자세의 줄이 그럴 수 있어 오류로 알리지 않는다.
void EvaluateBezier(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const double ratio = inputs[4].Get<double>();
    const auto mix = [ratio](const Vec3d& from, const Vec3d& to) noexcept {
        return from + (to - from) * ratio;
    };
    const Vec3d ab = mix(inputs[0].Get<Vec3d>(), inputs[1].Get<Vec3d>());
    const Vec3d bc = mix(inputs[1].Get<Vec3d>(), inputs[2].Get<Vec3d>());
    const Vec3d cd = mix(inputs[2].Get<Vec3d>(), inputs[3].Get<Vec3d>());
    const Vec3d start = mix(ab, bc);
    const Vec3d end = mix(bc, cd);
    RigNumbers tangent = NumbersOf(end - start);
    if (!TryNormalize(tangent)) {
        tangent = RigNumbers{{}, 3};
    }

    WriteNumbers(context, NumbersOf(mix(start, end)), false, outputs[0]);
    WriteNumbers(context, tangent, false, outputs[1]);
}

constexpr StringView Category = "Math|Vector";

constexpr RigNodeType Nodes[] = {
    PureAnyNode("Rig.Math.Dot", "Dot", Category, AnyPairPins, DirectionTypes, &EvaluateDot,
                "Dot Product Scalar |", "Returns the dot product."),
    PureNode("Rig.Math.Cross", "Cross", Category, CrossPins, &EvaluateCross, "Cross Product ^",
             "Returns a vector at a right angle to both vectors."),
    PureAnyNode("Rig.Math.Length", "Length", Category, LengthPins, VectorTypes, &EvaluateLength,
                "Size Magnitude", "Returns the length of the vector."),
    PureAnyNode("Rig.Math.LengthSquared", "Length Squared", Category, LengthPins, VectorTypes,
                &EvaluateLengthSquared, "Size Squared Magnitude",
                "Returns the length of the vector multiplied by itself."),
    PureAnyNode("Rig.Math.Distance", "Distance", Category, AnyPairPins, VectorTypes,
                &EvaluateDistance, "Between Length", "Returns the distance between two points."),
    PureAnyNode("Rig.Math.Normalize", "Normalize", Category, NormalizePins, DirectionTypes,
                &EvaluateNormalize, "Unit Direction",
                "Makes the length 1. A vector without a length returns 0."),
    PureAnyNode("Rig.Math.SetLength", "Set Length", Category, SetLengthPins, VectorTypes,
                &EvaluateSetLength, "Size Resize",
                "Keeps the direction and changes the length. A vector without a length returns "
                "0."),
    PureAnyNode("Rig.Math.ClampLength", "Clamp Length", Category, ClampLengthPins, VectorTypes,
                &EvaluateClampLength, "Limit Size", "Keeps the direction and limits the length."),
    PureNode("Rig.Math.ReflectVector", "Reflect Vector", Category, ReflectPins, &EvaluateReflect,
             "Mirror Bounce", "Flips the vector across the plane that the normal faces."),
    PureNode("Rig.Math.AngleBetween", "Angle Between", Category, AnglePins, &EvaluateAngleBetween,
             "Difference", "Returns the angle between two directions, from 0 to pi radians."),
    PureNode("Rig.Math.IsParallel", "Is Parallel", Category, RelationPins, &EvaluateIsParallel,
             "Same Direction",
             "Returns true when the directions are the same or opposite. The tolerance is the sine "
             "of the allowed angle."),
    PureNode("Rig.Math.IsOrthogonal", "Is Orthogonal", Category, RelationPins,
             &EvaluateIsOrthogonal, "Perpendicular Right Angle",
             "Returns true when the directions are at a right angle. The tolerance is the sine of "
             "the allowed angle."),
    PureNode("Rig.Math.Bezier", "Bezier", Category, BezierPins, &EvaluateBezier,
             "Four Point Curve Spline",
             "Returns a point and a direction on the curve that starts at A, ends at D, and bends "
             "toward B and C."),
};

} // namespace

} // namespace vector_rig_nodes_file

Span<const RigNodeType> VectorNodes() noexcept {
    return vector_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
