#pragma once

#include "AnimationGraphTestScene.h"

#include <Animation/Composition/BlendEasing.h>
#include <AnimationGraph/Nodes/AnimationStateJunctionProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateJunctionProperties.h>
#include <AnimationGraph/Nodes/AnimationStateMachineProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateMachineProperties.h>
#include <AnimationGraph/Nodes/AnimationStateProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateProperties.h>
#include <AnimationGraph/Nodes/AnimationStateTransitionProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateTransitionProperties.h>
#include <AnimationGraph/Nodes/AnimationTransitionMode.h>

// 상태 기계의 표를 손으로 만드는 도우미다(Docs/Design/AnimationGraph 16.12절).
namespace animation_graph_test {

using nodegraph::NodePropertyWriter;

inline constexpr StringView MainMachine = "Main";

struct MachineOptions {
    StringView name = MainMachine;
    uint32 maxTransitions = 3;
    bool skipFirstTransition = true;
    bool resetOnRelevant = true;
    uint32 maxRequests = 32;
};

struct StateOptions {
    bool alwaysReset = false;
    // 알림의 이름이다.
    StringView entered;
    StringView exited;
    StringView blendedIn;
    StringView blendedOut;
};

// 손으로 계산하기 쉽게 고르게 섞는다.
struct TransitionOptions {
    float seconds = 1.0f;
    BlendEasing easing = BlendEasing::Linear;
    // easing이 Custom일 때 쓰는 커브다.
    Guid curve;
    AnimationTransitionMode mode = AnimationTransitionMode::Standard;
    // 본별 블렌드 프로필의 이름이다.
    StringView boneProfile;
    bool automatic = false;
    float triggerTime = -1.0f;
    float minReentry = -1.0f;
    bool allowSelf = false;
    bool onlyWhenActive = false;
    StringView requiredSyncGroup;
    // 알림의 이름이다.
    StringView started;
    StringView ended;
    StringView interrupted;
};

// 전이 그래프로 섞는 전이다.
inline TransitionOptions WithGraph(float seconds = 1.0f,
                                   BlendEasing easing = BlendEasing::Linear) noexcept {
    TransitionOptions options;
    options.seconds = seconds;
    options.easing = easing;
    options.mode = AnimationTransitionMode::Custom;
    return options;
}

// Bool인 상수다.
inline AnimationValueRef ConstantBool(TableBuilder& t, bool value) noexcept {
    AnimationProgramConstant constant;
    constant.type = AnimationValueType::Bool;
    constant.value.boolValue = value;
    CHECK(t.tables.constants.TryPushBack(constant));
    return AnimationValueRef::Make(AnimationValueTable::Constant,
                                   static_cast<uint32>(t.tables.constants.Size() - 1));
}

// 값과, 먼저 계산할 명령이다.
inline AnimationProgramCondition
MakeCondition(TableBuilder& t, AnimationValueRef value,
              std::initializer_list<uint32> required = {}) noexcept {
    AnimationProgramCondition condition;
    condition.value = value;
    condition.required = {static_cast<uint32>(t.tables.requiredCommands.Size()),
                          static_cast<uint32>(required.size())};
    CHECK(
        t.tables.requiredCommands.TryAppend(Span<const uint32>(required.begin(), required.size())));
    return condition;
}

// 상태 기계 하나를 모아 두었다가 Add에서 표에 적는다. 상태와 전이의 번호는 더한 순서이고, 한
// 상태에서 나가는 전이는 더한 순서로 본다.
struct MachineBuilder {
    explicit MachineBuilder(TableBuilder& builder) noexcept
        : t(builder), states(builder.memory), transitions(builder.memory), modes(builder.memory),
          edges(builder.memory) {
    }

