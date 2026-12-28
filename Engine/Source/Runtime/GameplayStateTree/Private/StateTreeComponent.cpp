#include "GameplayStateTreeLog.h"
#include "GameplayStateTreeSettings.h"

#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <GameplayStateTree/StateTreeActorContext.h>
#include <GameplayStateTree/StateTreeAiComponent.generated.h>
#include <GameplayStateTree/StateTreeAiComponent.h>
#include <GameplayStateTree/StateTreeAiComponentSchema.generated.h>
#include <GameplayStateTree/StateTreeAiComponentSchema.h>
#include <GameplayStateTree/StateTreeComponent.generated.h>
#include <GameplayStateTree/StateTreeComponent.h>
#include <GameplayStateTree/StateTreeComponentSchema.generated.h>
#include <GameplayStateTree/StateTreeComponentSchema.h>
#include <GameplayStateTree/StateTreeDebugSubsystem.h>
#include <Object/ObjectRegistry.h>
#include <StateTree/Execution/DescribeStateTree.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeStartParameters.h>
#include <StateTree/Execution/StateTreeTickScheduler.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// Actor에서 StateTree를 돌리는 컴포넌트의 실행 몫이다(UE StateTreeComponent.cpp — Docs/Design/
// StateTree 12.6절). gameplay task owner의 답은 StateTreeComponentGameplayTasks.cpp에 있다.
namespace rocks {

// UE FStateTreeComponentExecutionExtension이다.
class StateTreeComponent::TickWaker final : public StateTreeTickScheduler {
public:
    explicit TickWaker(StateTreeComponent& owner) noexcept : owner_(owner) {
    }

