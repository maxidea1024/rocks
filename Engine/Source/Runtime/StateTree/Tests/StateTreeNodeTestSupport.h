#pragma once

#include "StateTreeFunctionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Object/ObjectRefs.h>
#include <StateTree/Considerations/StateTreeConstantConsideration.generated.h>
#include <StateTree/Considerations/StateTreeConstantConsideration.h>
#include <StateTree/Execution/StateTreeObjectAccess.h>
#include <StateTree/StateTreeAnyEnum.generated.h>
#include <StateTree/StateTreeAnyEnum.h>
#include <StateTreeTestFixtures/TestContextObject.generated.h>
#include <StateTreeTestFixtures/TestContextObject.h>
#include <Tags/Tag.generated.h>
#include <Tags/Tag.h>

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
    } else if constexpr (IsSameV<Value, WeakObjectRef<Object>>) {
        return {"Value", PropertyBagPropertyType::Object,
                GeneratedType<state_tree_fixture::TestContextObject>::Id()};
    } else {
        return {"Value", PropertyBagPropertyType::Struct, GeneratedType<Value>::Id()};
    }
}

template <class Value>
bool SetInput(Allocator& allocator, PropertyBag& bag, const Value& value) noexcept {
    using state_tree_parameter_test::ValueName;
    if constexpr (IsSameV<Value, bool>) {
        return bag.SetBool(ValueName, value).IsOk();
    } else if constexpr (IsSameV<Value, int32>) {
        return bag.SetInt64(ValueName, value).IsOk();
    } else if constexpr (IsSameV<Value, float> || IsSameV<Value, double>) {
        return bag.SetFloat64(ValueName, value).IsOk();
    } else if constexpr (IsSameV<Value, Name>) {
        return bag.SetName(ValueName, value).IsOk();
    } else if constexpr (IsSameV<Value, WeakObjectRef<Object>>) {
        FieldValue stored(allocator);
        stored.kind = ValueKind::WeakObjectReference;
        stored.reference = value.Handle();
        return bag.SetValue(ValueName, stored).IsOk();
    } else {
        return bag.SetStruct(ValueName, GeneratedType<Value>::Id(), &value).IsOk();
    }
}

// 노드 node의 입력 name을 묶음 bag의 멤버 Value에 잇는다. bag은 전역 매개변수가 된다.
template <class Data>
bool FeedBag(ExecScene& exec, const Guid& node, StringView name, PropertyBag&& bag) noexcept {
    StateTree* const asset = exec.Get<StateTree>(exec.tree);
    asset->parameters = Move(bag);
    asset->parametersId = exec.scene.NextId();
    return state_tree_parameter_test::Link(exec, asset->parametersId,
                                           state_tree_parameter_test::BagValue(), node,
                                           FieldSegment<Data>(exec, name));
}

// 노드 node의 입력 name을 value인 전역 매개변수에 잇는다.
template <class Data, class Value>
bool FeedInput(ExecScene& exec, const Guid& node, StringView name, const Value& value) noexcept {
    const BagMember members[] = {InputMember<Value>()};
    PropertyBag bag;
    if (!MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, bag) ||
        !SetInput(exec.scene.env.allocator, bag, value)) {
        return false;
    }

    return FeedBag<Data>(exec, node, name, Move(bag));
}

// 옮긴 입력을 비운다. 이어지지 않았으면 빈 값이 남아 답이 틀린다.
template <class Value>
void ClearInput(Value& input) noexcept {
    if constexpr (IsSameV<Value, StateTreeAnyEnum>) {
        // enum 형식은 노드를 만들 때 본다.
        input.value = 0;
    } else if constexpr (IsSameV<Value, tags::TagSet>) {
        input.tags.Clear();
    } else {
        input = {};
    }
}

