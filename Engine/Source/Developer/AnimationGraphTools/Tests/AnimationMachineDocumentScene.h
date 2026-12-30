#pragma once

#include "AnimationGraphToolsTestEnv.h"

#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraph/Nodes/AnimationStateAliasProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateAliasProperties.h>
#include <AnimationGraph/Nodes/AnimationStateJunctionProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateJunctionProperties.h>
#include <AnimationGraph/Nodes/AnimationStateMachineProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateMachineProperties.h>
#include <AnimationGraph/Nodes/AnimationStateProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateProperties.h>
#include <AnimationGraph/Nodes/AnimationStateTransitionProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateTransitionProperties.h>

// 상태 기계가 있는 문서를 만드는 시험 도우미다(Docs/Design/AnimationGraph 16.3절).
namespace animation_graph_tools_test {

// 하위 그래프 id의 상위 값이다. 하위는 1부터 차례다.
inline constexpr uint64 OwnedGraphIdHigh = 0x414e494d4f574e31ull;

// 전이 그래프로 섞는 전이의 속성이다.
inline AnimationStateTransitionProperties BlendsWithGraph() noexcept {
    AnimationStateTransitionProperties properties;
    properties.mode = AnimationTransitionMode::Custom;
    return properties;
}

// 조건의 결과에 잇는 것이다.
enum class TestCondition : uint8 {
    None,
    AlwaysTrue,
    AlwaysFalse
};

struct MachineDocument : GraphScene {
    // 하위 그래프를 가진 노드다. result는 그 그래프와 함께 생기는 노드(입구, Output, 조건
    // 결과)다.
    struct Owner {
        Guid node;
        Guid graph;
        Guid result;
    };

    explicit MachineDocument(ToolsEnv& environment) noexcept : GraphScene(environment) {
    }

    static constexpr StringView ResultKeyOf(AnimationGraphRole role) noexcept {
        switch (role) {
        case AnimationGraphRole::StateMachine:
            return AnimationStateEntryNodeKey;
        case AnimationGraphRole::Condition:
            return AnimationConditionOutputNodeKey;
        case AnimationGraphRole::Main:
        case AnimationGraphRole::State:
        case AnimationGraphRole::Transition:
            break;
        }

        return AnimationOutputNodeKey;
    }

    Array<uint8> NoProperties() noexcept {
        return Array<uint8>(env.Memory());
    }

    Guid AddOwnedGraph(Guid owner, AnimationGraphRole role) noexcept {
        nodegraph::Graph graph(env.Memory());
        graph.id = Guid{OwnedGraphIdHigh, nextOwnedGraph++};
        graph.role = nodegraph::GraphRole::DomainDefined;
        graph.domainRole = static_cast<uint32>(role);
        graph.ownerNode = owner;
        const Guid id = graph.id;
        CHECK(document.graphs.TryPushBack(Move(graph)));
        return id;
    }

    // 노드와 그 하위 그래프, 함께 생기는 노드를 더한다.
    Owner AddOwner(Guid graph, StringView type, const Array<uint8>& properties,
                   AnimationGraphRole role) noexcept {
        Owner owner;
        owner.node = AddTo(graph, type, properties);
        owner.graph = AddOwnedGraph(owner.node, role);
        owner.result = AddTo(owner.graph, ResultKeyOf(role), NoProperties());
        return owner;
    }

    Owner AddMachine(StringView name, Guid graph = MainGraphId) noexcept {
        AnimationStateMachineProperties properties;
        properties.name = env.N(name);
        return AddOwner(graph, AnimationStateMachineNodeKey, env.Save(properties),
                        AnimationGraphRole::StateMachine);
    }

    // 결과에 아무것도 잇지 않은 상태다.
    Owner AddEmptyState(Guid machine, StringView name) noexcept {
        AnimationStateProperties properties;
        properties.name = env.N(name);
        return AddOwner(machine, AnimationStateNodeKey, env.Save(properties),
                        AnimationGraphRole::State);
    }

    // 기준 자세를 내는 상태다.
    Owner AddState(Guid machine, StringView name) noexcept {
        const Owner state = AddEmptyState(machine, name);
        ConnectIn(state.graph, AddTo(state.graph, AnimationReferencePoseNodeKey, NoProperties()),
                  "Pose", state.result, "Result");
        return state;
    }

    void SetCondition(const Owner& owner, TestCondition condition) noexcept {
        if (condition == TestCondition::None) {
            return;
        }

        AnimationGraphValue value;
        value.boolValue = condition == TestCondition::AlwaysTrue;
        ConnectIn(owner.graph, AddTo(owner.graph, "Animation.Constant.Bool", env.Save(value)),
                  "Value", owner.result, "Result");
    }

