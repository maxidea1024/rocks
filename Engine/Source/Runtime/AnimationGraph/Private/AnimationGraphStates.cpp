#include "AnimationActiveTransition.h"
#include "AnimationStateMachine.h"
#include "AnimationStateMachineContext.h"
#include "AnimationTransitionRequests.h"
#include "Nodes/StateMachineAnimationNode.h"

#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/AnimationTransitionRequestOptions.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/AnimationValueContext.h>
#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

// 상태 기계의 상태를 읽고 적는 부분이다(Docs/Design/AnimationGraph 16.7–16.10절).
namespace rocks {

namespace animation_graph_states {

// 이름이 같은 상태의 번호다. 분기점은 찾지 않는다. 없으면 상태의 수다.
uint32 FindState(const AnimationStateMachine& machine, Name name) noexcept {
    uint32 index = 0;
    while (index < machine.states.Size() &&
           (machine.states[index].isJunction || !(machine.states[index].name == name))) {
        ++index;
    }

    return index;
}

} // namespace animation_graph_states

// --- 인스턴스 ---

const AnimationMachineNode* AnimationGraphInstance::FindMachine(Name name,
                                                                uint32 condition) const noexcept {
    const Span<const AnimationMachineNode> machines = Program().Machines();
    if (name.IsNone()) {
        return condition < machines.Size() ? &machines[condition] : nullptr;
    }

    for (const AnimationMachineNode& machine : machines) {
        if (machine.name == name) {
            return &machine;
        }
    }

    return nullptr;
}

animation_nodes::StateMachineNode&
AnimationGraphInstance::MachineState(const AnimationMachineNode& machine) const noexcept {
    return *static_cast<animation_nodes::StateMachineNode*>(State(Program().Poses()[machine.pose]));
}

Optional<AnimationGraphInstance::FoundState>
AnimationGraphInstance::FindState(Name machine, Name state, uint32 condition) const noexcept {
    const AnimationMachineNode* const found = FindMachine(machine, condition);
    if (found == nullptr) {
        return Optional<FoundState>();
    }

    const animation_nodes::StateMachineNode& node = MachineState(*found);
    FoundState result;
    result.node = &node;
    result.machine = found->machine;
    if (state.IsNone()) {
        result.state = node.CurrentState();
        return Optional<FoundState>(result);
    }

    result.state = animation_graph_states::FindState(*found->machine, state);
    return result.state < found->machine->states.Size() ? Optional<FoundState>(result)
                                                        : Optional<FoundState>();
}

Optional<Name> AnimationGraphInstance::CurrentState(Name machine) const noexcept {
    const AnimationMachineNode* const found = FindMachine(machine, NoAnimationMachine);
    if (found == nullptr) {
        return Optional<Name>();
    }

    const animation_nodes::StateMachineNode& node = MachineState(*found);
    const AnimationMachineState& state = found->machine->states[node.CurrentState()];
    return Optional<Name>(node.HasStarted() && !state.isJunction ? state.name : Name());
}

Optional<float> AnimationGraphInstance::StateWeight(Name machine, Name state) const noexcept {
    const Optional<FoundState> found = FindState(machine, state, NoAnimationMachine);
    return found && !state.IsNone() ? Optional<float>(found->node->Weight(found->state))
                                    : Optional<float>();
}

Optional<double> AnimationGraphInstance::StateSeconds(Name machine) const noexcept {
    const AnimationMachineNode* const found = FindMachine(machine, NoAnimationMachine);
    return found != nullptr ? Optional<double>(MachineState(*found).Seconds()) : Optional<double>();
}

Result<void> AnimationGraphInstance::RequestTransition(
    Name name, const AnimationTransitionRequestOptions& options, double worldSeconds) noexcept {
    ROCKS_ASSERT(binding_ && math::IsFinite(worldSeconds));
    if (name.IsNone() || !options.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const AnimationMachineNode& machine : Program().Machines()) {
        MachineState(machine).Requests().Add(name, options, worldSeconds);
    }

    return Result<void>::Success();
}

void AnimationGraphInstance::ResetTransitionRequests() noexcept {
    for (const AnimationMachineNode& machine : Program().Machines()) {
        MachineState(machine).Requests().Clear();
    }
}

void AnimationGraphInstance::ClearTransitionRequests(Name name) noexcept {
    ROCKS_ASSERT(binding_);
    for (const AnimationMachineNode& machine : Program().Machines()) {
        MachineState(machine).Requests().Remove(name);
    }
}

const AnimationActiveTransition*
AnimationGraphInstance::FindActiveTransition(uint32 machine, uint32 transition) const noexcept {
    return MachineState(Program().Machines()[machine]).NewestActive(transition);
}

// 상태의 재생 가운데 누적 가중이 가장 큰 것의 남은 시간이다(16.8절).
AnimationRemainingTime AnimationGraphInstance::RemainingTime(const AnimationMachineState& state,
                                                             uint64 enteredUpdate) const noexcept {
    AnimationRemainingTime result;
    float weight = 0.0f;
    if (enteredUpdate == 0) {
        return result;
    }

    for (const uint32 player : state.players) {
        const AnimationPoseRecord& record = records_[player];
        const bool isCurrent =
            record.updated >= enteredUpdate && !IsRestarted(player) && !record.reset;
        if (isCurrent && record.weight > weight) {
            weight = record.weight;
            result = record.remaining;
        }
    }

    return result;
}

// --- 상태 기계 노드의 문맥 ---

AnimationStateMachineContext::AnimationStateMachineContext(
    AnimationUpdateContext& update, const AnimationStateMachine& machine) noexcept
    : instance_(update.instance_), machine_(machine) {
}

uint64 AnimationStateMachineContext::UpdateNumber() const noexcept {
    return instance_.update_;
}

uint64 AnimationStateMachineContext::LastSucceededUpdate() const noexcept {
    return instance_.succeeded_;
}

bool AnimationStateMachineContext::IsFirstUpdate() const noexcept {
    return !instance_.hasSucceeded_;
}

double AnimationStateMachineContext::WorldSeconds() const noexcept {
    return instance_.step_.worldSeconds;
}

double AnimationStateMachineContext::WorldDeltaSeconds() const noexcept {
    return instance_.step_.worldDeltaSeconds;
}

bool AnimationStateMachineContext::IsTrue(const AnimationCondition& condition,
                                          AnimationTransitionRequests& requests) noexcept {
    instance_.askedRequests_ = &requests;
    instance_.values_.EvaluateAgain(condition.required, machine_.index);
    instance_.askedRequests_ = nullptr;
    return instance_.values_.Value(condition.value).AsBool();
}

bool AnimationStateMachineContext::IsSyncGroupUsable(Name group) const noexcept {
    const Optional<AnimationSyncPoint> point = instance_.SyncGroup(group);
    return point && point->IsUsable();
}

AnimationRemainingTime
AnimationStateMachineContext::RemainingTime(const AnimationMachineState& state,
                                            uint64 enteredUpdate) const noexcept {
    return instance_.RemainingTime(state, enteredUpdate);
}

Result<void> AnimationStateMachineContext::Notify(Name event) noexcept {
    if (event.IsNone() || instance_.step_.events == nullptr) {
        return Result<void>::Success();
    }

    QueuedClipEvent queued;
    queued.name = event;
    return instance_.events_.TryPushBack(queued);
}

Result<void> AnimationStateMachineContext::RecordChange(Name previous, Name next) noexcept {
    AnimationStateChange change;
    change.machine = machine_.name;
    change.previous = previous;
    change.next = next;
    return instance_.stateChanges_.TryPushBack(change);
}

Result<void> AnimationStateMachineContext::Warn(AnimationStateWarningKind kind) noexcept {
    return instance_.stateWarnings_.TryPushBack(AnimationStateWarning{kind, machine_.name});
}

// --- 값 노드의 문맥 ---

float AnimationValueContext::StateSeconds(Name machine) const noexcept {
    if (frame_.instance == nullptr) {
        return 0.0f;
    }

    const auto found = frame_.instance->FindState(machine, Name(), frame_.machine);
    return found ? static_cast<float>(found->node->Seconds()) : 0.0f;
}

float AnimationValueContext::StateWeight(Name machine, Name state) const noexcept {
    if (frame_.instance == nullptr) {
        return 0.0f;
    }

    const auto found = frame_.instance->FindState(machine, state, frame_.machine);
    return found ? found->node->Weight(found->state) : 0.0f;
}

AnimationRemainingTime AnimationValueContext::StateRemaining(Name machine,
                                                             Name state) const noexcept {
    if (frame_.instance == nullptr) {
        return AnimationRemainingTime();
    }

    const auto found = frame_.instance->FindState(machine, state, frame_.machine);
    return found ? frame_.instance->RemainingTime(found->machine->states[found->state],
                                                  found->node->EnteredUpdate(found->state))
                 : AnimationRemainingTime();
}

float AnimationValueContext::StateRemainingSeconds(Name machine, Name state) const noexcept {
    // 값 계산기는 무한대를 잘못된 계산으로 보고 0으로 바꾼다.
    constexpr double Longest = static_cast<double>(NumericLimits<float>::Max());
    return static_cast<float>(math::Min(StateRemaining(machine, state).seconds, Longest));
}

float AnimationValueContext::StateRemainingFraction(Name machine, Name state) const noexcept {
    return StateRemaining(machine, state).fraction;
}

const AnimationActiveTransition* AnimationValueContext::ActiveTransition() const noexcept {
    if (frame_.instance == nullptr || frame_.transition == NoAnimationTransition) {
        return nullptr;
    }

    return frame_.instance->FindActiveTransition(frame_.machine, frame_.transition);
}

float AnimationValueContext::TransitionSeconds() const noexcept {
    const AnimationActiveTransition* const active = ActiveTransition();
    return active != nullptr ? static_cast<float>(active->elapsed) : 0.0f;
}

float AnimationValueContext::TransitionDuration() const noexcept {
    const AnimationActiveTransition* const active = ActiveTransition();
    return active != nullptr ? static_cast<float>(active->seconds) : 0.0f;
}

float AnimationValueContext::TransitionFraction() const noexcept {
    const AnimationActiveTransition* const active = ActiveTransition();
    return active != nullptr ? active->ratio : 1.0f;
}

float AnimationValueContext::TransitionAlpha() const noexcept {
    const AnimationActiveTransition* const active = ActiveTransition();
    return active != nullptr ? active->alpha : 1.0f;
}

Optional<AnimationSyncPoint> AnimationValueContext::SyncGroup(Name group) const noexcept {
    return frame_.instance != nullptr ? frame_.instance->SyncGroup(group)
                                      : Optional<AnimationSyncPoint>();
}

bool AnimationValueContext::IsTransitionRequested(Name name) const noexcept {
    return frame_.instance != nullptr && frame_.instance->askedRequests_ != nullptr &&
           frame_.instance->askedRequests_->Ask(name);
}

} // namespace rocks
