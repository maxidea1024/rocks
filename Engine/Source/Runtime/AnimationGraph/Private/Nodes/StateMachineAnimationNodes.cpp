#include "../AnimationStateMachine.h"
#include "BuiltInAnimationNodes.h"
#include "StateMachineAnimationNode.h"

#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/Nodes/AnimationNodeEasing.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <AnimationGraph/Nodes/AnimationPropertyFields.h>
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
#include <Meta/GeneratedType.h>

// 상태 기계 노드와 그 그래프의 구조 노드다(Docs/Design/AnimationGraph 16.3절). 구조 노드는 문서에만
// 있고, 컴파일러가 프로그램의 상태와 전이로 바꾼다.
namespace rocks::animation_nodes {
namespace {

using MachinePin = AnimationPinType;

constexpr AnimationNodePin StateMachinePins[] = {
    AnimationOutputPin("Pose", MachinePin::Pose),
};

constexpr AnimationNodePin StatePins[] = {
    AnimationInputPin("In", MachinePin::State),
    AnimationOutputPin("Out", MachinePin::State),
};

constexpr AnimationNodePin StateEntryPins[] = {
    AnimationOutputPin("Out", MachinePin::Transition),
};

constexpr AnimationNodePin StateTransitionPins[] = {
    AnimationInputPin("From", MachinePin::State),
    AnimationOutputPin("To", MachinePin::Transition),
};

constexpr AnimationNodePin ConditionOutputPins[] = {
    AnimationInputPin("Result", MachinePin::Bool),
};

constexpr nodegraph::OwnedGraphRole StateMachineGraphs[] = {
    {static_cast<uint32>(AnimationGraphRole::StateMachine), "State Machine", true},
};

constexpr nodegraph::OwnedGraphRole StateGraphs[] = {
    {static_cast<uint32>(AnimationGraphRole::State), "State", true},
};

// 전이 그래프는 Custom일 때만 쓰므로 전이와 함께 만들지 않는다.
constexpr nodegraph::OwnedGraphRole TransitionGraphs[] = {
    {static_cast<uint32>(AnimationGraphRole::Condition), "Condition", true},
    {static_cast<uint32>(AnimationGraphRole::Transition), "Transition", false},
};

constexpr nodegraph::OwnedGraphRole ConditionGraphs[] = {
    {static_cast<uint32>(AnimationGraphRole::Condition), "Condition", true},
};

Result<void> ReadMachineName(AnimationSettingsReader& reader, StringView field,
                             Name& out) noexcept {
    auto name = reader.ReadName(field);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    out = name.Value();
    return Result<void>::Success();
}

struct MachineNameField {
    StringView field;
    Name* out = nullptr;
};

Result<void> ReadMachineNames(AnimationSettingsReader& reader,
                              Span<const MachineNameField> fields) noexcept {
    for (const MachineNameField& entry : fields) {
        if (auto read = ReadMachineName(reader, entry.field, *entry.out); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadStateMachine(AnimationSettingsReader& reader,
                              AnimationStateMachine& out) noexcept {
    const AnimationStateMachineProperties defaults;
    out.maxTransitionsPerFrame = defaults.maxTransitionsPerFrame;
    out.skipFirstTransition = defaults.skipFirstTransition;
    out.resetOnRelevant = defaults.resetOnRelevant;
    out.maxRequests = defaults.maxRequests;
    AnimationPropertyFields fields(reader.Properties());
    fields.Count("maxTransitionsPerFrame", 1, AnimationMaxTransitionsPerFrame,
                 out.maxTransitionsPerFrame);
    fields.Bool("skipFirstTransition", out.skipFirstTransition);
    fields.Bool("resetOnRelevant", out.resetOnRelevant);
    fields.Count("maxRequests", 0, AnimationMaxTransitionRequests, out.maxRequests);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    return ReadMachineName(reader, "name", out.name);
}

Result<void> ReadState(AnimationSettingsReader& reader, AnimationMachineState& out) noexcept {
    AnimationPropertyFields fields(reader.Properties());
    fields.Bool("alwaysResetOnEntry", out.alwaysResetOnEntry);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    const MachineNameField names[] = {
        {"name", &out.name},
        {"enteredEvent", &out.enteredEvent},
        {"exitedEvent", &out.exitedEvent},
        {"fullyBlendedInEvent", &out.fullyBlendedInEvent},
        {"fullyBlendedOutEvent", &out.fullyBlendedOutEvent},
    };
    return ReadMachineNames(reader, names);
}

Result<void> ReadJunction(AnimationSettingsReader& reader, AnimationMachineState& out) noexcept {
    out.isJunction = true;
    return ReadMachineName(reader, "name", out.name);
}

Result<void> ReadTransition(AnimationSettingsReader& reader,
                            AnimationMachineTransition& out) noexcept {
    const AnimationStateTransitionProperties defaults;
    out.seconds = defaults.duration;
    out.automaticTriggerSeconds = defaults.automaticTriggerTime;
    out.minSecondsBeforeReentry = defaults.minTimeBeforeReentry;
    AnimationPropertyFields fields(reader.Properties());
    fields.Enum("mode", AnimationTransitionModeCount, out.mode);
    fields.Bool("automatic", out.automatic);
    fields.Bool("allowSelf", out.allowSelf);
    fields.Bool("onlyWhenActive", out.onlyWhenActive);
    fields.Float("automaticTriggerTime", out.automaticTriggerSeconds);
    fields.Float("minTimeBeforeReentry", out.minSecondsBeforeReentry);
    fields.Float("duration", out.seconds);
    if (auto read = fields.Finish(); !read) {
        return read;
    }

    if (out.seconds < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 관성은 자기 곡선으로 줄어든다.
    if (out.mode != AnimationTransitionMode::Inertial) {
        if (auto read = ReadEasing(reader, out.easing); !read) {
            return read;
        }
    }

    const MachineNameField names[] = {
        {"requiredSyncGroup", &out.requiredSyncGroup}, {"boneProfile", &out.boneProfile},
        {"startedEvent", &out.startedEvent},           {"endedEvent", &out.endedEvent},
        {"interruptedEvent", &out.interruptedEvent},
    };
    return ReadMachineNames(reader, names);
}

Result<void> CollectTransitionReferences(nodegraph::NodePropertyReader& properties,
                                         AnimationReferenceSink& references) noexcept {
    AnimationTransitionMode mode = AnimationTransitionMode::Standard;
    AnimationPropertyFields fields(properties);
    fields.Enum("mode", AnimationTransitionModeCount, mode);
    if (auto read = fields.Finish(); !read || mode == AnimationTransitionMode::Inertial) {
        return read;
    }

    return CollectEasingReference(properties, references);
}

constexpr AnimationNodeType StateMachineNodeType() noexcept {
    AnimationNodeType type = PoseNode<StateMachineNode>(
        AnimationStateMachineNodeKey, "State Machine", PoseCategory, StateMachinePins,
        AnimationPoseRule::Pose, "Plays one state at a time and blends between states.");
    type.kind = AnimationNodeKind::StateMachine;
    type.ownedGraphs = StateMachineGraphs;
    return WithSettings<AnimationStateMachine, &ReadStateMachine>(
        type, &GeneratedType<AnimationStateMachineProperties>::Schema);
}

constexpr AnimationNodeType StructuralNode(AnimationNodeKind kind, StringView key,
                                           StringView displayName,
                                           Span<const AnimationNodePin> pins,
                                           Span<const nodegraph::OwnedGraphRole> ownedGraphs,
                                           StringView tooltip) noexcept {
    AnimationNodeType type;
    type.key = key;
    type.kind = kind;
    type.pins = pins;
    type.ownedGraphs = ownedGraphs;
    type.displayName = displayName;
    type.category = "State Machine";
    type.tooltip = tooltip;
    return type;
}

constexpr AnimationNodeType StateAliasType() noexcept {
    AnimationNodeType type =
        StructuralNode(AnimationNodeKind::StateAlias, AnimationStateAliasNodeKey, "State Alias",
                       StatePins, {}, "Stands for several states.");
    type.properties = &GeneratedType<AnimationStateAliasProperties>::Schema;
    return type;
}

constexpr AnimationNodeType StateMachineTable[] = {
    StateMachineNodeType(),
    WithSettings<AnimationMachineState, &ReadState>(
        StructuralNode(AnimationNodeKind::State, AnimationStateNodeKey, "State", StatePins,
                       StateGraphs, "A pose that the state machine plays."),
        &GeneratedType<AnimationStateProperties>::Schema),
    WithSettings<AnimationMachineState, &ReadJunction>(
        StructuralNode(AnimationNodeKind::StateJunction, AnimationStateJunctionNodeKey, "Junction",
                       StatePins, ConditionGraphs,
                       "Joins and splits transitions. The state machine does not stay here."),
        &GeneratedType<AnimationStateJunctionProperties>::Schema),
    StateAliasType(),
    StructuralNode(AnimationNodeKind::StateEntry, AnimationStateEntryNodeKey, "Entry",
                   StateEntryPins, {}, "The state that the state machine starts in."),
    WithReferences(
        WithSettings<AnimationMachineTransition, &ReadTransition>(
            StructuralNode(AnimationNodeKind::StateTransition, AnimationStateTransitionNodeKey,
                           "Transition", StateTransitionPins, TransitionGraphs,
                           "Moves to another state when its condition is true."),
            &GeneratedType<AnimationStateTransitionProperties>::Schema),
        &CollectTransitionReferences),
    StructuralNode(AnimationNodeKind::ConditionOutput, AnimationConditionOutputNodeKey, "Result",
                   ConditionOutputPins, {}, "The result of the condition."),
};

} // namespace

Span<const AnimationNodeType> StateMachineNodes() noexcept {
    return StateMachineTable;
}

} // namespace rocks::animation_nodes
