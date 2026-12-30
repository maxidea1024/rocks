#include "BuiltInRigNodes.h"
#include "RigNodeOperation.h"
#include "RigSpatialMath.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

// 반올림, 범위, 섞기, 수의 타입을 바꾸는 노드다(Docs/Design/ControlRig 10.2절).
namespace rocks::rig_nodes {

namespace range_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr Type NumberTypes[] = {Type::Int, Type::Float, Type::Vec2, Type::Vec3};
constexpr Type FloatTypes[] = {Type::Float, Type::Vec2, Type::Vec3};
constexpr Type LerpTypes[] = {Type::Float,      Type::Vec2,      Type::Vec3,
                              Type::Quaternion, Type::Transform, Type::Color};
constexpr Type EnumTypes[] = {Type::Enum};

constexpr RigNodePin UnaryPins[] = {AnyInputPin("Value"), AnyResultPin};

constexpr RigNodePin ClampPins[] = {AnyInputPin("Value"), AnyInputPin("Minimum"),
                                    RigAnyFactorPin("Maximum"), AnyResultPin};

constexpr RigNodePin WrapPins[] = {
    RigInputPin("Value", Type::Float),
    RigInputPin("Minimum", Type::Float),
    RigInputPin("Maximum", Type::Float, 1.0),
    RigOutputPin("Result", Type::Float),
};

constexpr RigNodePin RemapPins[] = {
    AnyInputPin("Value"),
    Labeled(AnyInputPin("SourceMinimum"), "Source Minimum"),
    Labeled(RigAnyFactorPin("SourceMaximum"), "Source Maximum"),
    Labeled(AnyInputPin("TargetMinimum"), "Target Minimum"),
    Labeled(RigAnyFactorPin("TargetMaximum"), "Target Maximum"),
    RigInputPin("Clamp", Type::Bool),
    AnyResultPin,
};

constexpr RigNodePin LerpPins[] = {AnyInputPin("A"), RigAnyFactorPin("B"),
                                   RigInputPin("Ratio", Type::Float), AnyResultPin};

constexpr RigNodePin FloatToIntPins[] = {RigInputPin("Value", Type::Float),
                                         RigOutputPin("Result", Type::Int)};

constexpr RigNodePin IntToFloatPins[] = {RigInputPin("Value", Type::Int),
                                         RigOutputPin("Result", Type::Float)};

constexpr RigNodePin EnumToIntPins[] = {AnyInputPin("Value"), RigOutputPin("Result", Type::Int)};

struct FloorOperation {
    static double Float(bool&, double value) noexcept {
        return math::Floor(value);
    }
};

struct CeilingOperation {
    static double Float(bool&, double value) noexcept {
        return math::Ceil(value);
    }
};

// 절반은 위로 올린다. 0.5를 먼저 더하면 큰 수에서 한 칸 밀리므로 내린 뒤에 남은 것을 본다.
struct RoundOperation {
    static double Float(bool&, double value) noexcept {
        const double floor = math::Floor(value);
        return value - floor >= 0.5 ? floor + 1.0 : floor;
    }
};

struct TruncateOperation {
    static double Float(bool&, double value) noexcept {
        return math::Trunc(value);
    }
};

// int32 밖이면 가까운 끝값이다.
template <typename Operation>
void EvaluateToInt(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    bool isInvalid = false;
    const double value = Operation::Float(isInvalid, inputs[0].Get<double>());
    if (!math::IsFinite(value)) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    constexpr double Lowest = NumericLimits<int32>::Min();
    constexpr double Highest = NumericLimits<int32>::Max();
    outputs[0].Get<int32>() = static_cast<int32>(math::Clamp(value, Lowest, Highest));
}

void EvaluateIntToFloat(RigNodeContext&, const void*, Inputs inputs, Outputs outputs) noexcept {
    outputs[0].Get<double>() = static_cast<double>(inputs[0].Get<int32>());
}

void EvaluateEnumToInt(RigNodeContext&, const void*, Inputs inputs, Outputs outputs) noexcept {
    outputs[0].Get<int32>() = inputs[0].Get<int32>();
}

// 최소가 최대보다 크면 최소다. 한도가 NaN이면 NaN이다.
template <typename T>
T ClampToMinimum(T value, T minimum, T maximum) noexcept {
    if constexpr (IsSameV<T, double>) {
        if (math::IsNaN(maximum)) {
            return maximum;
        }
    }

    return minimum < maximum ? math::Clamp(value, minimum, maximum) : minimum;
}

void EvaluateClamp(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    if (inputs[0].Type() == Type::Int) {
        outputs[0].Get<int32>() =
            ClampToMinimum(inputs[0].Get<int32>(), inputs[1].Get<int32>(), inputs[2].Get<int32>());
        return;
    }

    RigNumbers numbers = ReadNumbers(inputs[0]);
    const RigNumbers minimum = ReadNumbers(inputs[1]);
    const RigNumbers maximum = ReadNumbers(inputs[2]);
    for (uint32 index = 0; index < numbers.count; ++index) {
        numbers.values[index] =
            ClampToMinimum(numbers.values[index], minimum.values[index], maximum.values[index]);
    }

    WriteNumbers(context, numbers, false, outputs[0]);
}

// 범위의 양 끝은 그대로 둔다(UE FMath::Wrap과 같다).
void EvaluateWrap(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const double value = inputs[0].Get<double>();
    const double minimum = inputs[1].Get<double>();
    const double maximum = inputs[2].Get<double>();
    const double width = maximum - minimum;
    double result = value;
    if (math::IsNaN(width)) {
        result = width;
    } else if (width <= 0.0) {
        result = minimum;
    } else if (value < minimum) {
        const double rest = math::Fmod(minimum - value, width);
        result = rest != 0.0 ? maximum - rest : minimum;
    } else if (value > maximum) {
        const double rest = math::Fmod(value - maximum, width);
        result = rest != 0.0 ? minimum + rest : maximum;
    }

    WriteNumber(context, result, false, outputs[0]);
    if (width < 0.0) {
        context.Fail(RigNodeError::InvalidValue);
    }
}

void EvaluateRemap(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    RigNumbers numbers = ReadNumbers(inputs[0]);
    const RigNumbers sourceMinimum = ReadNumbers(inputs[1]);
    const RigNumbers sourceMaximum = ReadNumbers(inputs[2]);
    const RigNumbers targetMinimum = ReadNumbers(inputs[3]);
    const RigNumbers targetMaximum = ReadNumbers(inputs[4]);
    const bool isClamped = inputs[5].Get<bool>();
    bool isEmptyRange = false;
    for (uint32 index = 0; index < numbers.count; ++index) {
        const double width = sourceMaximum.values[index] - sourceMinimum.values[index];
        double ratio = 0.0;
        if (math::IsNearlyZero(width, NearlyZeroNumber)) {
            isEmptyRange = true;
        } else {
            ratio = (numbers.values[index] - sourceMinimum.values[index]) / width;
            ratio = isClamped ? math::Clamp(ratio, 0.0, 1.0) : ratio;
        }

        numbers.values[index] =
            math::Lerp(targetMinimum.values[index], targetMaximum.values[index], ratio);
    }

    WriteNumbers(context, numbers, false, outputs[0]);
    if (isEmptyRange) {
        context.Fail(RigNodeError::InvalidValue);
    }
}

void EvaluateLerp(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    const double ratio = inputs[2].Get<double>();
    if (inputs[0].Type() == Type::Quaternion) {
        Quatd from;
        Quatd to;
        if (ReadRotation(context, inputs[0].Get<Quatd>(), from) &&
            ReadRotation(context, inputs[1].Get<Quatd>(), to)) {
            WriteRotation(context, MixedRotation(from, to, ratio), outputs[0]);
        }

        return;
    }

    if (inputs[0].Type() == Type::Transform) {
        Transform3d from;
        Transform3d to;
        if (!ReadTransform(context, inputs[0].Get<Transform3d>(), from) ||
            !ReadTransform(context, inputs[1].Get<Transform3d>(), to)) {
            return;
        }

        const auto mix = [ratio](const Vec3d& start, const Vec3d& end) noexcept {
            return Vec3d(math::Lerp(start.x, end.x, ratio), math::Lerp(start.y, end.y, ratio),
                         math::Lerp(start.z, end.z, ratio));
        };
        WriteTransform(context,
                       Transform3d(MixedRotation(from.rotation, to.rotation, ratio),
                                   mix(from.translation, to.translation),
                                   mix(from.scale, to.scale)),
                       outputs[0]);
        return;
    }

    RigNumbers numbers = ReadNumbers(inputs[0]);
    const RigNumbers target = ReadNumbers(inputs[1]);
    for (uint32 index = 0; index < numbers.count; ++index) {
        numbers.values[index] = math::Lerp(numbers.values[index], target.values[index], ratio);
    }

    WriteNumbers(context, numbers, false, outputs[0]);
}

constexpr RigNodeType Nodes[] = {
    PureAnyNode("Rig.Math.Floor", "Floor", "Math", UnaryPins, FloatTypes,
                &EvaluateUnary<FloorOperation>, "Round Down",
                "Rounds each component down to a whole number."),
    PureAnyNode("Rig.Math.Ceiling", "Ceiling", "Math", UnaryPins, FloatTypes,
                &EvaluateUnary<CeilingOperation>, "Ceil Round Up",
                "Rounds each component up to a whole number."),
    PureAnyNode("Rig.Math.Round", "Round", "Math", UnaryPins, FloatTypes,
                &EvaluateUnary<RoundOperation>, "Nearest",
                "Rounds each component to the nearest whole number. Halves round up."),
    PureNode("Rig.Math.FloorToInt", "Floor To Int", "Math", FloatToIntPins,
             &EvaluateToInt<FloorOperation>, "To Int Cast Convert Round Down",
             "Rounds down to an Int."),
    PureNode("Rig.Math.CeilingToInt", "Ceiling To Int", "Math", FloatToIntPins,
             &EvaluateToInt<CeilingOperation>, "Ceil To Int Cast Convert Round Up",
             "Rounds up to an Int."),
    PureNode("Rig.Math.RoundToInt", "Round To Int", "Math", FloatToIntPins,
             &EvaluateToInt<RoundOperation>, "To Int Cast Convert Nearest",
             "Rounds to the nearest Int. Halves round up."),
    PureNode("Rig.Math.TruncateToInt", "Truncate To Int", "Math", FloatToIntPins,
             &EvaluateToInt<TruncateOperation>, "To Int Cast Convert",
             "Drops the fraction and returns an Int."),
    PureNode("Rig.Math.ToFloat", "To Float", "Math", IntToFloatPins, &EvaluateIntToFloat,
             "Int To Float Cast Convert",
             "Converts an Int. Use it to make a node compute with fractions."),
    PureAnyNode("Rig.Math.EnumToInt", "Enum To Int", "Math", EnumToIntPins, EnumTypes,
                &EvaluateEnumToInt, "Cast Convert", "Returns the number of an enum value."),
    PureAnyNode("Rig.Math.Clamp", "Clamp", "Math", ClampPins, NumberTypes, &EvaluateClamp,
                "Limit Range Saturate",
                "Keeps each component between the minimum and the maximum."),
    PureNode("Rig.Math.Wrap", "Wrap", "Math", WrapPins, &EvaluateWrap, "Repeat Loop Range",
             "Repeats the range so that the result stays inside it."),
    PureAnyNode("Rig.Math.Remap", "Remap", "Math", RemapPins, FloatTypes, &EvaluateRemap,
                "Map Range",
                "Moves each component from the source range to the target range. Turn on Clamp to "
                "stay inside the target range."),
    PureAnyNode("Rig.Math.Lerp", "Lerp", "Math", LerpPins, LerpTypes, &EvaluateLerp,
                "Interpolate Blend Mix Slerp",
                "Blends from A to B. Ratio 0 returns A and 1 returns B. Rotations take the shorter "
                "way."),
};

} // namespace

} // namespace range_rig_nodes_file

Span<const RigNodeType> RangeNodes() noexcept {
    return range_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
