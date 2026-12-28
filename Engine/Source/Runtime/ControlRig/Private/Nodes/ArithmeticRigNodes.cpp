#include "BuiltInRigNodes.h"
#include "RigNodeOperation.h"

#include <ControlRig/RigMathConstant.generated.h>
#include <ControlRig/RigMathConstant.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 사칙, 거듭제곱, 배열의 합 노드다(Docs/Design/ControlRig 10.2절).
namespace rocks::rig_nodes {

namespace arithmetic_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr double EulerNumber = 2.718281828459045235360287471352662498;

constexpr Type NumberTypes[] = {Type::Int, Type::Float, Type::Vec2, Type::Vec3};
constexpr Type ScalarTypes[] = {Type::Int, Type::Float};
constexpr Type AddTypes[] = {Type::Int,  Type::Float,   Type::Vec2,
                             Type::Vec3, Type::Rotator, Type::Color};
constexpr Type MultiplyTypes[] = {Type::Int, Type::Float, Type::Vec2, Type::Vec3, Type::Color};
constexpr Type ScaleTypes[] = {Type::Vec2, Type::Vec3, Type::Rotator, Type::Color};

constexpr RigNodePin BinaryPins[] = {AnyInputPin("A"), AnyInputPin("B"), AnyResultPin};

// B가 1에서 시작한다. 새 노드가 곧바로 0을 내거나 0으로 나누지 않는다.
constexpr RigNodePin FactorPins[] = {AnyInputPin("A"), RigAnyFactorPin("B"), AnyResultPin};

constexpr RigNodePin UnaryPins[] = {AnyInputPin("Value"), AnyResultPin};

constexpr RigNodePin PowerPins[] = {AnyInputPin("Base"), RigAnyFactorPin("Exponent"), AnyResultPin};

constexpr RigNodePin ScalePins[] = {AnyInputPin("Value"), RigInputPin("Factor", Type::Float, 1.0),
                                    AnyResultPin};

constexpr RigNodePin FloatPins[] = {RigInputPin("Value", Type::Float),
                                    RigOutputPin("Result", Type::Float)};

constexpr RigNodePin ArrayPins[] = {RigArrayPin(AnyInputPin("Values")), AnyResultPin};

constexpr RigNodePin ConstantPins[] = {RigEnumPin("Constant", RigMathConstant::Pi),
                                       RigOutputPin("Result", Type::Float)};

struct AddOperation {
    static int32 Int(bool&, int32 a, int32 b) noexcept {
        return WrapInt(static_cast<uint32>(a) + static_cast<uint32>(b));
    }

    static double Float(bool&, double a, double b) noexcept {
        return a + b;
    }
};

struct SubtractOperation {
    static int32 Int(bool&, int32 a, int32 b) noexcept {
        return WrapInt(static_cast<uint32>(a) - static_cast<uint32>(b));
    }

    static double Float(bool&, double a, double b) noexcept {
        return a - b;
    }
};

struct MultiplyOperation {
    static int32 Int(bool&, int32 a, int32 b) noexcept {
        return WrapInt(static_cast<uint32>(a) * static_cast<uint32>(b));
    }

    static double Float(bool&, double a, double b) noexcept {
        return a * b;
    }
};

struct DivideOperation {
    static int32 Int(bool& isInvalid, int32 a, int32 b) noexcept {
        if (b == 0) {
            isInvalid = true;
            return 0;
        }

        // 최솟값을 -1로 나눈 몫은 int32에 들어가지 않는다. 감으면 최솟값이다.
        return b == -1 ? WrapInt(0u - static_cast<uint32>(a)) : a / b;
    }

    static double Float(bool& isInvalid, double a, double b) noexcept {
        if (math::IsNearlyZero(b, NearlyZeroNumber)) {
            isInvalid = true;
            return 0.0;
        }

        return a / b;
    }
};

struct ModuloOperation {
    static int32 Int(bool& isInvalid, int32 a, int32 b) noexcept {
        if (b <= 0) {
            isInvalid = true;
            return 0;
        }

        return a % b;
    }

    static double Float(bool& isInvalid, double a, double b) noexcept {
        if (b <= 0.0) {
            isInvalid = true;
            return 0.0;
        }

        return math::Fmod(a, b);
    }
};

struct MinimumOperation {
    static int32 Int(bool&, int32 a, int32 b) noexcept {
        return math::Min(a, b);
    }

    static double Float(bool&, double a, double b) noexcept {
        return math::MinPropagateNaN(a, b);
    }
};

struct MaximumOperation {
    static int32 Int(bool&, int32 a, int32 b) noexcept {
        return math::Max(a, b);
    }

