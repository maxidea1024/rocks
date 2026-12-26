#include "../GameplayStateTreeLog.h"
#include "BtStateTreeRun.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <GameplayStateTree/StateTreeActorContext.h>
#include <GameplayStateTree/StateTreeDebugSubsystem.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeStartParameters.h>
#include <World/World.h>

// behavior tree task가 돌리는 StateTree다(UE BTTask_RunStateTree.cpp의 실행 몫 — Docs/Design/
// StateTree 12.9절).
namespace rocks {

namespace {

constexpr StringView NoStateTreeName = "None";
constexpr uint32 SeedHalfBits = 32;

} // namespace

BtStateTreeRun::BtStateTreeRun(Allocator& allocator) noexcept
    : allocator_(allocator), data_(allocator) {
    data_.SetTickScheduler(this);
}

void BtStateTreeRun::SetNext(SharedPtr<const BtStateTreeSetup> setup) noexcept {
    next_ = Move(setup);
}

StringView BtStateTreeRun::NextTreeName() const noexcept {
    return HasTree() ? next_->templ->AssetName() : NoStateTreeName;
}

StringView BtStateTreeRun::TreeName() const noexcept {
    return IsRunning() ? current_->templ->AssetName() : NextTreeName();
}

bool BtStateTreeRun::Prepare(BehaviorTreeComponent& brain) noexcept {
    if (current_ == next_ && data_.Template() != nullptr) {
        return true;
    }

    Result<void> prepared = Result<void>::Success();
    if (!access_) {
        auto made = UniquePtr<StateTreeWorldAccess>::TryMake(allocator_, brain.GetWorld(),
                                                             brain.GetOwner());
        if (made) {
            access_ = Move(made.Value());
        } else {
            prepared = Result<void>::Failure(made.Error());
        }
    }

    if (prepared) {
        prepared = data_.Initialize(next_->templ);
    }

    if (prepared) {
        prepared = data_.SetLinkedTemplates(next_->linked.View());
    }

    if (!prepared) {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) of actor {Owner} can't be prepared: {Error}",
                   next_->templ->AssetName(), brain.GetWorld().GetEntityId(brain.GetOwner()),
                   ErrorCodeName(prepared.Error()));
        data_.Reset();
        return false;
    }

    current_ = next_;
    return true;
}

bool BtStateTreeRun::Apply(BehaviorTreeComponent& brain, StateTreeActorContext& actor,
                           StateTreeExecutionContext& context, bool logErrors) noexcept {
    if (!current_->setContextData.IsBound()) {
        return actor.Apply(context, logErrors);
    }

    static_cast<void>(actor.Apply(context, false));
    current_->setContextData.Execute(context, brain, tag_);
    if (context.AreContextDataViewsValid()) {
        return true;
    }

    if (logErrors) {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) is missing context data for actor {Owner} and will not "
                   "update",
                   current_->templ->AssetName(), brain.GetWorld().GetEntityId(brain.GetOwner()));
    }

    return false;
}

StateTreeRunStatus BtStateTreeRun::Start(BehaviorTreeComponent& brain,
                                         const tags::Tag& tag) noexcept {
    ROCKS_ASSERT(HasTree());
    // 멈춤을 기다리는 동안은 behavior tree가 task를 다시 실행하지 않는다(탐색은 자기 Tick에 한다).
    ROCKS_ASSERT(data_.ExecutionState().phase == StateTreeUpdatePhase::Unset);
    restartsOnTick_ = false;
    if (!Prepare(brain)) {
        return StateTreeRunStatus::Failed;
    }

    StateTreeDebugSubsystem::Attach(brain.GetWorld(), data_, debugListeners_);
    brain_ = brain.Handle();
    tag_ = tag;
    StateTreeRunStatus status = StateTreeRunStatus::Failed;
    {
        StateTreeActorContext actor(*access_, brain.AiOwner());
        StateTreeExecutionContext context(data_, brain.GetWorld().Tags());
        if (!Apply(brain, actor, context, true)) {
            return StateTreeRunStatus::Failed;
        }

        controlledActor_ = actor.ControlledActor();
        StateTreeStartParameters parameters;
        const uint64 high = brain.Random().NextUInt32();
        parameters.randomSeed = (high << SeedHalfBits) | brain.Random().NextUInt32();
        parameters.globalParameters =
            current_->parameters.IsEmpty() ? nullptr : &current_->parameters;
        status = context.Start(parameters);
    }

    return FinishPendingStop(brain) ? StateTreeRunStatus::Unset : status;
}

