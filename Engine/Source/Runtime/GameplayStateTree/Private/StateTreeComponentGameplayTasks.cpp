#include "GameplayStateTreeLog.h"

#include <Ai/Tasks/AiTask.h>
#include <GameplayStateTree/StateTreeComponent.generated.h>
#include <GameplayStateTree/StateTreeComponent.h>
#include <GameplayTasks/GameplayTask.h>
#include <GameplayTasks/GameplayTasksComponent.generated.h>
#include <GameplayTasks/GameplayTasksComponent.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/AiTaskPriority.h>
#include <World/World.h>

// StateTreeComponent가 gameplay task owner로 답하는 몫이다(UE UStateTreeComponent의
// IGameplayTaskOwnerInterface — Docs/Design/StateTree 12.6절).
namespace rocks {

namespace {

// 이 task를 가진 AI Controller다. AI task가 아니면 빈 handle이다.
ObjectHandle ControllerOf(const GameplayTask& task) noexcept {
    const AiTask* const aiTask = task.AsAiTask();
    return aiTask != nullptr ? aiTask->OwnerController() : ObjectHandle{};
}

ObjectHandle PawnOf(World& world, ObjectHandle controller) noexcept {
    const auto pawn = world.With<AiController>(
        controller, [](const AiController& value) noexcept { return value.PawnHandle(); });
    return pawn ? pawn.Value() : ObjectHandle{};
}

} // namespace

ObjectHandle
StateTreeComponent::GameplayTasksComponentFor(const GameplayTask& task) const noexcept {
    const ObjectHandle controller = ControllerOf(task);
    if (controller.IsNull()) {
        return task.TasksComponent();
    }

    const auto component = GetWorld().With<AiController>(
        controller, [](const AiController& value) noexcept { return value.TasksComponent(); });
    return component ? component.Value() : ObjectHandle{};
}

ObjectHandle StateTreeComponent::GameplayTaskOwnerActor(const GameplayTask* task) const noexcept {
    if (task == nullptr) {
        return AiOwner();
    }

    if (task->AsAiTask() != nullptr) {
        return ControllerOf(*task);
    }

    const auto owner = GetWorld().With<GameplayTasksComponent>(
        task->TasksComponent(), [task](const GameplayTasksComponent& component) noexcept {
            return component.GameplayTaskOwnerActor(task);
        });
    return owner ? owner.Value() : ObjectHandle{};
}

ObjectHandle StateTreeComponent::GameplayTaskAvatarActor(const GameplayTask* task) const noexcept {
    if (task == nullptr) {
        return PawnOf(GetWorld(), AiOwner());
    }

    if (task->AsAiTask() != nullptr) {
        return PawnOf(GetWorld(), ControllerOf(*task));
    }

    const auto avatar = GetWorld().With<GameplayTasksComponent>(
        task->TasksComponent(), [task](const GameplayTasksComponent& component) noexcept {
            return component.GameplayTaskAvatarActor(task);
        });
    return avatar ? avatar.Value() : ObjectHandle{};
}

uint8 StateTreeComponent::GameplayTaskDefaultPriority() const noexcept {
    return AiTaskPriority::AutonomousAi;
}

void StateTreeComponent::OnGameplayTaskInitialized(GameplayTask& task) noexcept {
    if (task.AsAiTask() != nullptr && ControllerOf(task).IsNull()) {
        Log::Error(LogGameplayStateTree, "AI task ({Task}) has no AI controller", task.DebugName());
    }
}

} // namespace rocks
