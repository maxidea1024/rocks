#include "GameplayInteractionsLog.h"

#include <Ai/Tasks/AiTask.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <GameplayInteractions/InteractionAbortContext.generated.h>
#include <GameplayInteractions/InteractionRunner.h>
#include <GameplayInteractions/InteractionSlotUser.generated.h>
#include <GameplayInteractions/InteractionSlotUser.h>
#include <GameplayInteractions/InteractionStateTreeSchema.h>
#include <GameplayInteractions/StateTreeInteractionRuntime.h>
#include <GameplayStateTree/StateTreeActorContext.h>
#include <GameplayStateTree/StateTreeDebugSubsystem.h>
#include <Object/ObjectRegistry.h>
#include <SmartObjects/SmartObjectClaimHandle.generated.h>
#include <SmartObjects/SmartObjectEntranceHandle.generated.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeStartParameters.h>
#include <World/World.h>

// 점유한 자리의 StateTree를 돌린다(UE GameplayInteractionContext.cpp — Docs/Design/SmartObject
// 6.2절).
namespace rocks {

namespace {

const StateTreeInteractionRuntime& InteractionOf(const InteractionSetup& setup) noexcept {
    // OccupySlot에 준 클래스가 StateTreeInteractionBehavior이므로 실행 형식이 정해져 있다.
    return static_cast<const StateTreeInteractionRuntime&>(*setup.occupancy.behavior);
}

} // namespace

InteractionRunner::InteractionRunner(Allocator& allocator) noexcept
    : allocator_(allocator), data_(allocator) {
    data_.SetTickScheduler(this);
}

InteractionRunner::~InteractionRunner() noexcept {
    if (IsRunning()) {
        Discard();
    }
}

Result<void> InteractionRunner::Prepare(World& world, const InteractionSetup& setup) noexcept {
    const auto* const objects = world.GetSubsystem<SmartObjectSubsystem>();
    if (objects == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!objects->IsClaimValid(setup.claim)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const ObjectHandle objectActor = objects->OwnerActor(setup.claim.slot.object);
    if (setup.occupancy.behavior == nullptr || setup.user.IsNull() || objectActor.IsNull()) {
        Log::Error(LogGameplayInteractions,
                   "An interaction needs an occupied slot, a user and a smart object with an "
                   "owner actor");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TypeRegistry& types = world.Objects().Types();
    auto claimType = types.AcquireValueType(TypeIdOf<SmartObjectClaimHandle>(), TypeKind::Struct);
    if (!claimType) {
        return Result<void>::Failure(claimType.Error());
    }

    auto entranceType =
        types.AcquireValueType(TypeIdOf<SmartObjectEntranceHandle>(), TypeKind::Struct);
    if (!entranceType) {
        return Result<void>::Failure(entranceType.Error());
    }

    auto abortType = types.AcquireValueType(TypeIdOf<InteractionAbortContext>(), TypeKind::Struct);
    if (!abortType) {
        return Result<void>::Failure(abortType.Error());
    }

    // 앞 실행의 약한 문맥이 무효가 된 뒤에 접근을 바꾼다.
    data_.Reset();
    auto access = UniquePtr<StateTreeWorldAccess>::TryMake(allocator_, world, setup.user);
    if (!access) {
        return Result<void>::Failure(access.Error());
    }

    const StateTreeInteractionRuntime& interaction = InteractionOf(setup);
    if (auto made = data_.Initialize(interaction.Tree()); !made) {
        return made;
    }

    if (auto linked = data_.SetLinkedTemplates(interaction.Templates()); !linked) {
        data_.Reset();
        return linked;
    }

    world_ = &world;
    setup_ = setup;
    objectActor_ = objectActor;
    abort_ = InteractionAbortContext{};
    claimType_ = Move(claimType.Value());
    entranceType_ = Move(entranceType.Value());
    abortType_ = Move(abortType.Value());
    access_ = Move(access.Value());
    return Result<void>::Success();
}

bool InteractionRunner::Apply(StateTreeActorContext& actor, StateTreeExecutionContext& context,
                              bool logErrors) noexcept {
    using Schema = InteractionStateTreeSchema;
    // 문맥 data가 더 있으므로 여기서는 아직 맞지 않는다.
    static_cast<void>(actor.Apply(context, false));
    static_cast<void>(actor.SetObject(context, Schema::SmartObjectActorName, objectActor_));
    static_cast<void>(actor.SetObject(context, Schema::AiControllerName,
                                      AiTask::AiControllerForActor(*world_, setup_.user)));
    static_cast<void>(context.SetContextDataByName(
        Schema::ClaimedHandleName, StateTreeDataView::Struct(claimType_, &setup_.claim)));
    static_cast<void>(context.SetContextDataByName(
        Schema::EntranceHandleName, StateTreeDataView::Struct(entranceType_, &setup_.entrance)));
    static_cast<void>(context.SetContextDataByName(Schema::AbortContextName,
                                                   StateTreeDataView::Struct(abortType_, &abort_)));
    if (context.AreContextDataViewsValid()) {
        return true;
    }

    if (logErrors) {
        for (const StateTreeDataDesc& desc : data_.Template()->ContextDataDescs()) {
            const StateTreeDataView view = context.ContextDataByName(desc.name);
            if (desc.requirement == StateTreeExternalDataRequirement::Required &&
                !view.IsCompatibleWith(desc)) {
                Log::Error(LogGameplayInteractions,
                           "Actor {User} can't run State Tree ({Asset}): its {Data} is {Found}",
                           world_->GetEntityId(setup_.user), data_.Template()->AssetName(),
                           desc.name, view.IsValid() ? view.Type()->Name() : StringView("missing"));
            }
        }
    }

    return false;
}

template <class Run>
StateTreeRunStatus InteractionRunner::Update(bool logErrors, Run&& run) noexcept {
    StateTreeDebugSubsystem::Attach(*world_, data_, debugListeners_);
    StateTreeActorContext actor(*access_, ObjectHandle{});
    StateTreeExecutionContext context(data_, world_->Tags());
    updating_ = &context;
    const StateTreeRunStatus status =
        Apply(actor, context, logErrors) ? run(context) : StateTreeRunStatus::Unset;
    updating_ = nullptr;
    access_->EndExit();
    return status;
}

Result<StateTreeRunStatus> InteractionRunner::Activate(World& world, const InteractionSetup& setup,
                                                       StoppedDelegate stopped) noexcept {
    using Output = Result<StateTreeRunStatus>;
    if (active_ || IsUpdating()) {
        Log::Error(LogGameplayInteractions,
                   "An interaction can't be activated again while it is running");
        return Output::Failure(ErrorCode::Busy);
    }

    if (auto prepared = Prepare(world, setup); !prepared) {
        return Output::Failure(prepared.Error());
    }

    if (auto written = WriteSlotUser(setup_.user); !written) {
        return Output::Failure(written.Error());
    }

    active_ = true;
    stopRequested_ = false;
    stopped_ = Move(stopped);
    const StateTreeRunStatus status =
        Update(true, [&](StateTreeExecutionContext& context) noexcept {
            const PropertyBag& globals = InteractionOf(setup_).Parameters();
            StateTreeStartParameters parameters;
            parameters.globalParameters = globals.IsEmpty() ? nullptr : &globals;
            // 같은 World를 같은 순서로 돌리면 같은 값이다.
            parameters.randomSeed =
                HashCombine(Hash<Guid>{}(world.GetEntityId(setup_.user)), setup_.claim.user.value);
            return context.Start(parameters);
        });
    if (status == StateTreeRunStatus::Unset) {
        static_cast<void>(Finish(StateTreeRunStatus::Failed));
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    return Output::Success(Finish(status));
}

Result<StateTreeRunStatus> InteractionRunner::Tick(float deltaSeconds) noexcept {
    using Output = Result<StateTreeRunStatus>;
    if (IsUpdating()) {
        Log::Error(LogGameplayInteractions, "An interaction can't be ticked while it is updating");
        return Output::Failure(ErrorCode::Busy);
    }

    if (!active_) {
        return Output::Failure(ErrorCode::NotReady);
    }

    const StateTreeRunStatus status =
        Update(false, [deltaSeconds](StateTreeExecutionContext& context) noexcept {
            return context.Tick(deltaSeconds);
        });
    // 도는 tree가 외부 data를 얻지 못해도 Failed다. 그대로 두면 끝나지 않는다.
    const bool lost = status == StateTreeRunStatus::Unset ||
                      (status != StateTreeRunStatus::Running && IsRunning() && !stopRequested_);
    if (!lost) {
        return Output::Success(Finish(status));
    }

    Log::Warning(LogGameplayInteractions,
                 "State Tree ({Asset}) of actor {User} lost data it needs and is stopped",
                 data_.Template()->AssetName(), world_->GetEntityId(setup_.user));
    SetReasonOfLostActor();
    StopNow();
    return Output::Success(Finish(StateTreeRunStatus::Failed));
}

void InteractionRunner::SetReasonOfLostActor() noexcept {
    if (abort_.reason != InteractionAbortReason::None) {
        return;
    }

    // Actor의 파괴는 프레임 끝에 반영되므로 자리의 무효화 알림보다 먼저 올 수 있다.
    if (!access_->IsValid(objectActor_)) {
        abort_.reason = InteractionAbortReason::SlotInvalidated;
    } else if (!access_->IsValid(setup_.user)) {
        abort_.reason = InteractionAbortReason::External;
    }
}

StateTreeRunStatus InteractionRunner::Finish(StateTreeRunStatus status) noexcept {
    if (IsRunning()) {
        if (!stopRequested_) {
            return StateTreeRunStatus::Running;
        }

        // 부탁한 멈춤을 tree가 받지 못했다.
        StopNow();
        status = StateTreeRunStatus::Stopped;
    }

    active_ = false;
    // 예약을 이미 풀었으면 값도 없다.
    static_cast<void>(WriteSlotUser(ObjectHandle{}));
    return status;
}

bool InteractionRunner::Deactivate(InteractionAbortReason reason) noexcept {
    if (!active_) {
        return true;
    }

    if (abort_.reason == InteractionAbortReason::None) {
        abort_.reason = reason;
    }

    stopRequested_ = true;
    if (updating_ != nullptr) {
        // 미룬 Stop은 이 갱신 안에서 상태를 나간다. 그때까지 없어지는 Actor도 보여야 한다.
        access_->BeginExit(objectActor_);
        static_cast<void>(updating_->Stop());
        return false;
    }

    if (IsUpdating()) {
        // 갱신 밖에서 온 콜백이다. OnExternalRunFinished가 멈춘다.
        return false;
    }

    StopNow();
    static_cast<void>(Finish(StateTreeRunStatus::Stopped));
    return true;
}

void InteractionRunner::StopNow() noexcept {
    if (IsRunning()) {
        // 파괴를 기다리는 사용자와 객체의 주인도 나가는 노드에는 있는 것이다.
        access_->BeginExit(objectActor_);
        static_cast<void>(Update(
            false, [](StateTreeExecutionContext& context) noexcept { return context.Stop(); }));
    }

    if (IsRunning()) {
        Discard();
    }
}

void InteractionRunner::OnExternalRunFinished() noexcept {
    if (!active_ || !stopRequested_ || updating_ != nullptr) {
        return;
    }

    StopNow();
    static_cast<void>(Finish(StateTreeRunStatus::Stopped));
    // 받는 쪽이 이 객체를 없앨 수 있다.
    const StoppedDelegate stopped = Move(stopped_);
    static_cast<void>(stopped.ExecuteIfBound());
}

bool InteractionRunner::SendEvent(const tags::Tag& tag, InstancedStruct<> payload,
                                  Name origin) noexcept {
    if (!active_) {
        return false;
    }

    StateTreeDebugSubsystem::Attach(*world_, data_, debugListeners_);
    StateTreeExecutionContext context(data_, world_->Tags());
    return context.SendEvent(tag, Move(payload), origin);
}

Result<void> InteractionRunner::WriteSlotUser(ObjectHandle user) noexcept {
    auto* const objects = world_->GetSubsystem<SmartObjectSubsystem>();
    if (objects == nullptr || !objects->IsClaimValid(setup_.claim)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    InstancedStruct<> data;
    // 값은 예약이 풀릴 때까지 자리에 남으므로 World의 allocator를 쓴다.
    ObjectRegistry& registry = world_->Objects();
    if (auto made = data.Emplace<InteractionSlotUser>(registry.Types(), registry.ObjectAllocator());
        !made) {
        return made;
    }

    data.Get<InteractionSlotUser>()->actor = WeakObjectRef<Actor>(user);
    return objects->SetSlotData(setup_.claim, Move(data));
}

void InteractionRunner::Discard() noexcept {
    Log::Warning(LogGameplayInteractions,
                 "State Tree ({Asset}) is stopped without exiting its states because its context "
                 "data or its owner is gone",
                 data_.Template()->AssetName());
    data_.Reset();
}

} // namespace rocks
