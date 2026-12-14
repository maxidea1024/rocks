#include <Ai/Tasks/AiTask.h>
#include <Core/Diagnostics/Log.h>
#include <GameplayTasks/GameplayTasksLog.h>
#include <GameplayTasks/IGameplayTaskOwner.generated.h>
#include <GameplayTasks/IGameplayTaskOwner.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/AiResources.h>
#include <Gameplay/Ai/AiTaskPriority.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Object/Interface.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// AI task다(UE UAITask — Docs/Design/AiRuntime 7.7절).
namespace rocks {

AiTask::AiTask(Allocator& allocator) noexcept : GameplayTask(allocator) {
    // UE 생성자 Priority = AutonomousAI(GameplayTask 기본 우선순위와 같다).
    static_assert(AiTaskPriority::AutonomousAi == GameplayTaskPriority::Default,
                  "AutonomousAi must stay the gameplay task default priority");
}

AiTask::~AiTask() noexcept = default;

bool AiTask::IsAiController(World& world, ObjectHandle object) noexcept {
    return !object.IsNull() && world.Resolve<rocks::AiController>(object).IsOk();
}

ObjectHandle AiTask::AiControllerForActor(World& world, ObjectHandle actor) noexcept {
    // UE GetAIControllerForActor(AITask.cpp:17).
    if (IsAiController(world, actor)) {
        return actor;
    }

    auto controller =
        world.With<Pawn>(actor, [](Pawn& pawn) noexcept { return pawn.ControllerHandle(); });
    if (!controller || !IsAiController(world, controller.Value())) {
        return ObjectHandle{};
    }

    return controller.Value();
}

Result<void> AiTask::InitAiTask(World& world, ObjectHandle aiController, ObjectHandle taskOwner,
                                uint8 priority) noexcept {
    // UE InitAITask(AITask.cpp:51).
    ownerController_ = aiController;
    if (auto initialized = InitTask(world, taskOwner, priority); !initialized) {
        return initialized;
    }

    if (priority == AiTaskPriority::AutonomousAi) {
        AddRequiredResource(AiResourceLogic);
    }

    return Result<void>::Success();
}

Result<void> AiTask::InitAiTask(World& world, ObjectHandle aiController,
                                ObjectHandle taskOwner) noexcept {
    // UE InitAITask(AITask.cpp:62) — owner의 기본 우선순위.
    if (taskOwner.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrow = world.Resolve<Object>(taskOwner);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto owner = ObjectCast<IGameplayTaskOwner>(borrow.Value());
    if (!owner || owner.Value() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint8 priority = owner.Value()->GameplayTaskDefaultPriority();
    return InitAiTask(world, aiController, taskOwner, priority);
}

void AiTask::RequestAiLogicLocking() noexcept {
    // UE RequestAILogicLocking(AITask.cpp:67).
    AddClaimedResource(AiResourceLogic);
}

void AiTask::Activate() noexcept {
    // UE Activate(AITask.cpp:33).
    GameplayTask::Activate();
    if (!ownerController_.IsNull()) {
        return;
    }

    const ObjectHandle ownerActor = OwnerActor();
    if (!ownerActor.IsNull()) {
        ownerController_ = AiControllerForActor(GetWorld(), ownerActor);
    }

    if (ownerController_.IsNull()) {
        Log::Error(LogGameplayTasks, "{Task} has no AI controller", DebugName());
    }
}

} // namespace rocks
