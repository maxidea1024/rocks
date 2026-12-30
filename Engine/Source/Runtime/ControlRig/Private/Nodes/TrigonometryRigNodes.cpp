#include "BuiltInRigNodes.h"
#include "RigNodeOperation.h"

#include <Core/Math/MathUtility.h>

// 삼각 함수와 각도의 노드다(Docs/Design/ControlRig 10.3절). 각도는 라디안이다.
namespace rocks::rig_nodes {

namespace trigonometry_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr Type AngleTypes[] = {Type::Float, Type::Vec3};

constexpr RigNodePin AnglePins[] = {
    Labeled(RigInputPin("Angle", Type::Float), "Angle (Radians)"),
    RigOutputPin("Result", Type::Float),
};

constexpr RigNodePin InversePins[] = {
    RigInputPin("Value", Type::Float),
    Labeled(RigOutputPin("Angle", Type::Float), "Angle (Radians)"),
};

constexpr RigNodePin ArcTangent2Pins[] = {
    RigInputPin("Y", Type::Float),
    RigInputPin("X", Type::Float),
    Labeled(RigOutputPin("Angle", Type::Float), "Angle (Radians)"),
};

constexpr RigNodePin ToDegreesPins[] = {
    AnyInputPin("Radians"),
    RigAnyPin("Degrees", RigPinDirection::Output),
};

constexpr RigNodePin ToRadiansPins[] = {
    AnyInputPin("Degrees"),
    RigAnyPin("Radians", RigPinDirection::Output),
};

constexpr RigNodePin TrianglePins[] = {
    RigInputPin("A", Type::Float),
    RigInputPin("B", Type::Float),
    RigInputPin("C", Type::Float),
    Labeled(RigOutputPin("Alpha", Type::Float), "Alpha (Radians)"),
    Labeled(RigOutputPin("Beta", Type::Float), "Beta (Radians)"),
    Labeled(RigOutputPin("Gamma", Type::Float), "Gamma (Radians)"),
    RigOutputPin("Valid", Type::Bool),
};

struct SineOperation {
    static double Float(bool&, double value) noexcept {
        return math::Sin(value);
    }
};

struct CosineOperation {
    static double Float(bool&, double value) noexcept {
        return math::Cos(value);
    }
};

struct TangentOperation {
    static double Float(bool&, double value) noexcept {
        return math::Tan(value);
    }
};

struct ArcSineOperation {
    static double Float(bool& isInvalid, double value) noexcept {
        if (math::Abs(value) > 1.0) {
            isInvalid = true;
            return 0.0;
        }

        return math::Asin(value);
    }
};

struct ArcCosineOperation {
    static double Float(bool& isInvalid, double value) noexcept {
        if (math::Abs(value) > 1.0) {
            isInvalid = true;
            return 0.0;
        }

        return math::Acos(value);
    }
};

struct ArcTangentOperation {
    static double Float(bool&, double value) noexcept {
        return math::Atan(value);
    }
};

struct ArcTangent2Operation {
    static double Float(bool&, double y, double x) noexcept {
        return math::Atan2(y, x);
    }
};

struct ToDegreesOperation {
    static double Float(bool&, double value) noexcept {
        return math::RadiansToDegrees(value);
    }
};

struct ToRadiansOperation {
    static double Float(bool&, double value) noexcept {
        return math::DegreesToRadians(value);
    }
};

// 두 변 사이의 각이다. 반올림으로 범위를 조금 벗어난 cos은 자른다.
double AngleBetweenSides(double first, double second, double opposite) noexcept {
    const double cosine =
        (first * first + second * second - opposite * opposite) / (2.0 * first * second);
    return math::Acos(math::Clamp(cosine, -1.0, 1.0));
}

void EvaluateTriangle(RigNodeContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    double a = inputs[0].Get<double>();
    double b = inputs[1].Get<double>();
    double c = inputs[2].Get<double>();
    if (!math::IsFinite(a) || !math::IsFinite(b) || !math::IsFinite(c)) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    // 각은 변의 비율에만 달렸다. 가장 긴 변을 1로 하면 제곱과 합이 넘치지 않는다.
    const double longest = math::Max(math::Max(a, b), c);
    if (a <= 0.0 || b <= 0.0 || c <= 0.0) {
        return;
    }

    a /= longest;
    b /= longest;
    c /= longest;
    if (a <= 0.0 || b <= 0.0 || c <= 0.0 || a + b < c || a + c < b || b + c < a) {
        return;
    }

    const double gamma = AngleBetweenSides(a, b, c);
    const double beta = AngleBetweenSides(a, c, b);
    outputs[0].Get<double>() = math::Pi<double> - gamma - beta;
    outputs[1].Get<double>() = beta;
    outputs[2].Get<double>() = gamma;
    outputs[3].Get<bool>() = true;
}

constexpr StringView Category = "Math|Trigonometry";

constexpr RigNodeType Nodes[] = {
    PureNode("Rig.Math.Sine", "Sine", Category, AnglePins, &EvaluateUnary<SineOperation>, "Sin",
             "Returns the sine of an angle in radians."),
    PureNode("Rig.Math.Cosine", "Cosine", Category, AnglePins, &EvaluateUnary<CosineOperation>,
             "Cos", "Returns the cosine of an angle in radians."),
    PureNode("Rig.Math.Tangent", "Tangent", Category, AnglePins, &EvaluateUnary<TangentOperation>,
             "Tan", "Returns the tangent of an angle in radians."),
    PureNode("Rig.Math.ArcSine", "Arc Sine", Category, InversePins,
             &EvaluateUnary<ArcSineOperation>, "Asin",
             "Returns the angle whose sine is the value. Returns 0 outside -1 to 1."),
    PureNode("Rig.Math.ArcCosine", "Arc Cosine", Category, InversePins,
             &EvaluateUnary<ArcCosineOperation>, "Acos",
             "Returns the angle whose cosine is the value. Returns 0 outside -1 to 1."),
    PureNode("Rig.Math.ArcTangent", "Arc Tangent", Category, InversePins,
             &EvaluateUnary<ArcTangentOperation>, "Atan",
             "Returns the angle whose tangent is the value."),
    PureNode("Rig.Math.ArcTangent2", "Arc Tangent 2", Category, ArcTangent2Pins,
             &EvaluateBinary<ArcTangent2Operation>, "Atan2",
             "Returns the angle from the X axis to the point (X, Y)."),
    PureAnyNode("Rig.Math.ToDegrees", "To Degrees", Category, ToDegreesPins, AngleTypes,
                &EvaluateUnary<ToDegreesOperation>, "Radians Convert Angle",
                "Converts radians to degrees."),
    PureAnyNode("Rig.Math.ToRadians", "To Radians", Category, ToRadiansPins, AngleTypes,
                &EvaluateUnary<ToRadiansOperation>, "Degrees Convert Angle",
                "Converts degrees to radians."),
    PureNode("Rig.Math.LawOfCosines", "Law Of Cosines", Category, TrianglePins, &EvaluateTriangle,
             "Triangle Two Bone",
             "Returns the angles of a triangle from the lengths of its sides. Each angle faces the "
             "side with the same letter. Valid is false when the sides do not form a triangle."),
};

} // namespace

} // namespace trigonometry_rig_nodes_file

Span<const RigNodeType> TrigonometryNodes() noexcept {
    return trigonometry_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
