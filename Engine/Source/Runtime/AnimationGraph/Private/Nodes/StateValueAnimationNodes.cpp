#include "AnimationNodeTable.h"
#include "BuiltInAnimationNodes.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationSettingsReader.h>
#include <AnimationGraph/Nodes/AnimationStateSecondsProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateSecondsProperties.h>
#include <AnimationGraph/Nodes/AnimationStateValueProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateValueProperties.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.h>
#include <Meta/GeneratedType.h>

// 상태 기계의 상태와 전이 요청을 값으로 읽는 노드다(Docs/Design/AnimationGraph 16.7·17.2절).
namespace rocks::animation_nodes {
namespace {

constexpr AnimationNodePin StateValuePins[] = {
    AnimationOutputPin("Value", AnimationPinType::Float),
};

// 이름은 비어 있어도 된다. 상태 기계는 조건의 주인, 상태는 지금 상태다.
struct StateValueSettings {
    Name machine;
    Name state;
};

Result<void> ReadStateSeconds(AnimationSettingsReader& reader, StateValueSettings& out) noexcept {
    auto machine = reader.ReadName("machine");
    if (!machine) {
        return Result<void>::Failure(machine.Error());
    }

    out.machine = machine.Value();
    return Result<void>::Success();
}

Result<void> ReadStateValue(AnimationSettingsReader& reader, StateValueSettings& out) noexcept {
    auto state = reader.ReadName("state");
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    out.state = state.Value();
    return ReadStateSeconds(reader, out);
}

using StateValueFn = float (AnimationValueContext::*)(Name machine, Name state) const noexcept;

template <StateValueFn Read>
void EvaluateStateValue(AnimationValueContext& context, const void* settings, ValueInputs,
                        ValueOutputs outputs) noexcept {
    const auto& names = *static_cast<const StateValueSettings*>(settings);
    outputs[0] = AnimationValueSlot::FromFloat((context.*Read)(names.machine, names.state));
}

void EvaluateStateSeconds(AnimationValueContext& context, const void* settings, ValueInputs,
                          ValueOutputs outputs) noexcept {
    outputs[0] = AnimationValueSlot::FromFloat(
        context.StateSeconds(static_cast<const StateValueSettings*>(settings)->machine));
}

template <Result<void> (*Read)(AnimationSettingsReader&, StateValueSettings&) noexcept>
constexpr AnimationNodeType
StateValueNode(StringView key, StringView displayName, AnimationValueFn evaluate,
               AnimationPropertiesSchemaFn properties, StringView tooltip) noexcept {
    AnimationNodeType type =
        ValueNode(key, displayName, "State Machine", StateValuePins, evaluate, tooltip);
    type.properties = properties;
    type.settingsSize = sizeof(StateValueSettings);
    type.settingsAlign = alignof(StateValueSettings);
    type.readSettings = &ReadAnimationSettings<StateValueSettings, Read>;
    return type;
}

// --- 전이 요청 ---

constexpr AnimationNodePin TransitionRequestedPins[] = {
    AnimationOutputPin("Value", AnimationPinType::Bool),
};

struct TransitionRequestedSettings {
    Name name;
};

Result<void> ReadTransitionRequested(AnimationSettingsReader& reader,
                                     TransitionRequestedSettings& out) noexcept {
    auto name = reader.ReadName("name");
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (name.Value().IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.name = name.Value();
    return Result<void>::Success();
}

void EvaluateTransitionRequested(AnimationValueContext& context, const void* settings, ValueInputs,
                                 ValueOutputs outputs) noexcept {
    const auto& request = *static_cast<const TransitionRequestedSettings*>(settings);
    outputs[0] = AnimationValueSlot::FromBool(context.IsTransitionRequested(request.name));
}

constexpr AnimationNodeType TransitionRequestedNode() noexcept {
    AnimationNodeType type =
        ValueNode(AnimationTransitionRequestedNodeKey, "Transition Requested", "State Machine",
                  TransitionRequestedPins, &EvaluateTransitionRequested,
                  "True while a transition request with this name is waiting. The transition uses "
                  "the request when it happens.");
    type.placement = AnimationNodePlacement::Conditions;
    type.properties = &GeneratedType<AnimationTransitionRequestedProperties>::Schema;
    type.settingsSize = sizeof(TransitionRequestedSettings);
    type.settingsAlign = alignof(TransitionRequestedSettings);
    type.readSettings =
        &ReadAnimationSettings<TransitionRequestedSettings, &ReadTransitionRequested>;
    return type;
}

constexpr AnimationNodeType StateValueTable[] = {
    StateValueNode<&ReadStateSeconds>(AnimationStateSecondsNodeKey, "Time in State",
                                      &EvaluateStateSeconds,
                                      &GeneratedType<AnimationStateSecondsProperties>::Schema,
                                      "Seconds since the state machine entered its current state."),
    StateValueNode<&ReadStateValue>(AnimationStateWeightNodeKey, "State Weight",
                                    &EvaluateStateValue<&AnimationValueContext::StateWeight>,
                                    &GeneratedType<AnimationStateValueProperties>::Schema,
                                    "How much of the state machine the state fills."),
    StateValueNode<&ReadStateValue>(
        AnimationStateRemainingSecondsNodeKey, "State Time Remaining",
        &EvaluateStateValue<&AnimationValueContext::StateRemainingSeconds>,
        &GeneratedType<AnimationStateValueProperties>::Schema,
        "Seconds until the playback of the state ends. Very large when it does not end."),
    StateValueNode<&ReadStateValue>(
        AnimationStateRemainingFractionNodeKey, "State Fraction Remaining",
        &EvaluateStateValue<&AnimationValueContext::StateRemainingFraction>,
        &GeneratedType<AnimationStateValueProperties>::Schema,
        "The part of the playback of the state that is left, from 0 to 1."),
    TransitionRequestedNode(),
};

} // namespace

Span<const AnimationNodeType> StateValueNodes() noexcept {
    return StateValueTable;
}

} // namespace rocks::animation_nodes
