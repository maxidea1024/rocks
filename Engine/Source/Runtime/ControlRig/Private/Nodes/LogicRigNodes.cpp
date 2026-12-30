#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigValueEquality.h"

#include <Core/Math/MathUtility.h>

// 참·거짓과 비교의 노드다(Docs/Design/ControlRig 10.4절).
namespace rocks::rig_nodes {

namespace logic_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr Type ScalarTypes[] = {Type::Int, Type::Float};
constexpr Type NearTypes[] = {Type::Float,      Type::Vec2,      Type::Vec3, Type::Rotator,
                              Type::Quaternion, Type::Transform, Type::Color};
constexpr Type EveryType[] = {Type::Bool,      Type::Int,   Type::Float,   Type::Name,
                              Type::Vec2,      Type::Vec3,  Type::Rotator, Type::Quaternion,
                              Type::Transform, Type::Color, Type::Element, Type::Enum};

constexpr RigNodePin NotPins[] = {RigInputPin("Value", Type::Bool),
                                  RigOutputPin("Result", Type::Bool)};

constexpr RigNodePin BinaryPins[] = {RigInputPin("A", Type::Bool), RigInputPin("B", Type::Bool),
                                     RigOutputPin("Result", Type::Bool)};

constexpr RigNodePin ArrayPins[] = {RigArrayPin(RigInputPin("Values", Type::Bool)),
                                    RigOutputPin("Result", Type::Bool)};

constexpr RigNodePin ComparePins[] = {AnyInputPin("A"), AnyInputPin("B"),
                                      RigOutputPin("Result", Type::Bool)};

constexpr RigNodePin NearlyEqualPins[] = {
    AnyInputPin("A"),
    AnyInputPin("B"),
    RigInputPin("Tolerance", Type::Float, 1.0e-4),
    RigOutputPin("Result", Type::Bool),
};

struct AndOperation {
    static bool Of(bool a, bool b) noexcept {
        return a && b;
    }
};

struct OrOperation {
    static bool Of(bool a, bool b) noexcept {
        return a || b;
    }
};

struct XorOperation {
    static bool Of(bool a, bool b) noexcept {
        return a != b;
    }
};

struct NandOperation {
    static bool Of(bool a, bool b) noexcept {
        return !(a && b);
    }
};

struct LessOperation {
    static bool Of(double a, double b) noexcept {
        return a < b;
    }
};

struct LessEqualOperation {
    static bool Of(double a, double b) noexcept {
        return a <= b;
    }
};

struct GreaterOperation {
    static bool Of(double a, double b) noexcept {
        return a > b;
    }
};

struct GreaterEqualOperation {
    static bool Of(double a, double b) noexcept {
        return a >= b;
    }
};

void EvaluateNot(RigNodeContext&, const void*, Inputs inputs, Outputs outputs) noexcept {
    outputs[0].Get<bool>() = !inputs[0].Get<bool>();
}

template <typename Operation>
void EvaluateLogic(RigNodeContext&, const void*, Inputs inputs, Outputs outputs) noexcept {
    outputs[0].Get<bool>() = Operation::Of(inputs[0].Get<bool>(), inputs[1].Get<bool>());
}

// Expected를 찾으면 그 값이고, 끝까지 없으면 반대다. 빈 배열에서 Any True는 거짓, All True는
// 참이다.
template <bool Expected>
void EvaluateArray(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    if (!context.Spend(inputs[0].AsArray().Count())) {
        return;
    }

    bool isFound = false;
    for (const bool value : inputs[0].Values<bool>()) {
        isFound = isFound || value == Expected;
    }

    outputs[0].Get<bool>() = isFound == Expected;
}

template <bool Expected>
void EvaluateEqual(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    outputs[0].Get<bool>() = AreRigValuesEqual(context, inputs[0].Type(), inputs[0].Data(),
                                               inputs[1].Data()) == Expected;
}

// int32는 double에 정확히 들어간다.
double ScalarOf(const RigValueView& value) noexcept {
    return value.Type() == Type::Int ? static_cast<double>(value.Get<int32>())
                                     : value.Get<double>();
}

template <typename Operation>
void EvaluateOrder(RigNodeContext&, const void*, Inputs inputs, Outputs outputs) noexcept {
    outputs[0].Get<bool>() = Operation::Of(ScalarOf(inputs[0]), ScalarOf(inputs[1]));
}

// 모든 성분의 차이가 tolerance 안이다. sign이 -1이면 right의 부호를 뒤집어 견준다.
bool AreNear(const RigNumbers& left, const RigNumbers& right, double tolerance,
             double sign = 1.0) noexcept {
    for (uint32 index = 0; index < left.count; ++index) {
        if (!math::IsNearlyEqual(left.values[index], right.values[index] * sign, tolerance)) {
            return false;
        }
    }

    return true;
}

bool AreRotationsNear(const Quatd& left, const Quatd& right, double tolerance) noexcept {
    const RigNumbers first = ReadNumbers(Type::Quaternion, &left);
    const RigNumbers second = ReadNumbers(Type::Quaternion, &right);
    return AreNear(first, second, tolerance) || AreNear(first, second, tolerance, -1.0);
}

bool AreVectorsNear(const Vec3d& left, const Vec3d& right, double tolerance) noexcept {
    return AreNear(ReadNumbers(Type::Vec3, &left), ReadNumbers(Type::Vec3, &right), tolerance);
}

// 0도와 360도는 같은 각이다.
bool AreAnglesNear(const RigNumbers& left, const RigNumbers& right, double tolerance) noexcept {
    for (uint32 index = 0; index < left.count; ++index) {
        const double turn = math::FindDeltaAngleDegrees(left.values[index], right.values[index]);
        if (!(math::Abs(turn) <= tolerance)) {
            return false;
        }
    }

    return true;
}

void EvaluateNearlyEqual(RigNodeContext&, const void*, Inputs inputs, Outputs outputs) noexcept {
    bool& result = outputs[0].Get<bool>();
    const double tolerance = math::Max(inputs[2].Get<double>(), NearlyZeroNumber);
    if (inputs[0].Type() == Type::Quaternion) {
        result = AreRotationsNear(inputs[0].Get<Quatd>(), inputs[1].Get<Quatd>(), tolerance);
        return;
    }

    if (inputs[0].Type() == Type::Transform) {
        const auto& a = inputs[0].Get<Transform3d>();
        const auto& b = inputs[1].Get<Transform3d>();
        result = AreRotationsNear(a.rotation, b.rotation, tolerance) &&
                 AreVectorsNear(a.translation, b.translation, tolerance) &&
                 AreVectorsNear(a.scale, b.scale, tolerance);
        return;
    }

    if (inputs[0].Type() == Type::Rotator) {
        result = AreAnglesNear(ReadNumbers(inputs[0]), ReadNumbers(inputs[1]), tolerance);
        return;
    }

    result = AreNear(ReadNumbers(inputs[0]), ReadNumbers(inputs[1]), tolerance);
}

constexpr StringView Logic = "Logic";
constexpr StringView Compare = "Logic|Compare";

constexpr RigNodeType Nodes[] = {
    PureNode("Rig.Logic.Not", "Not", Logic, NotPins, &EvaluateNot, "Invert Negate !",
             "Returns true when the value is false."),
    PureNode("Rig.Logic.And", "And", Logic, BinaryPins, &EvaluateLogic<AndOperation>, "Both &&",
             "Returns true when both values are true."),
    PureNode("Rig.Logic.Or", "Or", Logic, BinaryPins, &EvaluateLogic<OrOperation>, "Either ||",
             "Returns true when at least one value is true."),
    PureNode("Rig.Logic.Xor", "Xor", Logic, BinaryPins, &EvaluateLogic<XorOperation>,
             "Exclusive Or Not Equal", "Returns true when exactly one value is true."),
    PureNode("Rig.Logic.Nand", "Nand", Logic, BinaryPins, &EvaluateLogic<NandOperation>, "Not And",
             "Returns false when both values are true."),
    PureNode("Rig.Logic.AnyTrue", "Any True", Logic, ArrayPins, &EvaluateArray<true>, "Or Array",
             "Returns true when at least one item is true. An empty array returns false."),
    PureNode("Rig.Logic.AllTrue", "All True", Logic, ArrayPins, &EvaluateArray<false>, "And Array",
             "Returns true when every item is true. An empty array returns true."),
    PureAnyNode("Rig.Logic.Equal", "Equal", Compare, ComparePins, EveryType, &EvaluateEqual<true>,
                "Equals Same Is ==",
                "Returns true when the values are exactly the same. Use Nearly Equal for computed "
                "numbers."),
    PureAnyNode("Rig.Logic.NotEqual", "Not Equal", Compare, ComparePins, EveryType,
                &EvaluateEqual<false>,
                "Not Equals Different !=", "Returns true when the values are different."),
    PureAnyNode("Rig.Logic.Less", "Less", Compare, ComparePins, ScalarTypes,
                &EvaluateOrder<LessOperation>, "Smaller <", "Returns true when A is less than B."),
    PureAnyNode("Rig.Logic.LessEqual", "Less Equal", Compare, ComparePins, ScalarTypes,
                &EvaluateOrder<LessEqualOperation>,
                "Smaller <=", "Returns true when A is less than or equal to B."),
    PureAnyNode("Rig.Logic.Greater", "Greater", Compare, ComparePins, ScalarTypes,
                &EvaluateOrder<GreaterOperation>, "Larger Bigger >",
                "Returns true when A is greater than B."),
    PureAnyNode("Rig.Logic.GreaterEqual", "Greater Equal", Compare, ComparePins, ScalarTypes,
                &EvaluateOrder<GreaterEqualOperation>,
                "Larger Bigger >=", "Returns true when A is greater than or equal to B."),
    PureAnyNode("Rig.Logic.NearlyEqual", "Nearly Equal", Compare, NearlyEqualPins, NearTypes,
                &EvaluateNearlyEqual, "Is Nearly Zero Almost Close ~=",
                "Returns true when every component differs by no more than the tolerance. Leave B "
                "empty to compare with 0."),
};

} // namespace

} // namespace logic_rig_nodes_file

Span<const RigNodeType> LogicNodes() noexcept {
    return logic_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
