#include "StateMachineAnimationNode.h"
#include "../AnimationStateMachineContext.h"
#include "../AnimationTransitionStack.h"

#include <AnimationGraph/AnimationBindContext.h>
#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationInertialRequest.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlender.h>
#include <AnimationRuntime/BoneTransitionWeight.h>
#include <AnimationRuntime/CurveBlend.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseAdditive.h>
#include <AnimationRuntime/PoseBlend.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Base/Compiler.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks::animation_nodes {

namespace state_machine_node {

// 가중이 이미 있는 상태로 돌아갈 때, 남은 몫을 섞는 데 걸리는 시간의 비율이다(16.9절). Hermite는
// UE의 역함수 근사식이다.
double RemainingBlendRatio(BlendEasing easing, double remaining) noexcept {
    if (easing != BlendEasing::Hermite) {
        return remaining;
    }

    return ((4.0 / 3.0) * remaining - 2.0) * remaining * remaining + (5.0 / 3.0) * remaining;
}

// 목적지에 가중이 남아 있으면 보이던 상태를 처음부터 재생하는 전이인지다. 튀는 자세를 관성으로
// 잇는다(6.5절).
bool RestartsVisibleState(const AnimationMachineTransition& transition,
                          const AnimationMachineState& target) noexcept {
    return transition.mode == AnimationTransitionMode::Standard && transition.allowSelf &&
           target.alwaysResetOnEntry;
}

} // namespace state_machine_node

