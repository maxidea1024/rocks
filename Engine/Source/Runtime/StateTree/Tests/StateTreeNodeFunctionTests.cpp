#include "StateTreeNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <StateTree/Conditions/StateTreeCompareBoolCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareBoolCondition.h>
#include <StateTree/Conditions/StateTreeCompareBoolConditionInstanceData.generated.h>
#include <StateTree/Conditions/StateTreeCompareFloatCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareFloatCondition.h>
#include <StateTree/Conditions/StateTreeCompareFloatConditionInstanceData.generated.h>
#include <StateTree/Conditions/StateTreeCompareIntCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareIntCondition.h>
#include <StateTree/Conditions/StateTreeCompareIntConditionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeAbsoluteFloatPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeAbsoluteFloatPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeAbsoluteIntPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeAbsoluteIntPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeAddFloatPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeAddFloatPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeAddIntPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeAddIntPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanAndPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanAndPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanNotOperationPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanNotOperationPropertyFunctionInstanceData.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanNotPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanNotPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanOperationPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanOperationPropertyFunctionInstanceData.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanOrPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanOrPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanXOrPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanXOrPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeBreakTransformPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeBreakTransformPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeBreakTransformPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeBreakTransformPropertyFunctionInstanceData.h>
#include <StateTree/PropertyFunctions/StateTreeDivideFloatPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeDivideFloatPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeDivideIntPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeDivideIntPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeFloatCombinationPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeFloatCombinationPropertyFunctionInstanceData.h>
#include <StateTree/PropertyFunctions/StateTreeIntCombinationPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeIntCombinationPropertyFunctionInstanceData.h>
#include <StateTree/PropertyFunctions/StateTreeInvertFloatPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeInvertFloatPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeInvertIntPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeInvertIntPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeMakeIntervalPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeMakeIntervalPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeMakeIntervalPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeMakeIntervalPropertyFunctionInstanceData.h>
#include <StateTree/PropertyFunctions/StateTreeMakeTransformPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeMakeTransformPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeMakeTransformPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeMakeTransformPropertyFunctionInstanceData.h>
#include <StateTree/PropertyFunctions/StateTreeMultiplyFloatPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeMultiplyFloatPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeMultiplyIntPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeMultiplyIntPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeSingleFloatPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeSingleFloatPropertyFunctionInstanceData.h>
#include <StateTree/PropertyFunctions/StateTreeSingleIntPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeSingleIntPropertyFunctionInstanceData.h>
#include <StateTree/PropertyFunctions/StateTreeSubtractFloatPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeSubtractFloatPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeSubtractIntPropertyFunction.generated.h>
#include <StateTree/PropertyFunctions/StateTreeSubtractIntPropertyFunction.h>