    void ScheduleNextTick(StateTreeTickReason reason) noexcept override {
        owner_.ApplySchedule(StateTreeScheduledTick::NextFrame(reason));
    }

private:
    StateTreeComponent& owner_;
};

StateTreeComponent::StateTreeComponent(Allocator& allocator) noexcept
    : BrainComponent(allocator), runStatusChanged(allocator), stateTree_(allocator),
      linkedStateTreeOverrides_(allocator), linkedTrees_(allocator), nextLinkedTrees_(allocator),
      overrideTrees_(allocator), data_(allocator) {
    // Tick은 ApplySchedule이 켜고 끈다.
    PrimaryTick().tick = true;
    static_cast<void>(SetTickEnabled(false));
}

StateTreeComponent::~StateTreeComponent() noexcept = default;

TypeId StateTreeComponent::SchemaType() const noexcept {
    return TypeIdOf<StateTreeComponentSchema>();
}

TypeId StateTreeAiComponent::SchemaType() const noexcept {
    return TypeIdOf<StateTreeAiComponentSchema>();
}

// --- tree ---

bool StateTreeComponent::CheckSchema(const StateTreeTemplate& templ) const noexcept {
    World& world = GetWorld();
    const auto schema = world.Objects().AcquireRegisteredType(world.Access(), templ.SchemaType());
    if (schema && schema.Value().IsA(TypeIdOf<StateTreeComponentSchema>())) {
        return true;
    }

    Log::Error(LogGameplayStateTree,
               "State Tree ({Asset}) can't run on actor {Owner} because its schema is not a "
               "component schema",
               templ.AssetName(), world.GetEntityId(GetOwner()));
    return false;
}

bool StateTreeComponent::CanChangeTree() const noexcept {
    // 바꾸면 도는 노드의 instance가 사라진다.
    if (RunStatus() != StateTreeRunStatus::Running && !IsUpdating()) {
        return true;
    }

    Log::Warning(LogGameplayStateTree,
                 "State Tree ({Asset}) of actor {Owner} is running and can't be changed",
                 data_.Template()->AssetName(), GetWorld().GetEntityId(GetOwner()));
    return false;
}

Result<void>
StateTreeComponent::SetStateTree(SharedPtr<const StateTreeTemplate> templ,
                                 Span<const SharedPtr<const StateTreeTemplate>> linked) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (writingTree_ || !CanChangeTree()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (templ && !CheckSchema(*templ)) {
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

    if (auto written = WriteStateTree(StateTreeSoftReference(linkedTrees_.GetAllocator()));
        !written) {
        return written;
    }

    ReleaseSlot(ComponentStateTreeAssetSlot);
    ClearTree();
    tree_ = Move(templ);
    linkedTrees_ = Move(kept);
    StartIfWaiting();
    return Result<void>::Success();
}

bool StateTreeComponent::PrepareData() noexcept {
    if (access_ && data_.Template() != nullptr) {
        // 앞에서 넣지 못한 표가 있으면 다시 넣는다. 옛 표로 시작하지 않는다.
        return overridesApplied_ || AreOverridesPending() || ApplyOverrides();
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

    if (prepared && !waker_) {
        auto made = UniquePtr<TickWaker>::TryMake(linkedTrees_.GetAllocator(), *this);
        if (made) {
            waker_ = Move(made.Value());
            data_.SetTickScheduler(waker_.Get());
        } else {
            prepared = Result<void>::Failure(made.Error());
        }
    }

    if (prepared) {
        prepared = data_.Initialize(tree_);
    }

    if (prepared) {
        prepared = FillOverrides();
    }

    if (prepared) {
        prepared = MakeParameters();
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
    if (!HasWorld()) {
        return;
    }

    if (ending_) {
        if (tree_) {
            Log::Warning(LogGameplayStateTree,
                         "State Tree ({Asset}) is not started because its component is leaving the "
                         "world",
                         tree_->AssetName());
        }

        return;
    }

    // 로드를 기다리는 중이어도 노드가 부른 것은 거부한다.
    if (IsUpdating()) {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) can't be started from inside its own update",
                   data_.Template()->AssetName());
        return;
    }

    if (writingTree_) {
        startWaitsForLoad_ = true;
        return;
    }

    // 미룬 멈춤을 먼저 끝내야 편집했거나 다시 저장된 tree로 바꿀 수 있다.
    if ((treeEdited_ || nextTree_) && stopPending_) {
        StopNow();
        if (running_) {
            // 멈춤을 들은 쪽이 이미 다시 시작했다.
            return;
        }
    }

    // 편집한 뒤 아직 다시 로드하지 않은 것으로 시작하지 않는다.
    if (treeEdited_ && !running_) {
        ReloadEditedTree();
    }

    if (overridesEdited_) {
        ReloadEditedOverrides();
    }

    // 도는 중의 다시 시작은 지금 가진 것으로 한다.
    startWaitsForLoad_ = !running_ && (IsLoadPending() || WillLoad());
    if (startWaitsForLoad_) {
        Log::Info(LogGameplayStateTree, "State Tree start of actor {Owner} waits for its assets",
                  GetWorld().GetEntityId(GetOwner()));
        return;
    }

    if (!running_) {
        UseNextTree();
    }

    if (!tree_) {
        return;
    }

    if (!PrepareData()) {
        return;
    }

    StateTreeDebugSubsystem::Attach(GetWorld(), data_, debugListeners_);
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
        parameters.globalParameters = parameters_.IsEmpty() ? nullptr : &parameters_;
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

Result<void> StateTreeComponent::DescribeLogic(String& out) const noexcept {
    StringBuilder<> text(linkedTrees_.GetAllocator());
    if (paused_) {
        text.Append("Paused\n");
    }

    if (IsLoadPending()) {
        text.Append("Loading\n");
    }

    if (data_.Template() == nullptr && tree_) {
        // 시작 전이라 실행 data가 아직 없다.
        text.AppendFormat("Status: Not running\nState tree: {}\n", tree_->AssetName());
    } else {
        DescribeStateTree(data_, text);
    }

    if (auto built = text.Status(); !built) {
        return built;
    }

    return out.TryAppend(text.View());
}

void StateTreeComponent::StopLogic(StringView reason) noexcept {
    startWaitsForLoad_ = false;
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
    StateTreeDebugSubsystem::Attach(GetWorld(), data_, debugListeners_);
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

    StateTreeDebugSubsystem::Attach(GetWorld(), data_, debugListeners_);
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
    // 지금 값을 로드하므로 앞의 편집은 끝난 것이다.
    treeEdited_ = false;
    treeReloadWaits_ = false;
    overridesEdited_ = false;
    RequestAsset(ComponentStateTreeAssetSlot, stateTree_.asset);
    RequestOverrides();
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
    if (running_) {
        // 직접 시작한 것은 그대로 둔다. Actor가 다른 로드를 기다린 시간은 tree의 시간이 아니다.
        lastUpdateSeconds_ = GameTimeSeconds();
        carriedSeconds_ = 0.0;
    } else if (startLogicAutomatically_ || startWaitsForLoad_) {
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

    StateTreeDebugSubsystem::Attach(GetWorld(), data_, debugListeners_);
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
    ReleaseSlot(ComponentStateTreeAssetSlot);
    ReleaseOverrides();
    if (!stateTree_.asset.IsNull() || treeFromAsset_) {
        // 다시 등록하면 새로 로드한다. 코드가 둔 tree만 남긴다.
        ClearTree();
    }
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
