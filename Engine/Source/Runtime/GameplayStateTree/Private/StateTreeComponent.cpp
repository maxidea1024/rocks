#include "GameplayStateTreeLog.h"
#include "GameplayStateTreeSettings.h"

#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <GameplayStateTree/StateTreeActorContext.h>
#include <GameplayStateTree/StateTreeAiComponent.generated.h>
#include <GameplayStateTree/StateTreeAiComponent.h>
#include <GameplayStateTree/StateTreeAiComponentSchema.generated.h>
#include <GameplayStateTree/StateTreeAiComponentSchema.h>
#include <GameplayStateTree/StateTreeComponent.generated.h>
#include <GameplayStateTree/StateTreeComponent.h>
#include <GameplayStateTree/StateTreeComponentSchema.generated.h>
#include <GameplayStateTree/StateTreeComponentSchema.h>
#include <Object/ObjectRegistry.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeStartParameters.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// Actor에서 StateTree를 돌리는 컴포넌트의 실행 몫이다(UE StateTreeComponent.cpp — Docs/Design/
// StateTree 12.6절). gameplay task owner의 답은 StateTreeComponentGameplayTasks.cpp에 있다.
namespace rocks {

StateTreeComponent::StateTreeComponent(Allocator& allocator) noexcept
    : BrainComponent(allocator), runStatusChanged(allocator), linkedTrees_(allocator),
      waker_(*this), data_(allocator) {
    // Tick은 ApplySchedule이 켜고 끈다.
    PrimaryTick().tick = true;
    static_cast<void>(SetTickEnabled(false));
    data_.SetTickScheduler(&waker_);
}

StateTreeComponent::~StateTreeComponent() noexcept = default;

TypeId StateTreeComponent::SchemaType() const noexcept {
    return TypeIdOf<StateTreeComponentSchema>();
}

TypeId StateTreeAiComponent::SchemaType() const noexcept {
    return TypeIdOf<StateTreeAiComponentSchema>();
}

// --- tree ---

bool StateTreeComponent::IsSchemaCompatible(const StateTreeTemplate& templ) const noexcept {
    World& world = GetWorld();
    const auto schema = world.Objects().AcquireRegisteredType(world.Access(), templ.SchemaType());
    return schema && schema.Value().IsA(TypeIdOf<StateTreeComponentSchema>());
}

Result<void>
StateTreeComponent::SetStateTree(SharedPtr<const StateTreeTemplate> templ,
                                 Span<const SharedPtr<const StateTreeTemplate>> linked) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 바꾸면 도는 노드의 instance가 사라진다.
    if (RunStatus() == StateTreeRunStatus::Running || IsUpdating()) {
        Log::Warning(LogGameplayStateTree,
                     "State Tree ({Asset}) of actor {Owner} is running and can't be changed",
                     data_.Template()->AssetName(), GetWorld().GetEntityId(GetOwner()));
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (templ && !IsSchemaCompatible(*templ)) {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) can't run on actor {Owner} because its schema is not a "
                   "component schema",
                   templ->AssetName(), GetWorld().GetEntityId(GetOwner()));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<SharedPtr<const StateTreeTemplate>> kept(linkedTrees_.GetAllocator());
    for (const SharedPtr<const StateTreeTemplate>& item : linked) {
        if (!item) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = kept.TryPushBack(item); !added) {
            return added;
        }
    }

    tree_ = Move(templ);
    linkedTrees_ = Move(kept);
    data_.Reset();
    return Result<void>::Success();
}

bool StateTreeComponent::PrepareData() noexcept {
    if (access_ && data_.Template() != nullptr) {
        return true;
    }

    Result<void> prepared = Result<void>::Success();
    if (!access_) {
        auto made = UniquePtr<StateTreeWorldAccess>::TryMake(linkedTrees_.GetAllocator(),
                                                             GetWorld(), GetOwner());
        if (made) {
            access_ = Move(made.Value());
        } else {
            prepared = Result<void>::Failure(made.Error());
        }
    }

    if (prepared) {
        prepared = data_.Initialize(tree_);
    }

    for (usize index = 0; prepared && index < linkedTrees_.Size(); ++index) {
        prepared = data_.AddLinkedTemplate(linkedTrees_[index]);
    }

    if (!prepared) {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) of actor {Owner} can't be prepared: {Error}",
                   tree_->AssetName(), GetWorld().GetEntityId(GetOwner()),
                   ErrorCodeName(prepared.Error()));
        data_.Reset();
        return false;
    }

    return true;
}