    uint32 State(StringView name, const StateOptions& options = {}) noexcept {
        AnimationProgramState state;
        state.nodeType = t.NodeType(AnimationStateNodeKey);
        state.condition = MakeCondition(t, ConstantBool(t, false));
        state.properties =
            t.Append(t.Record<AnimationStateProperties>([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteText("name", name) &&
                       writer.WriteBool("alwaysResetOnEntry", options.alwaysReset) &&
                       writer.WriteText("enteredEvent", options.entered) &&
                       writer.WriteText("exitedEvent", options.exited) &&
                       writer.WriteText("fullyBlendedInEvent", options.blendedIn) &&
                       writer.WriteText("fullyBlendedOutEvent", options.blendedOut);
            }));
        return Push(state);
    }

    uint32 Junction(StringView name, AnimationProgramCondition condition) noexcept {
        AnimationProgramState state;
        state.nodeType = t.NodeType(AnimationStateJunctionNodeKey);
        state.condition = condition;
        state.properties = t.Append(
            t.Record<AnimationStateJunctionProperties>([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteText("name", name).IsOk();
            }));
        return Push(state);
    }

    uint32 Junction(StringView name, AnimationValueRef condition) noexcept {
        return Junction(name, MakeCondition(t, condition));
    }

    uint32 Go(uint32 from, uint32 to, AnimationProgramCondition condition,
              const TransitionOptions& options = {}) noexcept {
        AnimationProgramTransition transition;
        transition.nodeType = t.NodeType(AnimationStateTransitionNodeKey);
        transition.target = to;
        transition.condition = condition;
        transition.properties = t.Append(
            t.Record<AnimationStateTransitionProperties>([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteFloat("duration", options.seconds) &&
                       writer.WriteEnum("easing", options.easing) &&
                       writer.WriteGuid("customCurve", options.curve) &&
                       writer.WriteEnum("mode", options.mode) &&
                       writer.WriteText("boneProfile", options.boneProfile) &&
                       writer.WriteBool("automatic", options.automatic) &&
                       writer.WriteFloat("automaticTriggerTime", options.triggerTime) &&
                       writer.WriteFloat("minTimeBeforeReentry", options.minReentry) &&
                       writer.WriteBool("allowSelf", options.allowSelf) &&
                       writer.WriteBool("onlyWhenActive", options.onlyWhenActive) &&
                       writer.WriteText("requiredSyncGroup", options.requiredSyncGroup) &&
                       writer.WriteText("startedEvent", options.started) &&
                       writer.WriteText("endedEvent", options.ended) &&
                       writer.WriteText("interruptedEvent", options.interrupted);
            }));
        CHECK(transitions.TryPushBack(transition) && modes.TryPushBack(options.mode));
        const uint32 index = static_cast<uint32>(transitions.Size() - 1);
        Share(from, index);
        return index;
    }

    uint32 Go(uint32 from, uint32 to, AnimationValueRef condition,
              const TransitionOptions& options = {}) noexcept {
        return Go(from, to, MakeCondition(t, condition), options);
    }

    // 재생이 끝날 때 가는 전이다.
    uint32 GoAtEnd(uint32 from, uint32 to, TransitionOptions options = {}) noexcept {
        options.automatic = true;
        return Go(from, to, ConstantBool(t, false), options);
    }

    // 이미 더한 전이가 from에서도 나간다. 별칭에서 나가는 전이가 이렇게 된다.
    void Share(uint32 from, uint32 transition) noexcept {
        CHECK(edges.TryPushBack(Edge{from, transition}));
    }