    Owner AddJunction(Guid machine, StringView name,
                      TestCondition condition = TestCondition::AlwaysTrue) noexcept {
        AnimationStateJunctionProperties properties;
        properties.name = env.N(name);
        const Owner junction = AddOwner(machine, AnimationStateJunctionNodeKey,
                                        env.Save(properties), AnimationGraphRole::Condition);
        SetCondition(junction, condition);
        return junction;
    }

    Array<uint8> AliasOf(Span<const Guid> states, bool allStates = false) noexcept {
        nodegraph::NodePropertyWriter writer(
            env.Memory(), GeneratedType<AnimationStateAliasProperties>::Schema());
        CHECK(writer.WriteBool("allStates", allStates));
        CHECK(writer.WriteGuidArray("states", states));
        auto properties = writer.Finish();
        if (!properties) {
            platform::Fatal("Animation graph test alias was not written");
        }

        return Move(properties.Value());
    }

    Guid AddAlias(Guid machine, Span<const Guid> states, bool allStates = false) noexcept {
        return AddTo(machine, AnimationStateAliasNodeKey, AliasOf(states, allStates));
    }

    // 이어지지 않은 전이다.
    Owner AddTransition(Guid machine, const AnimationStateTransitionProperties& properties,
                        TestCondition condition) noexcept {
        const Owner transition = AddOwner(machine, AnimationStateTransitionNodeKey,
                                          env.Save(properties), AnimationGraphRole::Condition);
        SetCondition(transition, condition);
        return transition;
    }

    Owner Go(Guid machine, Guid from, Guid to,
             const AnimationStateTransitionProperties& properties = {},
             TestCondition condition = TestCondition::AlwaysFalse) noexcept {
        const Owner transition = AddTransition(machine, properties, condition);
        ConnectIn(machine, from, "Out", transition.node, "From");
        ConnectIn(machine, transition.node, "To", to, "In");
        return transition;
    }

    // 결과에 아무것도 잇지 않은 전이 그래프다.
    Owner AddEmptyTransitionGraph(Guid transition) noexcept {
        Owner owner;
        owner.node = transition;
        owner.graph = AddOwnedGraph(transition, AnimationGraphRole::Transition);
        owner.result = AddTo(owner.graph, AnimationOutputNodeKey, NoProperties());
        return owner;
    }

    // graph의 결과에 type 노드의 pose를 잇고 그 노드를 돌려준다.
    Guid ShowIn(const Owner& graph, StringView type) noexcept {
        const Guid node = AddTo(graph.graph, type, DefaultsOf(type));
        ConnectIn(graph.graph, node, "Pose", graph.result, "Result");
        return node;
    }

    // 두 상태의 pose를 value 값 노드의 결과로 섞는 전이 그래프다.
    Owner AddCrossfade(Guid transition,
                       StringView value = AnimationTransitionAlphaNodeKey) noexcept {
        const Owner owner = AddEmptyTransitionGraph(transition);
        const Guid graph = owner.graph;
        const Guid blend =
            AddTo(graph, AnimationTwoWayBlendNodeKey, DefaultsOf(AnimationTwoWayBlendNodeKey));
        ConnectIn(graph, AddTo(graph, AnimationTransitionSourceNodeKey, NoProperties()), "Pose",
                  blend, "A");
        ConnectIn(graph, AddTo(graph, AnimationTransitionTargetNodeKey, NoProperties()), "Pose",
                  blend, "B");
        ConnectIn(graph, AddTo(graph, value, NoProperties()), "Value", blend, "Weight");
        ConnectIn(graph, blend, "Pose", owner.result, "Result");
        return owner;
    }

    void Enter(const Owner& machine, Guid state) noexcept {
        ConnectIn(machine.graph, machine.result, "Out", state, "In");
    }

    // 주 그래프의 결과에 pose를 잇는다.
    void Show(Guid pose) noexcept {
        Connect(pose, "Pose", Add(AnimationOutputNodeKey), "Result");
    }

    uint64 nextOwnedGraph = 1;
};

// Idle에서 Run으로 가는 전이 하나가 있는 상태 기계 Main이다. 경고 없이 컴파일된다.
struct TwoStateDocument : MachineDocument {
    explicit TwoStateDocument(ToolsEnv& environment,
                              const AnimationStateTransitionProperties& properties = {},
                              TestCondition condition = TestCondition::AlwaysFalse) noexcept
        : MachineDocument(environment) {
        machine = AddMachine("Main");
        idle = AddState(machine.graph, "Idle");
        run = AddState(machine.graph, "Run");
        go = Go(machine.graph, idle.node, run.node, properties, condition);
        Enter(machine, idle.node);
        Show(machine.node);
    }

    Owner machine;
    Owner idle;
    Owner run;
    Owner go;
};

} // namespace animation_graph_tools_test