uint64 StateTreeComponent::NextRandomSeed() noexcept {
    World& world = GetWorld();
    String name(linkedTrees_.GetAllocator());
    if (auto named = world.Objects().GetName(world.Access(), Handle(), name); !named) {
        Log::Warning(LogGameplayStateTree,
                     "State Tree ({Asset}) random seed can't use the component name: {Error}",
                     tree_->AssetName(), ErrorCodeName(named.Error()));
    }

    const uint64 owner = Hash<Guid>{}(world.GetEntityId(GetOwner()));
    return HashCombine(HashCombine(owner, HashStringBytes(name.View())), ++startCount_);
}

// --- 시작과 멈춤 ---

void StateTreeComponent::StartLogic() noexcept {
    StartTree();
}

void StateTreeComponent::RestartLogic() noexcept {
    StartTree();
}

void StateTreeComponent::StartTree() noexcept {
    if (!tree_ || !HasWorld()) {
        return;
    }

    if (ending_) {
        Log::Warning(LogGameplayStateTree,
                     "State Tree ({Asset}) is not started because its component is leaving the "
                     "world",
                     tree_->AssetName());
        return;
    }

    if (IsUpdating()) {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) can't be started from inside its own update",
                   tree_->AssetName());
        return;
    }

    if (!PrepareData()) {
        return;
    }

    const StateTreeRunStatus previous = RunStatus();
    StateTreeRunStatus current = StateTreeRunStatus::Unset;
    {
        StateTreeActorContext actor(*access_, AiOwner());
        StateTreeExecutionContext context(data_, GetWorld().Tags());
        if (!actor.Apply(context, true)) {
            Log::Warning(LogGameplayStateTree,
                         "State Tree ({Asset}) of actor {Owner} is not started", tree_->AssetName(),
                         GetWorld().GetEntityId(GetOwner()));
            SuspendTick();
            return;
        }

        controlledActor_ = actor.ControlledActor();
        lastUpdateSeconds_ = GameTimeSeconds();
        carriedSeconds_ = 0.0;
        StateTreeStartParameters parameters;
        parameters.randomSeed = NextRandomSeed();
        // 들어가는 노드가 부른 StopLogic과 SendStateTreeEvent도 들어야 한다.
        const bool wasStopping = stopPending_;
        running_ = true;
        stopPending_ = false;
        current = context.Start(parameters);
        if (current != StateTreeRunStatus::Running && RunStatus() == StateTreeRunStatus::Running) {
            // 거부해 앞의 실행이 그대로 남았다. 멈추기로 한 것이면 멈춘다.
            stopPending_ = stopPending_ || wasStopping;
        }

        current = FinishUpdate(context, current);
    }

    DiscardUnexitedRun();
    NotifyStatus(previous, current);
}

StateTreeRunStatus StateTreeComponent::FinishUpdate(StateTreeExecutionContext& context,
                                                    StateTreeRunStatus result) noexcept {
    // 필수 외부 data가 사라져 거부한 갱신은 실행을 그대로 두므로 결과가 아니라 상태로 본다.
    running_ = RunStatus() == StateTreeRunStatus::Running;
    if (stopPending_) {
        stopPending_ = false;
        if (running_) {
            running_ = false;
            access_->BeginExit(controlledActor_);
            static_cast<void>(context.Stop());
            access_->EndExit();
            result = StateTreeRunStatus::Stopped;
        }
    }

    if (!running_) {
        DisableTick();
        return result;
    }

    if (result != StateTreeRunStatus::Running) {
        Log::Warning(LogGameplayStateTree,
                     "State Tree ({Asset}) of actor {Owner} lost its context data and is not "
                     "updated",
                     tree_->AssetName(), GetWorld().GetEntityId(GetOwner()));
        DisableTick();
        return StateTreeRunStatus::Running;
    }

    ApplySchedule(context.NextScheduledTick());
    return result;
}

void StateTreeComponent::StopLogic(StringView reason) noexcept {
    if (!running_ && !stopPending_) {
        return;
    }

    Log::Debug(LogGameplayStateTree, "Stopping State Tree ({Asset}): {Reason}", tree_->AssetName(),
               reason);
    running_ = false;
    if (!IsUpdating()) {
        StopNow();
        return;
    }

    // Start나 Tick이면 그 끝에 FinishUpdate가, 약한 문맥이 일하는 중이면 다음 Tick이 멈춘다.
    stopPending_ = true;
    ApplySchedule(StateTreeScheduledTick::NextFrame(StateTreeTickReason::StopRequest));
}

