#include "../AiLog.h"
#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Core/Move.h>
#include <GameplayTasks/GameplayTask.h>
#include <GameplayTasks/GameplayTasksComponent.generated.h>
#include <GameplayTasks/GameplayTasksComponent.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/AiTaskPriority.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <Gameplay/Controller.generated.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

// behavior tree가 gameplay task owner가 되는 몫이다(UE UBTNode의 IGameplayTaskOwnerInterface ·
// UBTTaskNode::WrappedOnTaskFinished — Docs/Design/AiRuntime 8.10절, AID40).
namespace rocks {

namespace {

// 한 노드가 한 번에 끝내는 task 수의 상한이다(노드 하나가 같은 instance에서 동시에 가진 task —
// 표준 노드는 하나다). 넘으면 나머지는 두 번째 바퀴에서 끝낸다.
inline constexpr usize BtEndTaskBatchSize = 8;

} // namespace

ObjectHandle BehaviorTreeComponent::ControllerTasksComponent() const noexcept {
    const ObjectHandle controller = AiOwner();
    if (controller.IsNull() || !HasWorld()) {
        return ObjectHandle{};
    }

    auto component = GetWorld().With<rocks::AiController>(
        controller, [](rocks::AiController& value) noexcept { return value.TasksComponent(); });
    return component ? component.Value() : ObjectHandle{};
}

SharedPtr<GameplayTask> BehaviorTreeComponent::FindGameplayTask(GameplayTaskId id) const noexcept {
    const ObjectHandle tasksComponent = ControllerTasksComponent();
    if (tasksComponent.IsNull() || id == InvalidGameplayTaskId) {
        return SharedPtr<GameplayTask>();
    }

    auto found = GetWorld().With<GameplayTasksComponent>(
        tasksComponent,
        [id](GameplayTasksComponent& component) noexcept { return component.FindTask(id); });
    return found ? Move(found.Value()) : SharedPtr<GameplayTask>();
}

ObjectHandle
BehaviorTreeComponent::GameplayTasksComponentFor(const GameplayTask& task) const noexcept {
    (void)task;
    return ControllerTasksComponent();
}

ObjectHandle
BehaviorTreeComponent::GameplayTaskOwnerActor(const GameplayTask* task) const noexcept {
    (void)task;
    return AiOwner();
}

ObjectHandle
BehaviorTreeComponent::GameplayTaskAvatarActor(const GameplayTask* task) const noexcept {
    (void)task;
    const ObjectHandle controller = AiOwner();
    if (controller.IsNull() || !HasWorld()) {
        return ObjectHandle{};
    }

    auto pawn = GetWorld().With<rocks::AiController>(
        controller, [](rocks::AiController& value) noexcept { return value.PawnHandle(); });
    return pawn ? pawn.Value() : ObjectHandle{};
}

uint8 BehaviorTreeComponent::GameplayTaskDefaultPriority() const noexcept {
    return AiTaskPriority::AutonomousAi;
}

Result<void> BehaviorTreeComponent::RegisterGameplayTask(const BtRuntimeTask& node,
                                                         const uint8* memory,
                                                         GameplayTaskId id) noexcept {
    const int32 instance = FindInstanceOwningMemory(memory);
    if (instance < 0) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) task ({Node}) can't own a gameplay task outside the "
                   "instance stack",
                   CurrentAssetName(), node.NodeName());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    GameplayTaskEntry entry;
    entry.id = id;
    entry.node = BtNodeIndex{static_cast<uint16>(instance), node.ExecutionIndex()};
    entry.task = &node;
    return gameplayTasks_.TryPushBack(entry);
}

