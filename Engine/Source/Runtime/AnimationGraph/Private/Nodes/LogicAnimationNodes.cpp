#include "AnimationNodeTable.h"
#include "BuiltInAnimationNodes.h"

// 비교, 논리, 고르기 노드다(Docs/Design/AnimationGraph 13.4절).
namespace rocks::animation_nodes {

namespace {

using LogicPin = AnimationPinType;

template <LogicPin Type>
constexpr AnimationNodePin ComparePins[] = {
    AnimationInputPin("A", Type),
    AnimationInputPin("B", Type),
    AnimationOutputPin("Result", LogicPin::Bool),
};

template <LogicPin Type>
constexpr AnimationNodePin SelectPins[] = {
    AnimationInputPin("Condition", LogicPin::Bool),
    AnimationInputPin("True", Type),
    AnimationInputPin("False", Type),
    AnimationOutputPin("Result", Type),
};

constexpr AnimationNodePin NotPins[] = {
    AnimationInputPin("Value", LogicPin::Bool),
    AnimationOutputPin("Result", LogicPin::Bool),
};

struct LessOperation {
    template <typename T>
    static bool Test(T a, T b) noexcept {
        return a < b;
    }
};

struct LessEqualOperation {
    template <typename T>
    static bool Test(T a, T b) noexcept {
        return a <= b;
    }
};

struct EqualOperation {
    template <typename T>
    static bool Test(T a, T b) noexcept {
        return a == b;
    }
};

struct AndOperation {
    static bool Test(bool a, bool b) noexcept {
        return a && b;
    }
};

struct OrOperation {
    static bool Test(bool a, bool b) noexcept {
        return a || b;
    }
};

// 두 입력을 읽어 비교한다. Swap이면 자리를, Negate면 결과를 뒤집는다. 정수, 실수는 값으로 비교하고
// 이름은 자리의 bit로 비교한다.
template <LogicPin Type, typename Operation, bool Swap = false, bool Negate = false>
void Compare(AnimationValueContext&, const void*, ValueInputs inputs,
             ValueOutputs outputs) noexcept {
    const AnimationValueSlot a = inputs[Swap ? 1 : 0];
    const AnimationValueSlot b = inputs[Swap ? 0 : 1];
    bool result = false;
    if constexpr (Type == LogicPin::Int) {
        result = Operation::Test(a.AsInt(), b.AsInt());
    } else if constexpr (Type == LogicPin::Float) {
        result = Operation::Test(a.AsFloat(), b.AsFloat());
    } else if constexpr (Type == LogicPin::Bool) {
        result = Operation::Test(a.AsBool(), b.AsBool());
    } else {
        static_assert(Type == LogicPin::Name);
        result = Operation::Test(a, b);
    }

    outputs[0] = AnimationValueSlot::FromBool(result != Negate);
}

void Not(AnimationValueContext&, const void*, ValueInputs inputs, ValueOutputs outputs) noexcept {
    outputs[0] = AnimationValueSlot::FromBool(!inputs[0].AsBool());
}

void Select(AnimationValueContext&, const void*, ValueInputs inputs,
            ValueOutputs outputs) noexcept {
    outputs[0] = inputs[0].AsBool() ? inputs[1] : inputs[2];
}

constexpr StringView CompareCategory = "Logic|Compare";
constexpr StringView BooleanCategory = "Logic|Boolean";
constexpr StringView SelectCategory = "Logic|Select";

constexpr AnimationNodeType LogicTable[] = {
    ValueNode("Animation.Less.Int", "Less (Integer)", CompareCategory, ComparePins<LogicPin::Int>,
              &Compare<LogicPin::Int, LessOperation>),
    ValueNode("Animation.Less.Float", "Less (Float)", CompareCategory, ComparePins<LogicPin::Float>,
              &Compare<LogicPin::Float, LessOperation>),
    ValueNode("Animation.LessEqual.Int", "Less or Equal (Integer)", CompareCategory,
              ComparePins<LogicPin::Int>, &Compare<LogicPin::Int, LessEqualOperation>),
    ValueNode("Animation.LessEqual.Float", "Less or Equal (Float)", CompareCategory,
              ComparePins<LogicPin::Float>, &Compare<LogicPin::Float, LessEqualOperation>),
    ValueNode("Animation.Greater.Int", "Greater (Integer)", CompareCategory,
              ComparePins<LogicPin::Int>, &Compare<LogicPin::Int, LessOperation, true>),
    ValueNode("Animation.Greater.Float", "Greater (Float)", CompareCategory,
              ComparePins<LogicPin::Float>, &Compare<LogicPin::Float, LessOperation, true>),
    ValueNode("Animation.GreaterEqual.Int", "Greater or Equal (Integer)", CompareCategory,
              ComparePins<LogicPin::Int>, &Compare<LogicPin::Int, LessEqualOperation, true>),
    ValueNode("Animation.GreaterEqual.Float", "Greater or Equal (Float)", CompareCategory,
              ComparePins<LogicPin::Float>, &Compare<LogicPin::Float, LessEqualOperation, true>),
    ValueNode("Animation.Equal.Bool", "Equal (Boolean)", CompareCategory,
              ComparePins<LogicPin::Bool>, &Compare<LogicPin::Bool, EqualOperation>),
    ValueNode("Animation.Equal.Int", "Equal (Integer)", CompareCategory, ComparePins<LogicPin::Int>,
              &Compare<LogicPin::Int, EqualOperation>),
    ValueNode("Animation.Equal.Float", "Equal (Float)", CompareCategory,
              ComparePins<LogicPin::Float>, &Compare<LogicPin::Float, EqualOperation>,
              "Compares exactly. Values that went through math are rarely equal."),
    ValueNode("Animation.Equal.Name", "Equal (Name)", CompareCategory, ComparePins<LogicPin::Name>,
              &Compare<LogicPin::Name, EqualOperation>, "Ignores letter case."),
    ValueNode("Animation.NotEqual.Bool", "Not Equal (Boolean)", CompareCategory,
              ComparePins<LogicPin::Bool>, &Compare<LogicPin::Bool, EqualOperation, false, true>),
    ValueNode("Animation.NotEqual.Int", "Not Equal (Integer)", CompareCategory,
              ComparePins<LogicPin::Int>, &Compare<LogicPin::Int, EqualOperation, false, true>),
    ValueNode("Animation.NotEqual.Float", "Not Equal (Float)", CompareCategory,
              ComparePins<LogicPin::Float>, &Compare<LogicPin::Float, EqualOperation, false, true>,
              "Compares exactly. Values that went through math are rarely equal."),
    ValueNode("Animation.NotEqual.Name", "Not Equal (Name)", CompareCategory,
              ComparePins<LogicPin::Name>, &Compare<LogicPin::Name, EqualOperation, false, true>,
              "Ignores letter case."),
    ValueNode("Animation.And", "And", BooleanCategory, ComparePins<LogicPin::Bool>,
              &Compare<LogicPin::Bool, AndOperation>),
    ValueNode("Animation.Or", "Or", BooleanCategory, ComparePins<LogicPin::Bool>,
              &Compare<LogicPin::Bool, OrOperation>),
    ValueNode("Animation.Not", "Not", BooleanCategory, NotPins, &Not),
    ValueNode("Animation.Select.Bool", "Select (Boolean)", SelectCategory,
              SelectPins<LogicPin::Bool>, &Select),
    ValueNode("Animation.Select.Int", "Select (Integer)", SelectCategory, SelectPins<LogicPin::Int>,
              &Select),
    ValueNode("Animation.Select.Float", "Select (Float)", SelectCategory,
              SelectPins<LogicPin::Float>, &Select),
    ValueNode("Animation.Select.Vec2", "Select (Vector2)", SelectCategory,
              SelectPins<LogicPin::Vec2>, &Select),
    ValueNode("Animation.Select.Vec3", "Select (Vector3)", SelectCategory,
              SelectPins<LogicPin::Vec3>, &Select),
    ValueNode("Animation.Select.Name", "Select (Name)", SelectCategory, SelectPins<LogicPin::Name>,
              &Select),
};

} // namespace

Span<const AnimationNodeType> LogicNodes() noexcept {
    return LogicTable;
}

} // namespace rocks::animation_nodes