// 표준 property function의 시험이다(Docs/Design/StateTree 11.5절, SR5a): 결과를 비교 condition의
// left나 상태 매개변수로 이어 읽는다. 0으로 나누기와 넘침의 정해진 답도 본다.
namespace rocks::test {

namespace state_tree_node_function_tests_file {

namespace {

using namespace state_tree_node_test;
using state_tree_parameter_test::BagValue;
using state_tree_parameter_test::ValueName;
using Status = StateTreeRunStatus;

constexpr int32 Lowest = NumericLimits<int32>::Min();
constexpr int32 Highest = NumericLimits<int32>::Max();

// 에셋에 함수 T를 더하고 configure(instance)로 채운 뒤 그 id를 준다(실패하면 빈 id).
template <class T, class Fn>
Guid Add(ExecScene& exec, StringView name, Fn&& configure) noexcept {
    const ObjectHandle node = exec.scene.Node<T>(exec.tree, name);
    T* const function = exec.Get<T>(node);
    if (function == nullptr || !exec.scene.Add(exec.tree, &StateTree::propertyFunctions, node)) {
        return Guid{};
    }

    configure(function->instance);
    return function->id;
}

// 함수 T의 result를 비교 condition Node의 left로 잇고 right = expected와 같은지다.
template <class T, class Data, class Node, class NodeData, class Value, class Fn>
bool ResultIs(Value expected, Fn&& configure) noexcept {
    ConditionTree<Node> tree([&](Node& node) noexcept { node.instance.right = expected; });
    const Guid function = Add<T>(tree, "F", configure);
    return tree.ready && function != Guid{} &&
           Link(tree, function, FieldSegment<Data>(tree, "result"), IdOf<Node>(tree, tree.node),
                FieldSegment<NodeData>(tree, "left")) &&
           tree.Ask() == Answer::True;
}

template <class T>
bool Bools(bool left, bool right, bool expected) noexcept {
    using Data = StateTreeBooleanOperationPropertyFunctionInstanceData;
    return ResultIs<T, Data, StateTreeCompareBoolCondition,
                    StateTreeCompareBoolConditionInstanceData>(expected, [&](Data& data) noexcept {
        data.left = left;
        data.right = right;
    });
}

template <class T>
bool Ints(int32 left, int32 right, int32 expected) noexcept {
    using Data = StateTreeIntCombinationPropertyFunctionInstanceData;
    return ResultIs<T, Data, StateTreeCompareIntCondition,
                    StateTreeCompareIntConditionInstanceData>(expected, [&](Data& data) noexcept {
        data.left = left;
        data.right = right;
    });
}

template <class T>
bool OneInt(int32 input, int32 expected) noexcept {
    using Data = StateTreeSingleIntPropertyFunctionInstanceData;
    return ResultIs<T, Data, StateTreeCompareIntCondition,
                    StateTreeCompareIntConditionInstanceData>(
        expected, [&](Data& data) noexcept { data.input = input; });
}

// 결과 float가 condition의 double 입력으로 이어진다.
template <class T>
bool Floats(float left, float right, double expected) noexcept {
    using Data = StateTreeFloatCombinationPropertyFunctionInstanceData;
    return ResultIs<T, Data, StateTreeCompareFloatCondition,
                    StateTreeCompareFloatConditionInstanceData>(expected, [&](Data& data) noexcept {
        data.left = left;
        data.right = right;
    });
}

template <class T>
bool OneFloat(float input, double expected) noexcept {
    using Data = StateTreeSingleFloatPropertyFunctionInstanceData;
    return ResultIs<T, Data, StateTreeCompareFloatCondition,
                    StateTreeCompareFloatConditionInstanceData>(
        expected, [&](Data& data) noexcept { data.input = input; });
}

template <class Value>
bool Same(const Value& left, const Value& right) noexcept {
    return left == right;
}

bool Same(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

// 상태 A의 struct 매개변수 Value로 함수 결과를 받아 읽는 트리다.
template <class Value>
struct ResultTree : ExecScene {
    ResultTree() noexcept : ExecScene(1) {
        a = Root("A");
        const TypeId type = GeneratedType<Value>::Id();
        const BagMember members[] = {{"Value", PropertyBagPropertyType::Struct, type}};
        PropertyBag bag;
        ready = scene.registered && !Task(a, "AT").IsNull() &&
                MakeBag(scene.registry.Types(), scene.env.allocator, members, bag);
        StateTreeState* const state = Get<StateTreeState>(a);
        state->parameters = Move(bag);
        state->parametersId = scene.NextId();
        parameters = state->parametersId;
    }

    // 함수 function의 필드 from을 받는다.
    bool Receive(const Guid& function, StateTreeBindingSegment from) noexcept {
        return function != Guid{} &&
               state_tree_parameter_test::Link(*this, function, from, parameters, BagValue());
    }

    bool Is(const Value& expected) noexcept {
        ExecRun run(Build(), scene.env.allocator);
        if (!ready || !run.ready || run.context.Start() != Status::Running) {
            return false;
        }

        const StateTreeTemplate& templ = *run.data.Template();
        const auto* const slot = static_cast<const StateTreeCompactParameters*>(
            run.data.GetMutable(templ.States()[0].parameterDataHandle));
        if (slot == nullptr) {
            return false;
        }

        const auto value = slot->parameters.GetStruct(ValueName, GeneratedType<Value>::Id());
        return value.IsOk() && Same(*static_cast<const Value*>(value.Value()), expected);
    }

    ObjectHandle a;
    Guid parameters;
    bool ready = false;
};

} // namespace

TEST(StateTreeNodeFunction_Boolean) {
    for (const bool left : {false, true}) {
        for (const bool right : {false, true}) {
            CHECK(Bools<StateTreeBooleanAndPropertyFunction>(left, right, left && right));
            CHECK(Bools<StateTreeBooleanOrPropertyFunction>(left, right, left || right));
            CHECK(Bools<StateTreeBooleanXOrPropertyFunction>(left, right, left != right));
        }

        using Data = StateTreeBooleanNotOperationPropertyFunctionInstanceData;
        const bool answered =
            ResultIs<StateTreeBooleanNotPropertyFunction, Data, StateTreeCompareBoolCondition,
                     StateTreeCompareBoolConditionInstanceData>(
                !left, [&](Data& data) noexcept { data.input = left; });
        CHECK(answered);
    }
}

// 0으로 나누면 0이고, int32를 넘는 계산은 2의 보수로 돈다(SRD97).
TEST(StateTreeNodeFunction_Int) {
    CHECK(Ints<StateTreeAddIntPropertyFunction>(7, -9, -2));
    CHECK(Ints<StateTreeAddIntPropertyFunction>(Highest, 1, Lowest));
    CHECK(Ints<StateTreeSubtractIntPropertyFunction>(7, -9, 16));
    CHECK(Ints<StateTreeSubtractIntPropertyFunction>(Lowest, 1, Highest));
    CHECK(Ints<StateTreeMultiplyIntPropertyFunction>(-7, 9, -63));
    CHECK(Ints<StateTreeMultiplyIntPropertyFunction>(65536, 65537, 65536));
    CHECK(Ints<StateTreeDivideIntPropertyFunction>(-7, 2, -3));
    CHECK(Ints<StateTreeDivideIntPropertyFunction>(7, -1, -7));
    CHECK(Ints<StateTreeDivideIntPropertyFunction>(7, 0, 0));
    CHECK(Ints<StateTreeDivideIntPropertyFunction>(Lowest, -1, Lowest));
    CHECK(OneInt<StateTreeInvertIntPropertyFunction>(5, -5));
    CHECK(OneInt<StateTreeInvertIntPropertyFunction>(Lowest, Lowest));
    CHECK(OneInt<StateTreeAbsoluteIntPropertyFunction>(-5, 5));
    CHECK(OneInt<StateTreeAbsoluteIntPropertyFunction>(5, 5));
    CHECK(OneInt<StateTreeAbsoluteIntPropertyFunction>(Lowest, Lowest));
}

TEST(StateTreeNodeFunction_Float) {
    CHECK(Floats<StateTreeAddFloatPropertyFunction>(1.5f, -0.25f, 1.25));
    CHECK(Floats<StateTreeSubtractFloatPropertyFunction>(1.5f, -0.25f, 1.75));
    CHECK(Floats<StateTreeMultiplyFloatPropertyFunction>(1.5f, -0.25f, -0.375));
    CHECK(Floats<StateTreeDivideFloatPropertyFunction>(1.5f, -0.25f, -6.0));
    CHECK(Floats<StateTreeDivideFloatPropertyFunction>(1.5f, 0.0f, 0.0));
    CHECK(Floats<StateTreeDivideFloatPropertyFunction>(1.5f, -0.0f, 0.0));
    CHECK(OneFloat<StateTreeInvertFloatPropertyFunction>(1.5f, -1.5));
    CHECK(OneFloat<StateTreeAbsoluteFloatPropertyFunction>(-1.5f, 1.5));
    CHECK(OneFloat<StateTreeAbsoluteFloatPropertyFunction>(1.5f, 1.5));
}

// 두 끝의 순서를 바꾸지 않는다. 기본은 [0, 1]이다.
TEST(StateTreeNodeFunction_MakeInterval) {
    using Data = StateTreeMakeIntervalPropertyFunctionInstanceData;
    for (const bool defaults : {false, true}) {
        ResultTree<Interval<float>> tree;
        const Guid function =
            Add<StateTreeMakeIntervalPropertyFunction>(tree, "F", [&](Data& data) noexcept {
                if (!defaults) {
                    data.min = 9.0f;
                    data.max = -2.0f;
                }
            });
        REQUIRE(tree.ready && tree.Receive(function, FieldSegment<Data>(tree, "result")));
        CHECK(tree.Is(defaults ? Interval<float>(0.0f, 1.0f) : Interval<float>(9.0f, -2.0f)));
    }
}

// 만든 Transform을 다른 함수가 풀면 처음 값이다. scale은 1이다.
TEST(StateTreeNodeFunction_Transform) {
    using MakeData = StateTreeMakeTransformPropertyFunctionInstanceData;
    using BreakData = StateTreeBreakTransformPropertyFunctionInstanceData;
    const Vec3d translation(1.0, -2.0, 3.0);
    // z축으로 180도다.
    const Quatd rotation(0.0, 0.0, 1.0, 0.0);
    const auto make = [&](ExecScene& exec) noexcept {
        return Add<StateTreeMakeTransformPropertyFunction>(exec, "Make",
                                                           [&](MakeData& data) noexcept {
                                                               data.translation = translation;
                                                               data.rotation = rotation;
                                                           });
    };
    const auto split = [&](ExecScene& exec) noexcept {
        const Guid made = make(exec);
        const Guid broken =
            Add<StateTreeBreakTransformPropertyFunction>(exec, "Break", [](BreakData&) noexcept {});
        return made != Guid{} && broken != Guid{} &&
                       Link(exec, made, FieldSegment<MakeData>(exec, "transform"), broken,
                            FieldSegment<BreakData>(exec, "transform"))
                   ? broken
                   : Guid{};
    };
    {
        ResultTree<Transform> tree;
        REQUIRE(tree.ready && tree.Receive(make(tree), FieldSegment<MakeData>(tree, "transform")));
        Transform expected;
        expected.translation = translation;
        expected.rotation = rotation;
        CHECK(expected.scale == Vec3d(1.0, 1.0, 1.0));
        CHECK(tree.Is(expected));
    }
    {
        ResultTree<Vec3d> tree;
        REQUIRE(tree.ready &&
                tree.Receive(split(tree), FieldSegment<BreakData>(tree, "translation")));
        CHECK(tree.Is(translation));
    }

    ResultTree<Quatd> tree;
    REQUIRE(tree.ready && tree.Receive(split(tree), FieldSegment<BreakData>(tree, "rotation")));
    CHECK(tree.Is(rotation));
}

} // namespace state_tree_node_function_tests_file

} // namespace rocks::test