void BehaviorTreeComponent::EndGameplayTasksOwnedBy(const BtRuntimeTask& node,
                                                    const uint8* memory) noexcept {
    if (gameplayTasks_.IsEmpty()) {
        return;
    }

    const int32 instance = FindInstanceOwningMemory(memory);
    const uint16 instanceIndex =
        instance < 0 ? InvalidBtExecutionIndex : static_cast<uint16>(instance);
    const BtNodeIndex nodeIndex{instanceIndex, node.ExecutionIndex()};
    const ObjectHandle tasksComponent = ControllerTasksComponent();
    while (true) {
        // 끝내기가 비활성 알림으로 표를 바꿀 수 있어 id를 먼저 모으고 표에서 뺀 뒤 끝낸다.
        GameplayTaskId ids[BtEndTaskBatchSize] = {};
        usize count = 0;
        for (usize index = gameplayTasks_.Size(); index > 0 && count < BtEndTaskBatchSize;
             --index) {
            const GameplayTaskEntry& entry = gameplayTasks_[index - 1];
            if (entry.task == &node && entry.node == nodeIndex) {
                ids[count++] = entry.id;
                (void)gameplayTasks_.TryRemoveAt(index - 1, 1);
            }
        }

        if (count == 0) {
            return;
        }

        if (!tasksComponent.IsNull() && HasWorld()) {
            const ObjectHandle self = Handle();
            const Span<const GameplayTaskId> ended(ids, count);
            auto borrowed = GetWorld().With<GameplayTasksComponent>(
                tasksComponent, [&](GameplayTasksComponent& component) noexcept {
                    component.EndResourceConsumingTasks(self, ended);
                });
            (void)borrowed;
        }
    }
}

void BehaviorTreeComponent::EndAllGameplayTasks() noexcept {
    if (gameplayTasks_.IsEmpty()) {
        return;
    }

    const ObjectHandle tasksComponent = ControllerTasksComponent();
    while (!gameplayTasks_.IsEmpty()) {
        GameplayTaskId ids[BtEndTaskBatchSize] = {};
        usize count = 0;
        while (!gameplayTasks_.IsEmpty() && count < BtEndTaskBatchSize) {
            ids[count++] = gameplayTasks_[gameplayTasks_.Size() - 1].id;
            (void)gameplayTasks_.TryRemoveAt(gameplayTasks_.Size() - 1, 1);
        }

        if (tasksComponent.IsNull() || !HasWorld()) {
            continue;
        }

        const ObjectHandle self = Handle();
        const Span<const GameplayTaskId> ending(ids, count);
        auto ended = GetWorld().With<GameplayTasksComponent>(
            tasksComponent, [&](GameplayTasksComponent& component) noexcept {
                for (const GameplayTaskId id : ending) {
                    if (SharedPtr<GameplayTask> task = component.FindTask(id);
                        task && task->Owner() == self && !task->IsFinished()) {
                        task->TaskOwnerEnded();
                    }
                }
            });
        (void)ended;
    }
}

void BehaviorTreeComponent::OnGameplayTaskDeactivated(GameplayTask& task) noexcept {
    // UE UBTTaskNode::OnGameplayTaskDeactivated(노드 객체가 받는다) — Rocks는 표로 노드를 찾는다.
    const GameplayTaskId id = task.Id();
    usize found = gameplayTasks_.Size();
    for (usize index = 0; index < gameplayTasks_.Size(); ++index) {
        if (gameplayTasks_[index].id == id) {
            found = index;
            break;
        }
    }

    if (found == gameplayTasks_.Size()) {
        Log::Info(LogBehaviorTree,
                  "Behavior tree ({Asset}) gameplay task ({Task}) deactivated after its node "
                  "stopped owning it",
                  CurrentAssetName(), task.DebugName());
        return;
    }

    const GameplayTaskEntry entry = gameplayTasks_[found];
    if (task.IsFinished()) {
        (void)gameplayTasks_.TryRemoveAt(found, 1);
    }

    const usize instance = entry.node.instanceIndex;
    if (instance >= instanceStack_.Size() ||
        instanceStack_[instance].tree != &entry.task->OwnerTemplate()) {
        Log::Info(LogBehaviorTree,
                  "Behavior tree ({Asset}) task ({Node}) instance ended before its gameplay task "
                  "({Task})",
                  CurrentAssetName(), entry.task->NodeName(), task.DebugName());
        if (!task.IsFinished()) {
            for (usize index = 0; index < gameplayTasks_.Size(); ++index) {
                if (gameplayTasks_[index].id == id) {
                    (void)gameplayTasks_.TryRemoveAt(index, 1);
                    break;
                }
            }
        }

        return;
    }

    uint8* memory = NodeMemory(*entry.task, static_cast<int32>(instance));
    entry.task->OnGameplayTaskDeactivated(*this, memory, task);
}

} // namespace rocks