    static double Float(bool&, double a, double b) noexcept {
        return math::MaxPropagateNaN(a, b);
    }
};

struct NegateOperation {
    static int32 Int(bool&, int32 value) noexcept {
        return WrapInt(0u - static_cast<uint32>(value));
    }

    static double Float(bool&, double value) noexcept {
        return -value;
    }
};

struct AbsoluteOperation {
    static int32 Int(bool& isInvalid, int32 value) noexcept {
        return value < 0 ? NegateOperation::Int(isInvalid, value) : value;
    }

    static double Float(bool&, double value) noexcept {
        return math::Abs(value);
    }
};

// 0은 1이다(UE와 같다). 곱해서 방향을 고르는 데 쓰므로 0이 나오면 값이 사라진다.
struct SignOperation {
    static int32 Int(bool&, int32 value) noexcept {
        return value < 0 ? -1 : 1;
    }

    static double Float(bool&, double value) noexcept {
        if (math::IsNaN(value)) {
            return value;
        }

        return value < 0.0 ? -1.0 : 1.0;
    }
};

struct OneMinusOperation {
    static double Float(bool&, double value) noexcept {
        return 1.0 - value;
    }
};

struct PowerOperation {
    static int32 Int(bool& isInvalid, int32 base, int32 exponent) noexcept {
        if (exponent < 0) {
            isInvalid = isInvalid || base == 0;
            const bool isUnit = base == 1 || base == -1;
            return !isUnit ? 0 : (exponent % 2 == 0 ? 1 : base);
        }

        uint32 result = 1;
        uint32 square = static_cast<uint32>(base);
        for (uint32 rest = static_cast<uint32>(exponent); rest != 0; rest >>= 1) {
            if ((rest & 1u) != 0) {
                result *= square;
            }

            square *= square;
        }

        return WrapInt(result);
    }