    // 상태 기계의 pose를 더하고 그 번호를 돌려준다. inputs는 분기점이 아닌 상태마다의 pose다.
    // 상태 기계가 여럿이면 pose 번호의 순서로 부른다. 전이 그래프가 있는 전이의 자리는 비워 두므로
    // 뒤에 SetGraph를 부른다.
    uint32 Add(uint32 entry, Span<const uint32> inputs, const MachineOptions& options = {},
               AnimationPoseSpace space = AnimationPoseSpace::Pose) noexcept {
        AnimationProgramTables& tables = t.tables;
        const uint32 node = t.Pose(AnimationStateMachineNodeKey, {}, {}, {}, space);
        tables.poses.Last().poses.count = static_cast<uint32>(inputs.Size());
        CHECK(tables.poseInputs.TryAppend(inputs));
        AddGraphInputs(tables.poses.Last());
        t.Properties<AnimationStateMachineProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("name", options.name) &&
                   writer.WriteInteger("maxTransitionsPerFrame", options.maxTransitions) &&
                   writer.WriteBool("skipFirstTransition", options.skipFirstTransition) &&
                   writer.WriteBool("resetOnRelevant", options.resetOnRelevant) &&
                   writer.WriteInteger("maxRequests", options.maxRequests);
        });

        pose = node;
        firstTransition = static_cast<uint32>(tables.transitions.Size());
        AnimationProgramMachine machine;
        machine.pose = node;
        machine.entry = entry;
        machine.states = {static_cast<uint32>(tables.states.Size()),
                          static_cast<uint32>(states.Size())};
        machine.transitions = {firstTransition, static_cast<uint32>(transitions.Size())};
        for (uint32 state = 0; state < states.Size(); ++state) {
            states[state].outgoing.first = static_cast<uint32>(tables.outgoing.Size());
            for (const Edge& edge : edges) {
                if (edge.from == state) {
                    CHECK(tables.outgoing.TryPushBack(edge.transition));
                    ++states[state].outgoing.count;
                }
            }
        }

        CHECK(tables.states.TryAppend(states.View()) &&
              tables.transitions.TryAppend(transitions.View()) &&
              tables.machines.TryPushBack(machine));
        return node;
    }

    // Add 뒤에 더한 pose first부터 count개가 transition의 전이 그래프다. first가 결과다.
    void SetGraph(uint32 transition, uint32 first, uint32 count) noexcept {
        AnimationProgramTables& tables = t.tables;
        const uint32 input = transitions[transition].input;
        CHECK(input != NoAnimationInput && first + count <= tables.poses.Size());
        tables.poseInputs[tables.poses[pose].poses.first + input] = first;
        for (uint32 node = first; node < first + count; ++node) {
            tables.poses[node].transition = firstTransition + transition;
        }
    }

    // first부터 끝까지다.
    void SetGraph(uint32 transition, uint32 first) noexcept {
        SetGraph(transition, first, static_cast<uint32>(t.tables.poses.Size()) - first);
    }

    struct Edge {
        uint32 from = 0;
        uint32 transition = 0;
    };

    TableBuilder& t;
    Array<AnimationProgramState> states;
    Array<AnimationProgramTransition> transitions;
    // 전이마다의 섞는 방식이다.
    Array<AnimationTransitionMode> modes;
    Array<Edge> edges;
    // Add가 채운다. 상태 기계의 pose와, 표에서 첫 전이의 번호다.
    uint32 pose = 0;
    uint32 firstTransition = 0;

private:
    // Custom인 전이마다 상태들 뒤에 입력을 하나씩 더한다. 분기점으로 가는 전이에는 그래프가 없다.
    void AddGraphInputs(AnimationProgramPose& machine) noexcept {
        for (usize index = 0; index < transitions.Size(); ++index) {
            const uint32 target = transitions[index].target;
            const bool toJunction =
                target < states.Size() &&
                t.tables.nodeTypes[states[target].nodeType].key == AnimationStateJunctionNodeKey;
            if (modes[index] != AnimationTransitionMode::Custom || toJunction) {
                continue;
            }

            transitions[index].input = machine.poses.count++;
            CHECK(t.tables.poseInputs.TryPushBack(0));
        }
    }

    uint32 Push(const AnimationProgramState& state) noexcept {
        CHECK(states.TryPushBack(state));
        return static_cast<uint32>(states.Size() - 1);
    }
};

} // namespace animation_graph_test
