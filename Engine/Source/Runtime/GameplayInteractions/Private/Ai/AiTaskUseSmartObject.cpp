#include "../GameplayInteractionsLog.h"

#include <Ai/AiOptionFlag.h>
#include <Ai/Tasks/AiTaskMoveTo.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/AiMoveRequest.h>
#include <Gameplay/Ai/AiRequestId.h>
#include <Gameplay/Ai/AiTaskPriority.h>
#include <Gameplay/Ai/PathFollowingTypes.h>
#include <GameplayInteractions/Ai/AiTaskUseSmartObject.h>
#include <GameplayInteractions/InteractionSetup.h>
#include <GameplayInteractions/StateTreeInteractionBehavior.generated.h>
#include <SmartObjects/SmartObjectEntranceRequest.h>
#include <SmartObjects/SmartObjectEntranceResult.h>
#include <SmartObjects/SmartObjectLocationType.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// 자리로 가서 쓰는 AI task다(UE AITask_UseGameplayInteraction.cpp — Docs/Design/SmartObject 6.3절).
namespace rocks {

namespace {

// claim이 아직 유효하면 푼다.
void ReleaseSmartObjectClaim(World& world, const SmartObjectClaimHandle& claim) noexcept {
    auto* const objects = world.GetSubsystem<SmartObjectSubsystem>();
    if (objects != nullptr && objects->IsClaimValid(claim)) {
        static_cast<void>(objects->ReleaseSlot(claim));
    }
}

} // namespace

Result<SharedPtr<AiTaskUseSmartObject>>
AiTaskUseSmartObject::UseSmartObject(World& world, ObjectHandle controller,
                                     const UseSmartObjectSetup& setup) noexcept {
    auto made = NewAiTask<AiTaskUseSmartObject>(world, controller, ObjectHandle{},
                                                AiTaskPriority::High, rocks::Name());
    if (!made) {
        ReleaseSmartObjectClaim(world, setup.claim);
        return made;
    }

    if (auto ready = made.Value()->SetUp(setup); !ready) {
        ReleaseSmartObjectClaim(world, setup.claim);
        return Result<SharedPtr<AiTaskUseSmartObject>>::Failure(ready.Error());
    }

    return made;
}

AiTaskUseSmartObject::AiTaskUseSmartObject(Allocator& allocator) noexcept
    : AiTask(allocator), moveToFailed(allocator), succeeded(allocator), failed(allocator),
      finished(allocator), runner_(allocator) {
    SetTickingTask(true);
}

AiTaskUseSmartObject::~AiTaskUseSmartObject() noexcept {
    // 활성화하지 않고 버린 task는 OnDestroy가 오지 않는다. component가 연결을 끊은 task는 이미
    // 끝났거나 World가 사라졌을 수 있다.
    if (!IsFinished() && HasWorld()) {
        ReleaseClaim();
    }
}

Result<void> AiTaskUseSmartObject::SetUp(const UseSmartObjectSetup& setup) noexcept {
    if (ownsClaim_ || IsActive() || IsPaused() || IsFinished()) {
        Log::Error(LogGameplayInteractions, "{Task} can only be set up once, before it is started",
                   DebugName());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // component가 없는 owner로도 InitTask는 성공하지만 그런 task는 시작할 수 없다.
    const auto* const objects =
        HasWorld() ? GetWorld().GetSubsystem<SmartObjectSubsystem>() : nullptr;
    if (objects == nullptr) {
        Log::Error(LogGameplayInteractions,
                   "{Task} needs a controller with a gameplay tasks component and a world with "
                   "smart objects",
                   DebugName());
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!objects->IsClaimValid(setup.claim)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    setup_ = setup;
    smartObjectWorld_ = &GetWorld();
    ownsClaim_ = true;
    if (setup_.lockAiLogic) {
        RequestAiLogicLocking();
    }

    return Result<void>::Success();
}

SmartObjectSubsystem* AiTaskUseSmartObject::Objects() const noexcept {
    return smartObjectWorld_ != nullptr ? smartObjectWorld_->GetSubsystem<SmartObjectSubsystem>()
                                        : nullptr;
}

ObjectHandle AiTaskUseSmartObject::User() const noexcept {
    const auto pawn = smartObjectWorld_->With<rocks::AiController>(
        OwnerController(),
        [](rocks::AiController& controller) noexcept { return controller.PawnHandle(); });
    return pawn && !pawn.Value().IsNull() ? pawn.Value() : OwnerController();
}

void AiTaskUseSmartObject::Activate() noexcept {
    AiTask::Activate();
    if (!ownsClaim_) {
        Log::Error(LogGameplayInteractions, "{Task} is started without a claimed slot",
                   DebugName());
        Conclude(StateTreeRunStatus::Failed);
        return;
    }

    SmartObjectSubsystem* const objects = Objects();
    const WeakPtr<GameplayTask> weak = WeakFromThis();
    const bool watched =
        objects != nullptr &&
        objects
            ->SetSlotInvalidated(
                setup_.claim,
                SmartObjectSubsystem::InvalidatedDelegate::CreateLambda(
                    [weak](const SmartObjectClaimHandle&, SmartObjectSlotState) noexcept {
                        if (const SharedPtr<GameplayTask> task = weak.Lock()) {
                            static_cast<AiTaskUseSmartObject*>(task.Get())
                                ->Abort(InteractionAbortReason::SlotInvalidated);
                        }
                    }))
            .IsOk();
    if (!watched) {
        // 기다리는 동안 자리가 없어졌거나 빼앗겼다.
        Abort(InteractionAbortReason::SlotInvalidated);
        return;
    }

    if (setup_.moveTo == SmartObjectMoveTarget::None) {
        StartInteraction();
    } else {
        StartMove();
    }
}

Result<Vec3d> AiTaskUseSmartObject::FindDestination() noexcept {
    SmartObjectSubsystem* const objects = Objects();
    if (objects == nullptr) {
        return Result<Vec3d>::Failure(ErrorCode::NotReady);
    }

    if (setup_.moveTo == SmartObjectMoveTarget::Slot) {
        const auto place = objects->SlotTransform(setup_.claim.slot);
        return place ? Result<Vec3d>::Success(place.Value().translation)
                     : Result<Vec3d>::Failure(place.Error());
    }

    const ObjectHandle user = User();
    const auto location = smartObjectWorld_->With<Actor>(
        user, [](Actor& actor) noexcept { return actor.ActorLocation(); });
    if (!location) {
        return Result<Vec3d>::Failure(location.Error());
    }

    SmartObjectEntranceRequest request = setup_.entrance;
    request.user = user;
    request.searchLocation = location.Value();
    request.locationType = SmartObjectLocationType::Entry;
    const auto entrance = objects->FindEntrance(setup_.claim.slot, request);
    if (!entrance) {
        return Result<Vec3d>::Failure(entrance.Error());
    }

    // 자리 자신은 들어온 입구가 아니다.
    if (!entrance.Value().entrance.IsSlotItself()) {
        entrance_ = entrance.Value().entrance;
    }

    return Result<Vec3d>::Success(entrance.Value().location.location);
}

void AiTaskUseSmartObject::StartMove() noexcept {
    const auto destination = FindDestination();
    if (!destination) {
        Log::Warning(LogGameplayInteractions, "{Task} can't find a way to its slot: {Error}",
                     DebugName(), ErrorCodeName(destination.Error()));
        moveFailed_ = true;
        Conclude(StateTreeRunStatus::Failed);
        return;
    }

    auto made = AiTaskMoveTo::AiMoveTo(*smartObjectWorld_, OwnerController(), destination.Value(),
                                       ObjectHandle{}, AiMoveRequest::DefaultAcceptanceRadius,
                                       AiOptionFlag::Default, AiOptionFlag::Disable, true,
                                       setup_.lockAiLogic);
    if (!made) {
        Log::Error(LogGameplayInteractions, "{Task} can't move to its slot: {Error}", DebugName(),
                   ErrorCodeName(made.Error()));
        moveFailed_ = true;
        Conclude(StateTreeRunStatus::Failed);
        return;
    }

    // 시작하는 중에 끝날 수 있으므로 먼저 둔다.
    const SharedPtr<AiTaskMoveTo> move = Move(made.Value());
    move_ = move;
    const WeakPtr<GameplayTask> weak = WeakFromThis();
    // 구독하지 못하면 다음 Tick이 끝을 본다.
    static_cast<void>(
        move->moveTaskFinished.TryAddLambda([weak](PathFollowingResultCode, ObjectHandle) noexcept {
            if (const SharedPtr<GameplayTask> task = weak.Lock()) {
                static_cast<AiTaskUseSmartObject*>(task.Get())->ContinueAfterMove();
            }
        }));
    move->ReadyForActivation();
}

void AiTaskUseSmartObject::ContinueAfterMove() noexcept {
    // 멈춘 동안 끝난 이동은 다시 시작한 뒤의 Tick이 본다.
    if (IsEnding() || !IsActive() || !move_ || !move_->IsFinished()) {
        return;
    }

    const SharedPtr<AiTaskMoveTo> move = Move(move_);
    if (move->WasMoveSuccessful()) {
        StartInteraction();
        return;
    }

    moveFailed_ = true;
    Conclude(StateTreeRunStatus::Failed);
}

void AiTaskUseSmartObject::StartInteraction() noexcept {
    SmartObjectSubsystem* const objects = Objects();
    if (objects == nullptr) {
        Conclude(StateTreeRunStatus::Failed);
        return;
    }

    auto occupied = objects->OccupySlot(setup_.claim, TypeIdOf<StateTreeInteractionBehavior>());
    // 점유 event를 받은 쪽이 끝냈을 수 있다.
    if (IsEnding()) {
        return;
    }

    if (!occupied) {
        Log::Warning(LogGameplayInteractions, "{Task} can't use its slot: {Error}", DebugName(),
                     ErrorCodeName(occupied.Error()));
        Conclude(StateTreeRunStatus::Failed);
        return;
    }

    InteractionSetup interaction;
    interaction.user = User();
    interaction.claim = setup_.claim;
    interaction.entrance = entrance_;
    interaction.occupancy = Move(occupied.Value());
    const WeakPtr<GameplayTask> weak = WeakFromThis();
    const auto status =
        runner_.Activate(*smartObjectWorld_, interaction,
                         InteractionRunner::StoppedDelegate::CreateLambda([weak]() noexcept {
                             if (const SharedPtr<GameplayTask> task = weak.Lock()) {
                                 static_cast<AiTaskUseSmartObject*>(task.Get())
                                     ->Conclude(StateTreeRunStatus::Stopped);
                             }
                         }));
    if (!status) {
        Log::Warning(LogGameplayInteractions, "{Task} can't start its interaction: {Error}",
                     DebugName(), ErrorCodeName(status.Error()));
        Conclude(StateTreeRunStatus::Failed);
    } else if (status.Value() != StateTreeRunStatus::Running) {
        Conclude(status.Value());
    }
}

void AiTaskUseSmartObject::TickTask(float deltaSeconds) noexcept {
    if (move_) {
        ContinueAfterMove();
        return;
    }

    if (!runner_.IsActive()) {
        return;
    }

    const auto status = runner_.Tick(deltaSeconds);
    if (!status) {
        Log::Error(LogGameplayInteractions, "{Task} can't update its interaction: {Error}",
                   DebugName(), ErrorCodeName(status.Error()));
        Conclude(StateTreeRunStatus::Failed);
    } else if (status.Value() != StateTreeRunStatus::Running) {
        Conclude(status.Value());
    }
}

void AiTaskUseSmartObject::Conclude(StateTreeRunStatus status) noexcept {
    concluded_ = true;
    runStatus_ = status;
    if (abortReason_ == InteractionAbortReason::None) {
        // 객체나 사용자가 없어져서 스스로 멈췄을 수 있다.
        abortReason_ = runner_.AbortReason();
    }

    if (pendingEnd_) {
        // component가 그동안 연결을 끊었으면 EndTask는 OnDestroy를 부르지 않는다.
        Finish(HasOwnerFinished());
        return;
    }

    EndTask();
}

void AiTaskUseSmartObject::RequestAbort() noexcept {
    Abort(InteractionAbortReason::External);
}

void AiTaskUseSmartObject::Abort(InteractionAbortReason reason) noexcept {
    if (IsEnding()) {
        return;
    }

    if (abortReason_ == InteractionAbortReason::None) {
        abortReason_ = reason;
    }

    EndTask();
}

void AiTaskUseSmartObject::OnDestroy(bool ownerFinished) noexcept {
    if (ending_) {
        return;
    }

    if (!concluded_ && abortReason_ == InteractionAbortReason::None) {
        abortReason_ = InteractionAbortReason::External;
    }

    if (runner_.IsActive() && runner_.IsUpdating()) {
        // tree의 콜백 안이다. 이 갱신이 끝나면 Conclude가 다시 부른다.
        pendingEnd_ = SharedFromThis();
        static_cast<void>(runner_.Deactivate(abortReason_));
        return;
    }

    Finish(ownerFinished || HasOwnerFinished());
}

void AiTaskUseSmartObject::Finish(bool ownerFinished) noexcept {
    const SharedPtr<GameplayTask> keepAlive = SharedFromThis();
    pendingEnd_.Reset();
    ending_ = true;
    // 나가는 노드가 자리를 쓰므로 비우기 전에 멈춘다.
    static_cast<void>(runner_.Deactivate(abortReason_));
    successful_ =
        runStatus_ == StateTreeRunStatus::Succeeded && abortReason_ == InteractionAbortReason::None;
    if (const SharedPtr<AiTaskMoveTo> move = Move(move_)) {
        move->ExternalCancel();
    }

    ReleaseClaim();
    // 기반이 behavior tree 노드에 바로 알리므로 결과와 자리를 먼저 정했다.
    AiTask::OnDestroy(ownerFinished);
    if (moveFailed_ && abortReason_ == InteractionAbortReason::None) {
        moveToFailed.Broadcast();
    }

    if (successful_) {
        succeeded.Broadcast();
    } else {
        failed.Broadcast();
    }

    finished.Broadcast();
}

void AiTaskUseSmartObject::ReleaseClaim() noexcept {
    if (!ownsClaim_) {
        return;
    }

    ownsClaim_ = false;
    ReleaseSmartObjectClaim(*smartObjectWorld_, setup_.claim);
}

void AiTaskUseSmartObject::Pause() noexcept {
    if (move_ && move_->IsActive() && move_->MoveRequestId().IsValid()) {
        const AiRequestId id = move_->MoveRequestId();
        static_cast<void>(smartObjectWorld_->With<rocks::AiController>(
            OwnerController(), [id](rocks::AiController& controller) noexcept {
                static_cast<void>(controller.PauseMove(id));
            }));
    }

    AiTask::Pause();
}

void AiTaskUseSmartObject::Resume() noexcept {
    AiTask::Resume();
    // 이동 task가 스스로 멈춰 있으면 그 task가 이어서 한다.
    const SharedPtr<AiTaskMoveTo> move = move_;
    if (!move || !move->IsActive()) {
        return;
    }

    const AiRequestId id = move->MoveRequestId();
    const auto resumed = smartObjectWorld_->With<rocks::AiController>(
        OwnerController(), [id](rocks::AiController& controller) noexcept {
            return id.IsValid() && controller.ResumeMove(id);
        });
    if (resumed && !resumed.Value()) {
        move->ConditionalPerformMove();
    }
}

} // namespace rocks