void StateTreeComponent::StopNow() noexcept {
    const StateTreeRunStatus previous = RunStatus();
    stopPending_ = false;
    DisableTick();
    // 파괴를 기다리는 주인도, 놓은 Pawn도 나가는 노드에는 있는 것이다.
    access_->BeginExit(controlledActor_);
    {
        StateTreeActorContext actor(*access_, AiOwner());
        StateTreeExecutionContext context(data_, GetWorld().Tags());
        if (actor.Apply(context, false)) {
            static_cast<void>(context.Stop());
        }
    }

    access_->EndExit();
    DiscardUnexitedRun();
    NotifyStatus(previous, StateTreeRunStatus::Stopped);
}

void StateTreeComponent::DiscardUnexitedRun() noexcept {
    if (running_ || RunStatus() != StateTreeRunStatus::Running) {
        return;
    }

    Log::Warning(LogGameplayStateTree,
                 "State Tree ({Asset}) of actor {Owner} is stopped without exiting its states "
                 "because its context data is gone",
                 tree_->AssetName(), GetWorld().GetEntityId(GetOwner()));
    data_.Reset();
}

void StateTreeComponent::Cleanup() noexcept {
    StopLogic("Cleanup");
}

void StateTreeComponent::PauseLogic(StringView reason) noexcept {
    Log::Debug(LogGameplayStateTree, "Pausing State Tree updates: {Reason}", reason);
    paused_ = true;
    if (!NeedsTick()) {
        DisableTick();
    }
}

AiLogicResuming StateTreeComponent::ResumeLogic(StringView reason) noexcept {
    // 다시 시작했으면 RestartLogic이 이미 돌렸다. 일시정지가 풀리지 않아 Tick만 꺼져 있다.
    const AiLogicResuming resumed = BrainComponent::ResumeLogic(reason);
    paused_ = false;
    if (running_) {
        const StateTreeExecutionContext context(data_, GetWorld().Tags());
        ApplySchedule(context.NextScheduledTick());
    }

    return resumed;
}

void StateTreeComponent::NotifyStatus(StateTreeRunStatus previous,
                                      StateTreeRunStatus current) noexcept {
    if (previous != current) {
        World& world = GetWorld();
        runStatusChanged.Broadcast({world.Objects(), world.Access(), Handle()}, current);
    }
}

// --- event ---

bool StateTreeComponent::SendStateTreeEvent(tags::Tag tag, InstancedStruct<> payload,
                                            Name origin) noexcept {
    if (!running_) {
        Log::Warning(LogGameplayStateTree,
                     "State Tree event is dropped because the tree is not running");
        return false;
    }

    return StateTreeExecutionContext(data_, GetWorld().Tags())
        .SendEvent(tag, Move(payload), origin);
}

void StateTreeComponent::HandleMessage(const AiMessage& message) noexcept {
    if (!running_) {
        return;
    }

    BrainComponent::HandleMessage(message);
    ApplySchedule(StateTreeScheduledTick::NextFrame());
}

// --- 컴포넌트 수명 ---

Result<void> StateTreeComponent::OnRegister() noexcept {
    if (auto registered = BrainComponent::OnRegister(); !registered) {
        return registered;
    }

    ending_ = false;
    return Result<void>::Success();
}

void StateTreeComponent::OnEnable() noexcept {
    BrainComponent::OnEnable();
    StartClock();
}

void StateTreeComponent::OnDisable() noexcept {
    BrainComponent::OnDisable();
    StopClock();
}

void StateTreeComponent::OnTickEnabledChanged(bool enabled) noexcept {
    BrainComponent::OnTickEnabledChanged(enabled);
    if (enabled) {
        StartClock();
    } else {
        StopClock();
    }
}

void StateTreeComponent::OnStart() noexcept {
    // 그 전에 직접 시작했으면 그대로 둔다.
    if (startLogicAutomatically_ && !running_) {
        StartLogic();
    }
}

