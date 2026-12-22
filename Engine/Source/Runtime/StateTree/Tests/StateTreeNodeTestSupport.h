#pragma once

#include "StateTreeFunctionTestSupport.h"

#include <Base/InitializerList.h>

// 표준 노드 시험 공용 도움이다(Docs/Design/StateTree 11장, SR5a): 노드 하나를 둔 트리를 실행해 답을
// 활성 경로로 읽는다. 묶어야 하는 입력은 같은 값의 전역 매개변수에 이어 준다.
namespace rocks::state_tree_node_test {

using namespace state_tree_function_test;

enum class Answer : uint8 {
    // 노드를 만들거나 시작하지 못했다.
    Error,
    False,
    True
};

// 값 형식 Value를 담는 묶음 멤버 Value다.
template <class Value>
BagMember InputMember() noexcept {
    if constexpr (IsSameV<Value, bool>) {
        return {"Value", PropertyBagPropertyType::Bool};
    } else if constexpr (IsSameV<Value, int32>) {
        return {"Value", PropertyBagPropertyType::Int32};
    } else if constexpr (IsSameV<Value, float>) {
        return {"Value", PropertyBagPropertyType::Float32};
    } else if constexpr (IsSameV<Value, double>) {
        return {"Value", PropertyBagPropertyType::Float64};
    } else if constexpr (IsSameV<Value, Name>) {
        return {"Value", PropertyBagPropertyType::Name};
    } else {
        return {"Value", PropertyBagPropertyType::Struct, GeneratedType<Value>::Id()};
    }
}

template <class Value>
bool SetInput(PropertyBag& bag, const Value& value) noexcept {
    using state_tree_parameter_test::ValueName;
    if constexpr (IsSameV<Value, bool>) {
        return bag.SetBool(ValueName, value).IsOk();
    } else if constexpr (IsSameV<Value, int32>) {
        return bag.SetInt64(ValueName, value).IsOk();
    } else if constexpr (IsSameV<Value, float> || IsSameV<Value, double>) {
        return bag.SetFloat64(ValueName, value).IsOk();
    } else if constexpr (IsSameV<Value, Name>) {
        return bag.SetName(ValueName, value).IsOk();
    } else {
        return bag.SetStruct(ValueName, GeneratedType<Value>::Id(), &value).IsOk();
    }
}

// 노드 node의 입력 name을 value인 전역 매개변수에 잇는다.
template <class Data, class Value>
bool FeedInput(ExecScene& exec, const Guid& node, StringView name, const Value& value) noexcept {
    const BagMember members[] = {InputMember<Value>()};
    PropertyBag bag;
    if (!MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, bag) ||
        !SetInput(bag, value)) {
        return false;
    }

    StateTree* const asset = exec.Get<StateTree>(exec.tree);
    asset->parameters = Move(bag);
    asset->parametersId = exec.scene.NextId();
    return state_tree_parameter_test::Link(exec, asset->parametersId,
                                           state_tree_parameter_test::BagValue(), node,
                                           FieldSegment<Data>(exec, name));
}

// 노드의 묶어야 하는 입력에 지금 든 값을 전역 매개변수로 옮기고 잇는다. 그런 입력이 없는 노드는
// 그대로다.
template <class T>
bool FeedNodeInput(ExecScene& exec, T& node) noexcept {
    using Data = RemoveCvT<decltype(node.instance)>;
    const auto feed = [&](StringView name, auto& input) noexcept {
        const auto value = input;
        // 이어지지 않았으면 기본값이 남아 답이 틀린다.
        input = {};
        return FeedInput<Data>(exec, node.id, name, value);
    };
    if constexpr (requires { node.instance.left; }) {
        return feed("left", node.instance.left);
    } else if constexpr (requires { node.instance.source; }) {
        return feed("source", node.instance.source);
    } else if constexpr (requires { node.instance.input; }) {
        return feed("input", node.instance.input);
    } else {
        return true;
    }
}

// Root의 자식 A가 condition T를 달고 B가 뒤에 있는 트리다. configure(node)가 노드를 채운다.
template <class T>
struct ConditionTree : ExecScene {
    template <class Fn>
    explicit ConditionTree(Fn&& configure) noexcept : ExecScene(1) {
        root = Root("Root");
        a = Child(root, "A");
        b = Child(root, "B");
        node = scene.Node<T>(tree, "N");
        T* const data = Get<T>(node);
        ready = scene.registered && !Task(a, "AT").IsNull() && !Task(b, "BT").IsNull() &&
                data != nullptr && scene.AddEnterCondition(a, node);
        if (ready) {
            configure(*data);
        }
    }

    // condition의 입력을 매개변수에 잇는다. 시험이 직접 이으면 부르지 않는다.
    bool Feed() noexcept {
        ready = ready && FeedNodeInput(*this, *Get<T>(node));
        return ready;
    }

    // seed로 시작한 실행에서 condition의 답이다.
    Answer Ask(uint64 seed = StateTreeDefaultRandomSeed) noexcept {
        ExecRun run(Build(), scene.env.allocator);
        if (!ready || !run.ready) {
            return Answer::Error;
        }

        StateTreeStartParameters parameters;
        parameters.randomSeed = seed;
        if (run.context.Start(parameters) != StateTreeRunStatus::Running) {
            return Answer::Error;
        }

        return run.ActiveIs("Root.A")   ? Answer::True
               : run.ActiveIs("Root.B") ? Answer::False
                                        : Answer::Error;
    }

    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle b;
    ObjectHandle node;
    bool ready = false;
};

} // namespace rocks::state_tree_node_test