// 노드의 묶어야 하는 입력에 지금 든 값을 전역 매개변수로 옮기고 잇는다. 그런 입력이 없는 노드는
// 그대로다.
template <class T>
bool FeedNodeInput(ExecScene& exec, T& node) noexcept {
    using Data = RemoveCvT<decltype(node.instance)>;
    const auto feed = [&](StringView name, auto& input) noexcept {
        const auto value = Move(input);
        ClearInput(input);
        return FeedInput<Data>(exec, node.id, name, value);
    };
    if constexpr (requires { node.instance.left; }) {
        return feed("left", node.instance.left);
    } else if constexpr (requires { node.instance.source; }) {
        return feed("source", node.instance.source);
    } else if constexpr (requires { node.instance.input; }) {
        return feed("input", node.instance.input);
    } else if constexpr (requires { node.instance.tags; }) {
        return feed("tags", node.instance.tags);
    } else if constexpr (requires { node.instance.object; }) {
        return feed("object", node.instance.object);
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
        ExecRun run(Build(), scene.env.allocator, tags);
        if (!ready || !run.ready) {
            return Answer::Error;
        }

        run.context.SetObjectAccess(objects);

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
    // 실행 문맥에 주는 것이다.
    const tags::TagDictionary* tags = nullptr;
    const StateTreeObjectAccess* objects = nullptr;
    bool ready = false;
};

constexpr Answer AnswerOf(bool value) noexcept {
    return value ? Answer::True : Answer::False;
}

// Root의 자식 X가 consideration T, Y가 Constant를 단 트리다. 앞의 것은 점수가 같거나 클 때, 뒤의
// 것은 클 때만 골라진다.
template <class T>
struct ScoreTree : ExecScene {
    ScoreTree(float expected, bool inputFirst) noexcept : ExecScene(1) {
        const ObjectHandle root = Root("Root");
        Get<StateTreeState>(root)->selectionBehavior =
            StateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility;
        for (const bool first : {true, false}) {
            const bool input = first == inputFirst;
            const ObjectHandle state = Child(root, input ? "X" : "Y");
            const ObjectHandle node = input ? scene.Node<T>(tree, "N")
                                            : scene.Node<StateTreeConstantConsideration>(tree, "C");
            ready = ready && !Task(state, "T").IsNull() &&
                    scene.Add(state, &StateTreeState::considerations, node);
            if (input) {
                measured = node;
            } else {
                Get<StateTreeConstantConsideration>(node)->instance.constant = expected;
            }
        }

        ready = ready && scene.registered;
    }

    T& Input() noexcept {
        return *Get<T>(measured);
    }

    ObjectHandle measured;
    bool ready = true;
};

// templ을 시작하면 path인지다.
inline bool Starts(SharedPtr<const StateTreeTemplate> templ, Allocator& allocator,
                   StringView path) noexcept {
    ExecRun run(Move(templ), allocator);
    return run.ready && run.context.Start() == StateTreeRunStatus::Running && run.ActiveIs(path);
}

// configure(node)가 채운 consideration T의 점수가 expected인지다.
template <class T, class Fn>
bool ScoreIs(float expected, Fn&& configure) noexcept {
    for (const bool inputFirst : {true, false}) {
        ScoreTree<T> tree(expected, inputFirst);
        if (!tree.ready) {
            return false;
        }

        configure(tree.Input());
        if (!FeedNodeInput(tree, tree.Input()) ||
            !Starts(tree.Build(), tree.scene.env.allocator, inputFirst ? "Root.X" : "Root.Y")) {
            return false;
        }
    }

    return true;
}

// scene의 첫 패키지를 저장하고 다른 Registry로 읽은 트리의 첫 맨 위 상태다(실패하면 nullptr).
// root가 읽은 패키지를 붙잡는다.
inline const StateTreeState* ReloadRootState(state_tree_test::TreeScene& scene,
                                             RootRef<Object>& root) noexcept {
    asset_test::AssetEnv& env = scene.env;
    Array<uint8> files[1] = {asset_test::Write(
        env.allocator, *env.source, scene.packages[0].Handle(), asset_test::EditorOptions())};
    ObjectHandle packages[1];
    if (files[0].IsEmpty() ||
        !asset_test::LoadAll(env, *env.target, Span<Array<uint8>>(files, 1), PackageKind::Editor,
                             nullptr, Span<RootRef<Object>>(&root, 1),
                             Span<ObjectHandle>(packages, 1))) {
        return nullptr;
    }

    ObjectRegistry& target = *env.target;
    auto asset = target.FindObject(target.OwnerAccess(), packages[0], StringView());
    const StateTree* const tree =
        asset ? asset_test::Pointer<StateTree>(target, asset.Value()) : nullptr;
    return tree != nullptr && tree->subTrees.Size() != 0
               ? asset_test::Pointer<StateTreeState>(target, tree->subTrees[0])
               : nullptr;
}

} // namespace rocks::state_tree_node_test