    static double Float(bool& isInvalid, double base, double exponent) noexcept {
        const double result = platform::PlatformMath::Pow(base, exponent);
        const bool isUndefined =
            (base == 0.0 && exponent < 0.0) ||
            (math::IsNaN(result) && !math::IsNaN(base) && !math::IsNaN(exponent));
        isInvalid = isInvalid || isUndefined;
        return result;
    }
};

struct SquareRootOperation {
    static double Float(bool& isInvalid, double value) noexcept {
        if (value < 0.0) {
            isInvalid = true;
            return 0.0;
        }

        return math::Sqrt(value);
    }
};

struct ExponentialOperation {
    static double Float(bool&, double value) noexcept {
        return platform::PlatformMath::Exp(value);
    }
};

void EvaluateScale(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    RigNumbers numbers = ReadNumbers(inputs[0]);
    for (uint32 index = 0; index < numbers.count; ++index) {
        numbers.values[index] *= inputs[1].Get<double>();
    }

    WriteNumbers(context, numbers, false, outputs[0]);
}

// 배열의 길이가 0이면 결과는 기본값인 0이다.
template <bool IsAverage>
void EvaluateSum(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const RigArray& values = inputs[0].AsArray();
    if (values.Count() == 0 || !context.Spend(values.Count())) {
        return;
    }

    if (values.Type() == Type::Int) {
        // 원소가 MaxCount개여도 int64를 넘지 않는다.
        int64 sum = 0;
        for (const int32 value : values.Values<int32>()) {
            sum += value;
        }

        outputs[0].Get<int32>() = IsAverage ? static_cast<int32>(sum / values.Count())
                                            : WrapInt(static_cast<uint32>(sum));
        return;
    }

    RigNumbers sum = ReadNumbers(values.Type(), values.At(0));
    for (uint32 index = 1; index < values.Count(); ++index) {
        const RigNumbers next = ReadNumbers(values.Type(), values.At(index));
        for (uint32 component = 0; component < sum.count; ++component) {
            sum.values[component] += next.values[component];
        }
    }

    for (uint32 component = 0; IsAverage && component < sum.count; ++component) {
        sum.values[component] /= static_cast<double>(values.Count());
    }

    WriteNumbers(context, sum, false, outputs[0]);
}

void EvaluateConstant(RigNodeContext&, const void*, Inputs inputs, Outputs outputs) noexcept {
    double& result = outputs[0].Get<double>();
    switch (static_cast<RigMathConstant>(inputs[0].Get<int32>())) {
    case RigMathConstant::Pi:
        result = math::Pi<double>;
        break;
    case RigMathConstant::HalfPi:
        result = math::HalfPi<double>;
        break;
    case RigMathConstant::TwoPi:
        result = math::TwoPi<double>;
        break;
    case RigMathConstant::E:
        result = EulerNumber;
        break;
    }
}

constexpr RigNodeType Nodes[] = {
    PureAnyNode("Rig.Math.Add", "Add", "Math", BinaryPins, AddTypes, &EvaluateBinary<AddOperation>,
                "Sum Plus +",
                "Adds each component. Rotators add their angles; use Combine Rotations to turn one "
                "rotation by another."),
    PureAnyNode("Rig.Math.Subtract", "Subtract", "Math", BinaryPins, AddTypes,
                &EvaluateBinary<SubtractOperation>, "Minus Difference -",
                "Subtracts B from A in each component."),
    PureAnyNode("Rig.Math.Multiply", "Multiply", "Math", FactorPins, MultiplyTypes,
                &EvaluateBinary<MultiplyOperation>, "Product Times *",
                "Multiplies each component."),
    PureAnyNode("Rig.Math.Divide", "Divide", "Math", FactorPins, NumberTypes,
                &EvaluateBinary<DivideOperation>, "Division /",
                "Divides A by B in each component. Two whole numbers divide without a fraction. "
                "Returns 0 when B is 0."),
    PureAnyNode("Rig.Math.Modulo", "Modulo", "Math", FactorPins, NumberTypes,
                &EvaluateBinary<ModuloOperation>, "Mod Remainder %",
                "Returns the remainder of A divided by B with the sign of A. Returns 0 when B is 0 "
                "or less."),
    PureAnyNode("Rig.Math.Scale", "Scale", "Math", ScalePins, ScaleTypes, &EvaluateScale,
                "Multiply Times *", "Multiplies every component by one number."),
    PureAnyNode("Rig.Math.Minimum", "Minimum", "Math", BinaryPins, NumberTypes,
                &EvaluateBinary<MinimumOperation>, "Min Smaller",
                "Returns the smaller of each component."),
    PureAnyNode("Rig.Math.Maximum", "Maximum", "Math", BinaryPins, NumberTypes,
                &EvaluateBinary<MaximumOperation>, "Max Larger",
                "Returns the larger of each component."),
    PureAnyNode("Rig.Math.Negate", "Negate", "Math", UnaryPins, NumberTypes,
                &EvaluateUnary<NegateOperation>, "Minus Opposite -", "Reverses the sign."),
    PureAnyNode("Rig.Math.Absolute", "Absolute", "Math", UnaryPins, NumberTypes,
                &EvaluateUnary<AbsoluteOperation>, "Abs Positive", "Removes the sign."),
    PureAnyNode("Rig.Math.Sign", "Sign", "Math", UnaryPins, NumberTypes,
                &EvaluateUnary<SignOperation>, "Direction",
                "Returns -1 for negative components and 1 for the others, including 0."),
    PureNode("Rig.Math.OneMinus", "One Minus", "Math", FloatPins, &EvaluateUnary<OneMinusOperation>,
             "Invert 1-X", "Returns 1 - Value."),
    PureAnyNode("Rig.Math.Power", "Power", "Math", PowerPins, ScalarTypes,
                &EvaluateBinary<PowerOperation>, "Pow Exponent ^",
                "Raises the base to the exponent. Whole numbers with a negative exponent return "
                "0."),
    PureNode("Rig.Math.SquareRoot", "Square Root", "Math", FloatPins,
             &EvaluateUnary<SquareRootOperation>, "Sqrt",
             "Returns the square root, or 0 for a negative value."),
    PureNode("Rig.Math.Exponential", "Exponential", "Math", FloatPins,
             &EvaluateUnary<ExponentialOperation>, "Exp e^x", "Raises e to the value."),
    PureAnyNode("Rig.Math.Sum", "Sum", "Math", ArrayPins, NumberTypes, &EvaluateSum<false>,
                "Array Sum Total Add", "Adds every item of the array. An empty array returns 0."),
    PureAnyNode("Rig.Math.Average", "Average", "Math", ArrayPins, NumberTypes, &EvaluateSum<true>,
                "Array Average Mean",
                "Returns the mean of the array. An empty array returns 0. Whole numbers drop the "
                "fraction."),
    PureNode("Rig.Math.MathConstant", "Math Constant", "Math", ConstantPins, &EvaluateConstant,
             "Pi Half Pi Two Pi E", "Returns a mathematical constant."),
};

} // namespace

} // namespace arithmetic_rig_nodes_file

Span<const RigNodeType> ArithmeticNodes() noexcept {
    return arithmetic_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