Result<void> StateMachineShared::Bind(AnimationBindContext& context,
                                      const AnimationStateMachine& machine) noexcept {
    Array<Name> missing(profiles_.GetAllocator());
    for (uint32 index = 0; index < machine.transitions.Size(); ++index) {
        // 전이 그래프는 프로필을 쓰지 않는다.
        const Name name = machine.transitions[index].boneProfile;
        if (name.IsNone() || machine.transitions[index].mode == AnimationTransitionMode::Custom) {
            continue;
        }

        const PoseBlendProfile* const profile = context.Bones().FindBlendProfile(name);
        if (profile != nullptr) {
            if (auto sized = profiles_.TryResize(machine.transitions.Size()); !sized) {
                return sized;
            }

            profiles_[index] = profile;
            continue;
        }

        if (missing.Contains(name)) {
            continue;
        }

        if (auto added = missing.TryPushBack(name); !added) {
            return added;
        }

        if (auto warned = context.WarnMissingBlendProfile(name); !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

Result<void> StateMachineNode::Create(const AnimationGraphBinding& binding, const Settings& machine,
                                      const Shared& shared) noexcept {
    for (const AnimationMachineTransition& transition : machine.transitions) {
        if (auto checked = CheckEasing(binding, transition.easing); !checked) {
            return checked;
        }
    }

    if (auto sized = states_.TryResize(machine.states.Size()); !sized) {
        return sized;
    }

    if (auto reserved = search_.TryReserve(machine.junctionCount + 1); !reserved) {
        return reserved;
    }

#if ROCKS_WITH_EDITOR_DATA
    pathLimit_ = machine.junctionCount + 1;
    if (auto sized = paths_.TryResize(static_cast<usize>(LastPathRow + 1) * pathLimit_); !sized) {
        return sized;
    }
#endif

    if (shared.HasProfiles()) {
        if (auto sized = boneWeights_.TryResize(binding.Bones().BoneCount()); !sized) {
            return sized;
        }
    }

    return requests_.Create(machine.maxRequests, static_cast<uint32>(machine.transitions.Size()));
}

void StateMachineNode::Reset() noexcept {
    // 찾기의 번호는 이어서 센다.
    for (StateRecord& state : states_) {
        const uint64 searched = state.searched;
        state = StateRecord();
        state.searched = searched;
    }

    requests_.Restart();
    activeCount_ = 0;
    current_ = 0;
    seconds_ = 0.0;
    started_ = false;
    entering_ = 0;
    removed_ = false;
#if ROCKS_WITH_EDITOR_DATA
    pathCounts_[LastPathRow] = 0;
    forcedUpdate_ = 0;
#endif
}

bool StateMachineNode::MakesInertialRequests(const Settings& machine) noexcept {
    for (const AnimationMachineTransition& transition : machine.transitions) {
        if (transition.mode == AnimationTransitionMode::Inertial ||
            state_machine_node::RestartsVisibleState(transition,
                                                     machine.states[transition.target])) {
            return true;
        }
    }

    return false;
}

Result<void> StateMachineNode::Update(AnimationUpdateContext& update, const Settings& machine,
                                      const Shared& shared) noexcept {
    Context context(update, machine);
    // 처음 들어간 갱신이 실패했고 그 뒤로 성공한 갱신이 없으면 하던 일을 이어서 한다.
    const bool continuesEntry = entering_ != 0 && context.LastSucceededUpdate() < entering_;
    if (started_ && machine.resetOnRelevant && update.IsRestarted() && !continuesEntry) {
        Reset();
    }

    // 첫 갱신에서는 처음 상태에 들어가며 안쪽을 되돌린다. 그 앞에 온 요청을 지우지 않는다.
    // 이번에 다루는 시간에 한순간이라도 남아 있던 요청은 본다. 긴 프레임이 요청을 삼키지 않는다.
    requests_.BeginUpdate(context.WorldSeconds() - context.WorldDeltaSeconds(),
                          context.IsFirstUpdate());
    if (requests_.HasDropped() && !warnedRequests_) {
        if (auto warned = context.Warn(AnimationStateWarningKind::TooManyRequests); !warned) {
            return warned;
        }

        warnedRequests_ = true;
    }

    const bool isFirst = !started_ || entering_ != 0;
    if (!started_) {
        if (auto entered = EnterFirstState(update, context, machine); !entered) {
            return entered;
        }
    }

    bool isForced = false;
#if ROCKS_WITH_EDITOR_DATA
    isForced = forcedUpdate_ != 0 && forcedUpdate_ == context.UpdateNumber();
    forcedUpdate_ = 0;
    if (isForced) {
        if (auto entered = EnterForcedState(update, context, machine, forcedState_); !entered) {
            return entered;
        }
    }
#endif

    for (uint32 count = 0; count < machine.maxTransitionsPerFrame && !isForced; ++count) {
        const Optional<FoundTransition> found = FindTransition(update, context, machine);
        if (!found) {
            break;
        }

        // 분기점에는 섞을 자세가 없다.
        const bool blends =
            !(isFirst && machine.skipFirstTransition) && !machine.states[current_].isJunction;
        if (auto followed = Follow(update, context, machine, shared, *found, blends); !followed) {
            return followed;
        }
    }

    if (machine.states[current_].isJunction && !warnedBlocked_) {
        if (auto warned = context.Warn(AnimationStateWarningKind::EntryBlocked); !warned) {
            return warned;
        }

        warnedBlocked_ = true;
    }

    for (uint32 index = 0; index < activeCount_; ++index) {
        active_[index].elapsed += update.DeltaSeconds();
    }

    if (auto finished = Finish(context, machine, isForced); !finished) {
        return finished;
    }

    ComputeWeights(update.Binding(), machine);
    for (StateRecord& state : states_) {
        state.visible = state.visible || state.weight > 0.0f;
    }

    UpdateInputs(update, machine);
    seconds_ += update.DeltaSeconds();
    entering_ = 0;
    return Result<void>::Success();
}

// --- 전이 찾기 ---

// 지금 상태에서 할 수 있는 첫 전이를 찾는다. 분기점을 지나는 길은 깊이 우선으로 본다(6.3절).
Optional<StateMachineNode::FoundTransition>
StateMachineNode::FindTransition(AnimationUpdateContext& update, Context& context,
                                 const Settings& machine) noexcept {
    ++searchCount_;
    states_[current_].searched = searchCount_;
    search_.Clear();
    // Create가 자리를 잡아 실패하지 않는다.
    (void)search_.TryPushBack(SearchStep{current_, 0});
    while (!search_.IsEmpty()) {
        SearchStep& step = search_[search_.Size() - 1];
        const Span<const uint32> outgoing = machine.states[step.state].outgoing;
        if (step.next == outgoing.Size()) {
            (void)search_.TryPopBack();
            continue;
        }

        FoundTransition found;
        found.transition = outgoing[step.next];
        ++step.next;
        const AnimationMachineTransition& transition = machine.transitions[found.transition];
        requests_.BeginTransition(found.transition);
        if (!IsReady(update, context, machine, transition, found.lateSeconds)) {
            continue;
        }

        const AnimationMachineState& target = machine.states[transition.target];
        if (!target.isJunction) {
            found.asked = requests_.Asked();
            return Optional<FoundTransition>(found);
        }

        // 이번 찾기에서 이미 본 분기점은 다시 보지 않는다.
        StateRecord& junction = states_[transition.target];
        if (junction.searched == searchCount_) {
            continue;
        }

        junction.searched = searchCount_;
        if (context.IsTrue(target.condition, requests_)) {
            (void)search_.TryPushBack(
                SearchStep{transition.target, 0, found.transition, requests_.Asked()});
        }
    }

    return Optional<FoundTransition>();
}

bool StateMachineNode::IsReady(AnimationUpdateContext& update, Context& context,
                               const Settings& machine,
                               const AnimationMachineTransition& transition,
                               double& lateSeconds) noexcept {
    const AnimationMachineState& target = machine.states[transition.target];
    if ((transition.target == current_ && !transition.allowSelf) ||
        (transition.onlyWhenActive && update.IsInactive())) {
        return false;
    }

    const StateRecord& entered = states_[transition.target];
    if (transition.minSecondsBeforeReentry >= 0.0f && entered.entered != 0 &&
        context.WorldSeconds() - entered.enteredWorldSeconds < transition.minSecondsBeforeReentry) {
        return false;
    }

    if (!transition.requiredSyncGroup.IsNone() &&
        !context.IsSyncGroupUsable(transition.requiredSyncGroup)) {
        return false;
    }

    if (!transition.automatic) {
        return context.IsTrue(transition.condition, requests_);
    }

    // 분기점으로 가는 전이는 섞지 않으므로 끝까지 기다린다.
    double trigger = target.isJunction ? 0.0 : static_cast<double>(transition.seconds);
    if (transition.automaticTriggerSeconds >= 0.0f) {
        trigger = transition.automaticTriggerSeconds;
    }

    const AnimationRemainingTime remaining =
        context.RemainingTime(machine.states[current_], states_[current_].entered);
    const double seconds = remaining.passedEnd ? 0.0 : remaining.seconds;
    lateSeconds = trigger - seconds;
    return seconds <= trigger;
}

// --- 전이하기 ---

Result<void> StateMachineNode::EnterFirstState(AnimationUpdateContext& update, Context& context,
                                               const Settings& machine) noexcept {
    const AnimationMachineState& entry = machine.states[machine.entry];
    if (!entry.isJunction) {
        if (auto sent = context.Notify(entry.enteredEvent); !sent) {
            return sent;
        }

        if (auto recorded = context.RecordChange(Name(), entry.name); !recorded) {
            return recorded;
        }
    }

    started_ = true;
    entering_ = context.UpdateNumber();
    Enter(update, context, machine, machine.entry);
    ComputeWeights(update.Binding(), machine);
    return Result<void>::Success();
}

void StateMachineNode::Enter(AnimationUpdateContext& update, Context& context,
                             const Settings& machine, uint32 state) noexcept {
    const AnimationMachineState& target = machine.states[state];
    StateRecord& record = states_[state];
    if (!target.isJunction && (target.alwaysResetOnEntry || !(record.weight > 0.0f))) {
        update.ResetPose(target.input);
    }

    record.entered = context.UpdateNumber();
    record.enteredWorldSeconds = context.WorldSeconds();
    current_ = state;
    seconds_ = 0.0;
}

void StateMachineNode::UseRequests(const FoundTransition& found) noexcept {
    // 찾기가 끝난 스택에는 지금 상태와 지나온 분기점이 남아 있다.
    for (usize step = 1; step < search_.Size(); ++step) {
        requests_.Use(search_[step].asked, search_[step].transition);
    }

    requests_.Use(found.asked, found.transition);
    requests_.RemoveUsed();
}

double StateMachineNode::BlendSeconds(const AnimationMachineTransition& transition,
                                      double lateSeconds) const noexcept {
    if (transition.mode == AnimationTransitionMode::Inertial) {
        return 0.0;
    }

    const double seconds = math::Max(static_cast<double>(transition.seconds) - lateSeconds, 0.0);
    const double remaining =
        math::Clamp(1.0 - static_cast<double>(states_[transition.target].weight), 0.0, 1.0);
    return seconds * state_machine_node::RemainingBlendRatio(transition.easing.easing, remaining);
}

Result<void> StateMachineNode::Follow(AnimationUpdateContext& update, Context& context,
                                      const Settings& machine, const Shared& shared,
                                      const FoundTransition& found, bool blends) noexcept {
    const AnimationMachineTransition& transition = machine.transitions[found.transition];
    const AnimationMachineState& previous = machine.states[current_];
    const AnimationMachineState& next = machine.states[transition.target];

    // 실패할 수 있는 일을 먼저 한다. 상태는 모두 성공한 뒤에 바뀐다.
    if (blends && activeCount_ > 0) {
        const uint32 newest = active_[activeCount_ - 1].transition;
        if (auto sent = context.Notify(machine.transitions[newest].interruptedEvent); !sent) {
            return sent;
        }
    }

    if (!previous.isJunction) {
        if (auto sent = context.Notify(previous.exitedEvent); !sent) {
            return sent;
        }
    }

    if (auto sent = context.Notify(next.enteredEvent); !sent) {
        return sent;
    }

    if (blends) {
        if (auto sent = context.Notify(transition.startedEvent); !sent) {
            return sent;
        }

        const bool restarts = states_[transition.target].weight > 0.0f &&
                              state_machine_node::RestartsVisibleState(transition, next);
        if (transition.mode == AnimationTransitionMode::Inertial || restarts) {
            AnimationInertialRequest request;
            request.seconds = transition.seconds;
            if (shared.Profile(found.transition) != nullptr) {
                request.boneProfile = transition.boneProfile;
            }

            if (auto asked = update.RequestInertialBlend(request); !asked) {
                return asked;
            }
        }

        if (activeCount_ == AnimationMaxActiveTransitions && !warnedTooMany_) {
            if (auto warned = context.Warn(AnimationStateWarningKind::TooManyTransitions);
                !warned) {
                return warned;
            }

            warnedTooMany_ = true;
        }
    }

    const Name previousName = previous.isJunction ? Name() : previous.name;
    if (auto recorded = context.RecordChange(previousName, next.name); !recorded) {
        return recorded;
    }

    if (blends) {
        if (activeCount_ == AnimationMaxActiveTransitions) {
            RemoveOldest(1);
        }

        AnimationActiveTransition& active = active_[activeCount_];
        active = AnimationActiveTransition();
        active.from = current_;
        active.to = transition.target;
        active.transition = found.transition;
        active.seconds = BlendSeconds(transition, found.lateSeconds);
#if ROCKS_WITH_EDITOR_DATA
        RecordPath(activeCount_, found);
#endif
        ++activeCount_;
        // 이미 진행 중이던 전이 그래프도 처음부터 다시 한다(UE와 같다).
        if (transition.mode == AnimationTransitionMode::Custom) {
            update.ResetPose(transition.input);
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    RecordPath(LastPathRow, found);
#endif
    UseRequests(found);
    Enter(update, context, machine, transition.target);
    // 이어지는 전이가 목적지의 가중을 본다.
    ComputeWeights(update.Binding(), machine);
    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> StateMachineNode::EnterForcedState(AnimationUpdateContext& update, Context& context,
                                                const Settings& machine, uint32 state) noexcept {
    const AnimationMachineState& previous = machine.states[current_];
    const AnimationMachineState& next = machine.states[state];
    if (activeCount_ > 0) {
        const uint32 newest = active_[activeCount_ - 1].transition;
        if (auto sent = context.Notify(machine.transitions[newest].interruptedEvent); !sent) {
            return sent;
        }
    }

    if (!previous.isJunction) {
        if (auto sent = context.Notify(previous.exitedEvent); !sent) {
            return sent;
        }
    }

    if (auto sent = context.Notify(next.enteredEvent); !sent) {
        return sent;
    }

    const Name previousName = previous.isJunction ? Name() : previous.name;
    if (auto recorded = context.RecordChange(previousName, next.name); !recorded) {
        return recorded;
    }

    // 가려진 상태는 Finish가 알린다.
    RemoveOldest(activeCount_);
    removed_ = true;
    pathCounts_[LastPathRow] = 0;
    Enter(update, context, machine, state);
    return Result<void>::Success();
}

void StateMachineNode::RecordPath(uint32 row, const FoundTransition& found) noexcept {
    // 찾기가 끝난 스택의 첫 단계는 떠난 상태이고 나머지가 지나온 분기점이다.
    uint32* const path = PathRow(row);
    uint32 count = 0;
    for (usize step = 1; step < search_.Size(); ++step) {
        path[count++] = search_[step].transition;
    }

    path[count++] = found.transition;
    pathCounts_[row] = count;
}
#endif

Span<const uint32> StateMachineNode::ActivePath(uint32 index) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return paths_.View().Slice(static_cast<usize>(index) * pathLimit_, pathCounts_[index]);
#else
    return Span<const uint32>(&active_[index].transition, 1);
#endif
}

Span<const uint32> StateMachineNode::LastPath() const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return paths_.View().Slice(static_cast<usize>(LastPathRow) * pathLimit_,
                               pathCounts_[LastPathRow]);
#else
    return Span<const uint32>();
#endif
}

// --- 섞기 ---

// 진행 중인 전이의 비율과 상태의 가중을 구한다(6.4절).
void StateMachineNode::ComputeWeights(const AnimationGraphBinding& binding,
                                      const Settings& machine) noexcept {
    for (StateRecord& state : states_) {
        state.weight = 0.0f;
    }

    if (activeCount_ == 0) {
        states_[current_].weight = 1.0f;
        return;
    }

    // 새것부터 자기 몫을 떼고 나머지를 앞의 전이에 넘긴다.
    float remaining = 1.0f;
    for (uint32 index = activeCount_; index > 0; --index) {
        AnimationActiveTransition& active = active_[index - 1];
        active.ratio = 1.0f;
        active.alpha = 1.0f;
        if (active.seconds > 0.0) {
            active.ratio =
                static_cast<float>(math::Clamp(active.elapsed / active.seconds, 0.0, 1.0));
            active.alpha =
                Ease(binding, machine.transitions[active.transition].easing, active.ratio);
        }

        states_[active.to].weight += remaining * active.alpha;
        remaining *= 1.0f - active.alpha;
    }

    states_[active_[0].from].weight += remaining;
}

void StateMachineNode::RemoveOldest(uint32 count) noexcept {
    for (uint32 index = count; index < activeCount_; ++index) {
        active_[index - count] = active_[index];
#if ROCKS_WITH_EDITOR_DATA
        const uint32* const path = PathRow(index);
        uint32* const moved = PathRow(index - count);
        for (uint32 step = 0; step < pathCounts_[index]; ++step) {
            moved[step] = path[step];
        }

        pathCounts_[index - count] = pathCounts_[index];
#endif
    }

    activeCount_ -= count;
    removed_ = removed_ || count > 0;
}

Result<void> StateMachineNode::Finish(Context& context, const Settings& machine,
                                      bool isForced) noexcept {
    uint32 finished = activeCount_;
    while (finished > 0 && active_[finished - 1].elapsed < active_[finished - 1].seconds) {
        --finished;
    }

    // 끝난 전이보다 오래된 것은 모두 가려졌다.
    const bool newestFinished = finished > 0 && finished == activeCount_;
    const uint32 newest = newestFinished ? active_[activeCount_ - 1].transition : 0;
    RemoveOldest(finished);
    if (!removed_) {
        return Result<void>::Success();
    }

    const uint64 number = context.UpdateNumber();
    states_[current_].blended = number;
    for (uint32 index = 0; index < activeCount_; ++index) {
        states_[active_[index].from].blended = number;
        states_[active_[index].to].blended = number;
    }

    for (uint32 index = 0; index < states_.Size(); ++index) {
        StateRecord& state = states_[index];
        if (!state.visible || state.blended == number) {
            continue;
        }

        if (auto sent = context.Notify(machine.states[index].fullyBlendedOutEvent); !sent) {
            return sent;
        }

        state.visible = false;
    }

    if (newestFinished) {
        if (auto sent = context.Notify(machine.transitions[newest].endedEvent); !sent) {
            return sent;
        }
    }

    if (newestFinished || isForced) {
        if (auto sent = context.Notify(machine.states[current_].fullyBlendedInEvent); !sent) {
            return sent;
        }
    }

    removed_ = false;
    return Result<void>::Success();
}

void StateMachineNode::UpdateInputs(AnimationUpdateContext& update,
                                    const Settings& machine) noexcept {
    // 한 상태가 여러 전이에 있을 수 있다.
    ++searchCount_;
    const auto updateState = [&](uint32 index) noexcept {
        const AnimationMachineState& state = machine.states[index];
        StateRecord& record = states_[index];
        // 분기점은 섞이지 않으므로 지금 상태일 때만 만난다.
        if (state.isJunction || record.searched == searchCount_) {
            return;
        }

        record.searched = searchCount_;
        AnimationPoseUpdate options;
        options.inactive = index != current_;
        update.UpdatePose(state.input, record.weight, options);
    };

    if (activeCount_ == 0) {
        updateState(current_);
        return;
    }

    for (uint32 index = 0; index < activeCount_; ++index) {
        const AnimationActiveTransition& active = active_[index];
        const AnimationMachineTransition& transition = machine.transitions[active.transition];
        const bool hasGraph = transition.mode == AnimationTransitionMode::Custom;
        // 첫 전이가 아니면 떠나는 자세는 앞의 전이들의 결과다. 전이 그래프는 읽는 상태만 갱신한다.
        if (index == 0 && (!hasGraph || transition.readsSource)) {
            updateState(active.from);
        }

        if (!hasGraph || transition.readsTarget) {
            updateState(active.to);
        }

        if (hasGraph && !IsRepeated(index)) {
            // 이동은 상태의 몫으로만 한다.
            AnimationPoseUpdate options;
            options.rootMotion = Optional<float>(0.0f);
            update.UpdatePose(transition.input, 1.0f, options);
        }
    }
}

const AnimationActiveTransition* StateMachineNode::NewestActive(uint32 transition) const noexcept {
    for (uint32 index = activeCount_; index > 0; --index) {
        if (active_[index - 1].transition == transition) {
            return &active_[index - 1];
        }
    }

    return nullptr;
}

bool StateMachineNode::IsRepeated(uint32 index) const noexcept {
    return NewestActive(active_[index].transition) != &active_[index];
}

Result<void> StateMachineNode::BlendTransition(AnimationEvaluateContext& context,
                                               const Settings& machine, const Shared& shared,
                                               const AnimationActiveTransition& active,
                                               AnimationTransitionStack& stack) noexcept {
    const AnimationPoseBuffer& target = context.Input(machine.states[active.to].input);
    auto blend = stack.BeginBlend();
    if (!blend) {
        return Result<void>::Failure(blend.Error());
    }

    const AnimationPoseBuffer& from = *blend.Value().from;
    AnimationPoseBuffer& out = *blend.Value().out;
    BlendPoses(context, machine, shared, active, from.Local(), target.Local(), out.Local());
    if (auto blended =
            BlendChannels(context.AttributeBlender(), shared.Profile(active.transition) != nullptr,
                          active.alpha, from.Channels(), target.Channels(), out.Channels());
        !blended) {
        return blended;
    }

    stack.EndBlend();
    return Result<void>::Success();
}

void StateMachineNode::BlendPoses(const AnimationEvaluateContext& context, const Settings& machine,
                                  const Shared& shared, const AnimationActiveTransition& active,
                                  Span<const Transform3f> first, Span<const Transform3f> second,
                                  Span<Transform3f> out) noexcept {
    const Span<const uint16> bones = context.Required().Evaluate();
    const PoseBlendProfile* const profile = shared.Profile(active.transition);
    if (profile == nullptr) {
        BlendTwoPoses(first, second, 1.0f - active.alpha, bones, out);
        return;
    }

    const EasingSettings& easing = machine.transitions[active.transition].easing;
    EvaluateBoneTransitionWeights(*profile,
                                  TransitionProgress(context.Binding(), easing, active.ratio),
                                  bones, boneWeights_.View());
    BlendTwoPosesPerBone(first, second, boneWeights_.View(), bones, out);
}

Result<void> StateMachineNode::BlendChannels(AnimationAttributeBlender& blender, bool byBone,
                                             float alpha, const PoseChannels& first,
                                             const PoseChannels& second,
                                             PoseChannels& out) noexcept {
    auto curves = &first == &out ? LerpCurvesTo(out.curves, second.curves, alpha)
                                 : LerpCurves(out.curves, first.curves, second.curves, alpha);
    if (!curves) {
        return curves;
    }

    // 프로필이 있으면 자세를 섞은 본마다의 가중이다.
    const auto weightOfSecond = [this, byBone, alpha](uint16 bone) noexcept {
        return byBone ? boneWeights_[bone] : alpha;
    };
    const auto weightOfFirst = [&weightOfSecond](uint16 bone) noexcept {
        return 1.0f - weightOfSecond(bone);
    };
    blender.Begin();
    if (auto added = blender.TryAdd(first.attributes, weightOfFirst); !added) {
        return added;
    }

    if (auto added = blender.TryAdd(second.attributes, weightOfSecond); !added) {
        return added;
    }

    return blender.TryFinish(
        [&](uint16 bone) noexcept {
            return AnimationAttributeBlender::CountedWeight(weightOfFirst(bone)) +
                   AnimationAttributeBlender::CountedWeight(weightOfSecond(bone));
        },
        out.attributes);
}

Result<void> StateMachineNode::Evaluate(AnimationEvaluateContext& context, const Settings& machine,
                                        const Shared& shared) noexcept {
    const AnimationMachineState& current = machine.states[current_];
    if (activeCount_ == 0 && !current.isJunction) {
        auto output = context.TakeInput(current.input);
        return output ? Result<void>::Success() : Result<void>::Failure(output.Error());
    }

    if (activeCount_ == 0) {
        // 갈 곳이 없는 분기점이다.
        auto output = context.NewOutput();
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        const Span<const uint16> bones = context.Required().Evaluate();
        if (context.Space() == AnimationPoseSpace::Pose) {
            ResetToReferencePose(context.Bones(), bones, output.Value()->Local());
        } else {
            ResetToAdditiveIdentity(bones, output.Value()->Local());
        }

        return Result<void>::Success();
    }

    // 오래된 전이부터 앞의 결과에 쌓는다. 같은 상태가 여러 번 나올 수 있어 입력은 읽기만 한다.
    AnimationTransitionStack stack(context);
    const uint32 source = machine.states[active_[0].from].input;
    if (context.IsInputEvaluated(source)) {
        stack.Start(source);
    }

    for (uint32 index = 0; index < activeCount_; ++index) {
        const AnimationActiveTransition& active = active_[index];
        const AnimationMachineTransition& transition = machine.transitions[active.transition];
        auto stacked = transition.mode == AnimationTransitionMode::Custom
                           ? stack.EvaluateGraph(transition, machine.states[active.to].input,
                                                 IsRepeated(index))
                           : BlendTransition(context, machine, shared, active, stack);
        if (!stacked) {
            return stacked;
        }
    }

    stack.Finish();
    return Result<void>::Success();
}

} // namespace rocks::animation_nodes