void StateTreeComponent::OnTick(const TickContext& tick) noexcept {
    if (!NeedsTick()) {
        Log::Warning(LogGameplayStateTree,
                     "State Tree component of actor {Owner} ticks while it is paused or not "
                     "running",
                     GetWorld().GetEntityId(GetOwner()));
        DisableTick();
        return;
    }

    if (stopPending_) {
        StopNow();
        return;
    }

    static_cast<void>(ProcessMessages());
    // 메시지를 받은 쪽이 멈추거나 재웠다.
    if (!NeedsTick()) {
        return;
    }

    const StateTreeRunStatus previous = RunStatus();
    StateTreeRunStatus current = StateTreeRunStatus::Unset;
    {
        StateTreeActorContext actor(*access_, AiOwner());
        StateTreeExecutionContext context(data_, GetWorld().Tags());
        if (!actor.Apply(context, false)) {
            Log::Warning(LogGameplayStateTree,
                         "State Tree ({Asset}) of actor {Owner} lost its context data and is not "
                         "updated",
                         tree_->AssetName(), GetWorld().GetEntityId(GetOwner()));
            SuspendTick();
            return;
        }

        controlledActor_ = actor.ControlledActor();
        // 간격을 바꾸면 World가 모은 시간이 사라지므로 게임 시각으로 잰다. 깨어난 frame에 바로
        // 돌면 그 frame의 시간이다.
        const double now = GameTimeSeconds();
        const double elapsed = math::Max(now - lastUpdateSeconds_, tick.deltaSeconds);
        lastUpdateSeconds_ = now;
        current = FinishUpdate(context, context.Tick(static_cast<float>(elapsed)));
    }

    DiscardUnexitedRun();
    NotifyStatus(previous, current);
}

void StateTreeComponent::OnDestroy(EndPlayReason reason) noexcept {
    // 멈춤을 들은 쪽이 다시 시작하면 나가지 못하고 버려진다.
    ending_ = true;
    StopLogic(EndPlayReasonName(reason));
}

void StateTreeComponent::OnUnregister() noexcept {
    ending_ = true;
    StopLogic("Unregister");
    // 약한 실행 문맥을 모두 끊은 뒤 그것이 빌린 World 접근을 놓는다.
    data_.Reset();
    access_.Reset();
}

// --- Tick 예약 ---

double StateTreeComponent::GameTimeSeconds() const noexcept {
    return GetWorld().Clock().GameTimeSeconds();
}

void StateTreeComponent::DisableTick() noexcept {
    if (IsTickEnabled()) {
        static_cast<void>(SetTickEnabled(false));
    }
}

void StateTreeComponent::SuspendTick() noexcept {
    if (!stopPending_) {
        DisableTick();
    }
}

void StateTreeComponent::StopClock() noexcept {
    if (!clockStopped_ && HasWorld()) {
        carriedSeconds_ = GameTimeSeconds() - lastUpdateSeconds_;
        clockStopped_ = true;
    }
}

void StateTreeComponent::StartClock() noexcept {
    if (clockStopped_ && HasWorld() && IsTickEnabled() && IsEnabled()) {
        lastUpdateSeconds_ = GameTimeSeconds() - carriedSeconds_;
        clockStopped_ = false;
    }
}

void StateTreeComponent::ApplySchedule(const StateTreeScheduledTick& next) noexcept {
    // 갱신 도중이나 일시정지 중에 온 메시지는 tree의 예약에 없다.
    const bool scheduled = IsStateTreeScheduledTickEnabled() && PendingMessageCount() == 0;
    if (!NeedsTick() || (scheduled && next.IsSleep())) {
        DisableTick();
        return;
    }

    if (GetWorld().IsPendingDestroy(Handle())) {
        return;
    }

    if (!IsTickEnabled()) {
        if (auto enabled = SetTickEnabled(true); !enabled) {
            Log::Warning(LogGameplayStateTree,
                         "State Tree ({Asset}) can't enable its tick: {Error}", tree_->AssetName(),
                         ErrorCodeName(enabled.Error()));
        }
    }

    // next는 마지막 갱신에서 센 것이라, 그 뒤 흐른 시간을 뺀다.
    const double interval =
        scheduled && next.IsAfter()
            ? math::Max(next.Seconds() - (GameTimeSeconds() - lastUpdateSeconds_), 0.0)
            : 0.0;
    // 간격이 있으면 같은 값이어도 지금부터 다시 센다.
    if (interval == 0.0 && tickInterval_ == 0.0) {
        return;
    }

    tickInterval_ = interval;
    if (auto applied = GetWorld().SetTickInterval(Handle(), interval); !applied) {
        Log::Warning(LogGameplayStateTree,
                     "State Tree ({Asset}) can't set its tick interval: {Error}",
                     tree_->AssetName(), ErrorCodeName(applied.Error()));
    }
}

} // namespace rocks