StateTreeRunStatus BtStateTreeRun::Tick(BehaviorTreeComponent& brain, float deltaSeconds) noexcept {
    if (restartsOnTick_) {
        restartsOnTick_ = false;
        if (IsRunning() && !StopNow(brain)) {
            return StateTreeRunStatus::Unset;
        }

        return HasTree() ? Start(brain, tag_) : StateTreeRunStatus::Failed;
    }

    if (!IsRunning()) {
        return StateTreeRunStatus::Failed;
    }

    StateTreeDebugSubsystem::Attach(brain.GetWorld(), data_, debugListeners_);
    StateTreeRunStatus status = StateTreeRunStatus::Failed;
    {
        StateTreeActorContext actor(*access_, brain.AiOwner());
        StateTreeExecutionContext context(data_, brain.GetWorld().Tags());
        if (!Apply(brain, actor, context, false)) {
            Log::Warning(
                LogGameplayStateTree,
                "State Tree ({Asset}) of actor {Owner} lost its context data and is stopped",
                current_->templ->AssetName(), brain.GetWorld().GetEntityId(brain.GetOwner()));
            return StateTreeRunStatus::Failed;
        }

        controlledActor_ = actor.ControlledActor();
        status = context.Tick(deltaSeconds);
    }

    return FinishPendingStop(brain) ? StateTreeRunStatus::Unset : status;
}

float BtStateTreeRun::NextInterval(BehaviorTreeComponent& brain) const noexcept {
    if (restartsOnTick_) {
        return 0.0f;
    }

    const float deviation = current_->randomDeviation;
    const float offset =
        deviation > 0.0f ? brain.Random().NextFloatInRange(-deviation, deviation) : 0.0f;
    return math::Max(current_->interval + offset, 0.0f);
}

void BtStateTreeRun::Stop(BehaviorTreeComponent& brain,
                          const SharedPtr<BtStateTreeRun>& self) noexcept {
    if (data_.ExecutionState().phase != StateTreeUpdatePhase::Unset) {
        pendingStop_ = self;
    } else if (IsRunning()) {
        static_cast<void>(StopNow(brain));
    }
}

bool BtStateTreeRun::FinishPendingStop(BehaviorTreeComponent& brain) noexcept {
    if (!pendingStop_) {
        return false;
    }

    pendingStop_.Reset();
    if (IsRunning()) {
        static_cast<void>(StopNow(brain));
    }

    return true;
}

void BtStateTreeRun::OnExternalRunFinished() noexcept {
    if (!pendingStop_) {
        return;
    }

    // 이 함수가 끝날 때 자신이 사라질 수 있다.
    const SharedPtr<BtStateTreeRun> self = pendingStop_;
    const auto stopped = access_->GetWorld().With<BehaviorTreeComponent>(
        brain_, [&](BehaviorTreeComponent& brain) noexcept {
            static_cast<void>(FinishPendingStop(brain));
        });
    pendingStop_.Reset();
    if (!stopped && IsRunning()) {
        Discard();
    }
}

bool BtStateTreeRun::StopNow(BehaviorTreeComponent& brain) noexcept {
    StateTreeDebugSubsystem::Attach(brain.GetWorld(), data_, debugListeners_);
    // 파괴를 기다리는 주인도, 놓은 Pawn도 나가는 노드에는 있는 것이다.
    access_->BeginExit(controlledActor_);
    {
        StateTreeActorContext actor(*access_, brain.AiOwner());
        StateTreeExecutionContext context(data_, brain.GetWorld().Tags());
        if (Apply(brain, actor, context, false)) {
            static_cast<void>(context.Stop());
        }
    }

    access_->EndExit();
    if (IsRunning()) {
        Discard();
    }

    // 나가는 노드가 Stop을 또 불렀으면 이미 멈췄다.
    const bool taskGoesOn = !pendingStop_;
    pendingStop_.Reset();
    return taskGoesOn;
}

void BtStateTreeRun::Discard() noexcept {
    Log::Warning(LogGameplayStateTree,
                 "State Tree ({Asset}) of actor {Owner} is stopped without exiting its states "
                 "because its context data or its behavior tree is gone",
                 current_->templ->AssetName(), access_->GetWorld().GetEntityId(access_->Owner()));
    data_.Reset();
}

} // namespace rocks
