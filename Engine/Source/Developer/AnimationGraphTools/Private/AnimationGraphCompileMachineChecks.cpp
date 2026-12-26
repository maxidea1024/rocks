#include "AnimationGraphCompilation.h"

#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <NodeGraph/NodePropertyReader.h>

// 상태 기계의 경고와 상태 값 노드의 확인이다(Docs/Design/AnimationGraph 16.5·16.7절).
namespace rocks {

Result<void> AnimationGraphCompilation::CheckMachines() noexcept {
    using Check = Result<void> (AnimationGraphCompilation::*)(const Machine&) noexcept;
    constexpr Check Checks[] = {
        &AnimationGraphCompilation::CheckConditions,
        &AnimationGraphCompilation::CheckBlocked,
        &AnimationGraphCompilation::CheckEntry,
        &AnimationGraphCompilation::CheckPlayers,
    };
    for (const Machine& machine : machines_) {
        for (const MachineState& state : StatesOf(machine)) {
            if (state.reachable) {
                continue;
            }

            if (auto warned = Warn(Code::UnreachableState, state.node,
                                   "No transition leads to the state from the entry");
                !warned) {
                return warned;
            }
        }

        for (const Check check : Checks) {
            if (auto checked = (this->*check)(machine); !checked) {
                return checked;
            }
        }
    }

    return Result<void>::Success();
}

Optional<bool> AnimationGraphCompilation::ConstantCondition(uint32 owner) const noexcept {
    const Input& result = InputsOf(OwnedResultOf(owner))[0];
    const uint32 value = result.source == None ? result.value : nodes_[result.source].constant;
    Optional<bool> constant;
    if (value != None) {
        constant.Emplace(values_[value].value.boolValue);
    }

    return constant;
}

bool AnimationGraphCompilation::IsAlwaysTrue(const MachineTransition& transition) const noexcept {
    return !transition.automatic && ConstantCondition(transition.node).ValueOr(false);
}

// 이어지지 않은 조건이다. 핀에 참을 적어 둔 것은 뜻이 분명하므로 알리지 않는다.
Result<void> AnimationGraphCompilation::CheckConditions(const Machine& machine) noexcept {
    const auto check = [this](uint32 owner) noexcept {
        const bool connected = InputsOf(OwnedResultOf(owner))[0].source != None;
        return connected || ConstantCondition(owner).ValueOr(false)
                   ? Result<void>::Success()
                   : Warn(Code::ConditionNotConnected, owner,
                          "The condition is not connected, so it is always false");
    };
    for (const MachineTransition& transition : TransitionsOf(machine)) {
        if (transition.automatic) {
            continue;
        }

        if (auto checked = check(transition.node); !checked) {
            return checked;
        }
    }

    for (const MachineState& state : StatesOf(machine)) {
        if (!state.isJunction) {
            continue;
        }

        if (auto checked = check(state.node); !checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

// 떠나는 모든 상태에서 늘 참인 전이 뒤에 있는 전이다. 별칭에서 나가는 전이는 한 상태에서만 고를 수
// 있어도 쓸모가 있다.
Result<void> AnimationGraphCompilation::CheckBlocked(const Machine& machine) noexcept {
    const Span<const MachineState> states = StatesOf(machine);
    const Span<const MachineTransition> transitions = TransitionsOf(machine);
    Array<uint32> blocked(allocator_);
    Array<uint32> sources(allocator_);
    if (auto sized = blocked.TryResize(transitions.Size()); !sized) {
        return sized;
    }

    if (auto sized = sources.TryResize(transitions.Size()); !sized) {
        return sized;
    }

    for (uint32 from = 0; from < states.Size(); ++from) {
        bool taken = false;
        for (const uint32 index : OutgoingOf(states[from])) {
            const MachineTransition& transition = transitions[index];
            ++sources[index];
            blocked[index] += taken ? 1 : 0;
            // 분기점으로 가는 전이는 그 뒤가 막히면 다음 전이를 본다.
            taken = taken || (IsAlwaysTrue(transition) && !transition.guarded &&
                              transition.target != from && !states[transition.target].isJunction);
        }
    }

    for (uint32 index = 0; index < transitions.Size(); ++index) {
        if (blocked[index] == 0 || blocked[index] != sources[index]) {
            continue;
        }

        if (auto warned = Warn(Code::BlockedTransition, transitions[index].node,
                               "A transition with a higher priority is always true, so this "
                               "transition is never taken");
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

// 입구가 분기점이면 늘 참인 전이와 분기점만 지나 상태에 닿을 수 있는지 본다.
Result<void> AnimationGraphCompilation::CheckEntry(const Machine& machine) noexcept {
    const Span<const MachineState> states = StatesOf(machine);
    if (!states[machine.entry].isJunction) {
        return Result<void>::Success();
    }

    const Span<const MachineTransition> transitions = TransitionsOf(machine);
    Array<bool> seen(allocator_);
    if (auto sized = seen.TryResize(states.Size()); !sized) {
        return sized;
    }

    stack_.Clear();
    seen[machine.entry] = true;
    if (auto pushed = stack_.TryPushBack(Frame{machine.entry, 0}); !pushed) {
        return pushed;
    }

    while (!stack_.IsEmpty()) {
        const uint32 from = stack_[stack_.Size() - 1].node;
        (void)stack_.TryPopBack();
        for (const uint32 index : OutgoingOf(states[from])) {
            const uint32 target = transitions[index].target;
            if (seen[target] || transitions[index].guarded || !IsAlwaysTrue(transitions[index])) {
                continue;
            }

            if (!states[target].isJunction) {
                return Result<void>::Success();
            }

            if (!ConstantCondition(states[target].node).ValueOr(false)) {
                continue;
            }

            seen[target] = true;
            if (auto pushed = stack_.TryPushBack(Frame{target, 0}); !pushed) {
                return pushed;
            }
        }
    }

    return Warn(Code::EntryMayBlock, states[machine.entry].node,
                "The state machine starts at this junction, but no state can be reached without a "
                "condition. It shows the reference pose while every condition is false");
}

Result<void> AnimationGraphCompilation::CheckPlayers(const Machine& machine) noexcept {
    const Span<const MachineState> states = StatesOf(machine);
    const Span<const MachineTransition> transitions = TransitionsOf(machine);
    // 나가는 상태가 있는 자동 전이와, 그 가운데 끝이 있는 재생을 만난 것이다.
    Array<bool> asked(allocator_);
    Array<bool> played(allocator_);
    if (auto sized = asked.TryResize(transitions.Size()); !sized) {
        return sized;
    }

    if (auto sized = played.TryResize(transitions.Size()); !sized) {
        return sized;
    }

    for (const MachineState& state : states) {
        bool asks = false;
        for (const uint32 index : OutgoingOf(state)) {
            asks = asks || transitions[index].automatic;
        }

        if (!asks) {
            continue;
        }

        auto player = HasPlayer(InputsOf(OwnedResultOf(state.node))[0].source);
        if (!player) {
            return Result<void>::Failure(player.Error());
        }

        for (const uint32 index : OutgoingOf(state)) {
            asked[index] = transitions[index].automatic;
            played[index] = played[index] || player.Value();
        }
    }

    for (uint32 index = 0; index < transitions.Size(); ++index) {
        // 빈 별칭에서 나가는 전이는 별칭이 이미 알렸다.
        if (!asked[index] || played[index]) {
            continue;
        }

        if (auto warned = Warn(Code::AutomaticWithoutPlayer, transitions[index].node,
                               "The state plays nothing that ends, so the automatic transition "
                               "never happens");
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

// pose를 만드는 노드 가운데 끝이 있는 재생이 있는지다. 로드할 때 재생을 모으는 규칙과 같다: 저장한
// 자세는 읽는 노드가 모두 이 안에 있을 때만 내려간다(16.6절).
Result<bool> AnimationGraphCompilation::HasPlayer(uint32 pose) noexcept {
    using Found = Result<bool>;
    Array<uint32> saved(allocator_);
    bool found = false;
    stack_.Clear();
    if (auto pushed = stack_.TryPushBack(Frame{pose, 0}); !pushed) {
        return Found::Failure(pushed.Error());
    }

    while (!stack_.IsEmpty() && !found) {
        const uint32 index = stack_[stack_.Size() - 1].node;
        (void)stack_.TryPopBack();
        Node& node = nodes_[index];
        if (node.type->kind == AnimationNodeKind::SavePose) {
            if (node.readersMet == 0) {
                if (auto pushed = saved.TryPushBack(uint32(index)); !pushed) {
                    return Found::Failure(pushed.Error());
                }
            }

            if (++node.readersMet != node.readers) {
                continue;
            }
        }

        // 불린 그래프에 재생이 있는지는 실행 중에 달라질 수 있어 있는 것으로 본다. 상태에 든 상태
        // 기계의 전이 그래프는 지나가기만 한다.
        const bool mayPlay = node.playsToTheEnd || node.type->kind == AnimationNodeKind::CallGraph;
        found = mayPlay && !IsInTransitionGraph(index);
        for (const Input& input : InputsOf(index)) {
            if (!IsPoseInput(index, input)) {
                continue;
            }

            if (auto pushed = stack_.TryPushBack(Frame{input.source, 0}); !pushed) {
                return Found::Failure(pushed.Error());
            }
        }
    }

    for (const uint32 index : saved) {
        nodes_[index].readersMet = 0;
    }

    return Found::Success(found);
}

Result<void> AnimationGraphCompilation::CheckStateValue(uint32 index) noexcept {
    const Node& node = nodes_[index];
    auto reader = OpenAnimationNodeProperties(*node.type, PropertiesOf(index), allocator_);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    // StateSeconds에는 state가 없다.
    const bool takesState = !(node.type->key == AnimationStateSecondsNodeKey);
    auto machineText = reader.Value().ReadText("machine");
    auto stateText =
        takesState ? reader.Value().ReadText("state") : Result<StringView>::Success(StringView());
    if (!machineText || !stateText) {
        return ReportUnless(!machineText ? machineText.Error() : stateText.Error(),
                            Code::InvalidProperties, index, Name(),
                            "The node properties are not valid");
    }

    auto machineName = names_.TryIntern(machineText.Value());
    if (!machineName) {
        return Result<void>::Failure(machineName.Error());
    }

    auto stateName = names_.TryIntern(stateText.Value());
    if (!stateName) {
        return Result<void>::Failure(stateName.Error());
    }

    const Machine* machine = nullptr;
    if (!machineName.Value().IsNone()) {
        const uint32* found = machineNames_.Find(machineName.Value());
        if (found == nullptr) {
            return ReportFormat(Code::UnknownStateMachine, index, Name(),
                                "The graph has no state machine named '{}'", machineText.Value());
        }

        machine = &machines_[*found];
    } else {
        if (scopes_[node.scope].role != AnimationGraphRole::Condition &&
            !IsInTransitionGraph(index)) {
            return Report(Code::UnknownStateMachine, index, Name(),
                          "No state machine is selected. Only a condition or a transition graph "
                          "can leave it empty");
        }

        machine = &machines_[EnclosingMachineOf(index)];
    }

    if (stateName.Value().IsNone()) {
        return Result<void>::Success();
    }

    for (const MachineState& state : StatesOf(*machine)) {
        if (!state.isJunction && state.name == stateName.Value()) {
            return Result<void>::Success();
        }
    }

    return ReportFormat(Code::UnknownState, index, Name(),
                        "The state machine has no state named '{}'", stateText.Value());
}

} // namespace rocks
