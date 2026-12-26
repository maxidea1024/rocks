#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>
#include <GameplayTasks/GameplayResourceSet.h>
#include <GameplayTasks/GameplayTask.h>
#include <GameplayTasks/GameplayTaskTypes.h>
#include <GameplayTasks/IGameplayTaskOwner.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <World/Component.h>

namespace rocks {

// gameplay task를 돌리는 Component다(UE UGameplayTasksComponent — Docs/Design/AiRuntime 7.5절).
// 우선순위·자원을 관리하는 task는 우선순위 대기열에 넣고, 앞에서부터 필요 자원이 앞 task의 주장
// 자원과 겹치지 않는 task만 활성화하고 겹치면 멈춘다(UpdateTaskActivations). Tick task가 있을 때만
// Tick한다. 지금 주장한 자원이 바뀌면 claimedResourcesChanged를 발행한다(AiController가 brain
// Logic 잠금에 쓴다). component 자신도 owner다(owner·몸 Actor는 소유 Actor).
//
// 사용 예:
//   auto tasks = world.AddComponent<GameplayTasksComponent>(actor);
//   const GameplayTaskRunResult run = GameplayTasksComponent::RunGameplayTask(
//       world, tasks.Value(), task, GameplayTaskPriority::Default, {}, {});
//
// 수명: OnUnregister가 남은 task를 모두 TaskOwnerEnded로 끝내고 연결을 끊는다(UE에 없음 — 7.5절).
//
// 스레드: World의 게임 스레드 전용이다. task hook은 이 component를 빌린 동안 부른다.
ROCKS_CLASS(DisplayName = "Gameplay Tasks", Category = "Gameplay Tasks")
class ROCKS_GAMEPLAYTASKS_API GameplayTasksComponent : public Component, public IGameplayTaskOwner {
    ROCKS_GENERATED_BODY()

public:
    // 한 번의 event 처리에서 도는 최대 바퀴 수다(UE ProcessTaskEvents MaxIterations).
    static constexpr uint32 MaxTaskEventIterations = 16;

    explicit GameplayTasksComponent(Allocator& allocator) noexcept;
    ~GameplayTasksComponent() noexcept override;

    // owner·task를 정하고 실행한다(UE RunGameplayTask): null task는 Error, 이미 Paused·Active면
    // 같은 owner일 때 SuccessPaused·SuccessActive이고 다른 owner면 Error. Uninitialized면
    // InitTask(실패는 Failed). 자원을 더하고 ReadyForActivation 뒤 상태로
    // 결과(AwaitingActivation·Paused → SuccessPaused, Active·Finished → SuccessActive — UE 그대로).
    static GameplayTaskRunResult RunGameplayTask(World& world, ObjectHandle owner,
                                                 const SharedPtr<GameplayTask>& task,
                                                 uint8 priority,
                                                 GameplayResourceSet additionalRequired,
                                                 GameplayResourceSet additionalClaimed) noexcept;

    // 관리 task를 대기열에 넣을 event를 더한다(UE AddTaskReadyForActivation — 첫 event이고 처리할
    // 수 있으면 바로 처리). 관리가 필요 없는 task는 계약 위반 Error다.
    void AddTaskReadyForActivation(GameplayTask& task) noexcept;
    // 대기열에서 뺄 event를 더한다(UE RemoveResourceConsumingTask).
    void RemoveResourceConsumingTask(GameplayTask& task) noexcept;
    // 대기열에서 owner의 task를 모두 TaskOwnerEnded로 끝낸다(UE
    // EndAllResourceConsumingTasksOwnedBy).
    void EndAllResourceConsumingTasksOwnedBy(ObjectHandle owner) noexcept;
    // 대기열에서 owner의 task 가운데 id가 ids에 든 것만 TaskOwnerEnded로 끝낸다. 한 owner가 여러
    // 쓰는 쪽의 task를 가질 때 그중 하나의 몫만 끝낸다(behavior tree 노드 — Docs/Design/AiRuntime
    // 8.10절, UE는 노드 객체가 owner라 EndAllResourceConsumingTasksOwnedBy(node)다).
    //   tasks.EndResourceConsumingTasks(brain, ids.View());
    void EndResourceConsumingTasks(ObjectHandle owner, Span<const GameplayTaskId> ids) noexcept;
    // 대기열에서 owner의 task를 out 뒤에 더하고 찾았는지다(UE
    // FindAllResourceConsumingTasksOwnedBy). 오류: 더하기 실패는 그 오류다.
    Result<bool>
    FindAllResourceConsumingTasksOwnedBy(ObjectHandle owner,
                                         Array<SharedPtr<GameplayTask>>& out) const noexcept;
    // 대기열에서 instance 이름이 같은 첫 task다(UE FindResourceConsumingTaskByName — 없으면 null).
    SharedPtr<GameplayTask> FindResourceConsumingTaskByName(Name instanceName) const noexcept;
    // 알려진 task와 대기열에서 id의 task다(없으면 null — 7.4절 task id).
    SharedPtr<GameplayTask> FindTask(GameplayTaskId id) const noexcept;

    Span<const SharedPtr<GameplayTask>> PriorityQueue() const noexcept {
        return priorityQueue_.View();
    }

    Span<const SharedPtr<GameplayTask>> KnownTasks() const noexcept {
        return knownTasks_.View();
    }

    Span<const SharedPtr<GameplayTask>> TickingTasks() const noexcept {
        return tickingTasks_.View();
    }

    GameplayResourceSet CurrentlyClaimedResources() const noexcept {
        return currentlyClaimedResources_;
    }

    // --- IGameplayTaskOwner(UE — component 자신이 owner) ---

    ObjectHandle GameplayTasksComponentFor(const GameplayTask& task) const noexcept override {
        (void)task;
        return Handle();
    }

    ObjectHandle GameplayTaskOwnerActor(const GameplayTask* task) const noexcept override {
        (void)task;
        return GetOwner();
    }

    // task가 활성화됐다(UE OnGameplayTaskActivated): 알려진 목록, Tick task면 Tick 목록, component
    // 소유가 아니면 owner hook.
    void OnGameplayTaskActivated(GameplayTask& task) noexcept override;
    // task가 멈췄거나 끝났다(UE OnGameplayTaskDeactivated): Tick 목록에서 빼고 끝났으면 알려진
    // 목록·대기열에서 뺀다. component 소유가 아니고 owner가 끝나지 않았으면 owner hook.
    void OnGameplayTaskDeactivated(GameplayTask& task) noexcept override;

    // 지금 주장한 자원이 바뀌었다(UE OnClaimedResourcesChange — 새로 주장·풀린 집합).
    ROCKS_PROPERTY(Category = "AI", Params = "newlyClaimed,freshlyReleased")
    Event<GameplayResourceSet, GameplayResourceSet> claimedResourcesChanged;

protected:
    // 앞으로 count개의 task를 활성화해도 목록에 넣다가 실패하지 않게 자리를 잡는다. 활성화는
    // 실패를 돌려주지 못하고 task를 끝내므로, 시작의 성공을 약속하는 쪽이 먼저 부른다. 오류: 할당
    // 실패.
    Result<void> ReserveTaskLists(usize count) noexcept;

    // Tick 목록 사본의 task를 Tick한다(UE TickComponent).
    void OnTick(const TickContext& context) noexcept override;
    // 남은 task를 끝내고 연결을 끊는다.
    void OnUnregister() noexcept override;

private:
    friend class GameplayTask;

    // 범위 동안 event 처리를 미룬다(UE FEventLock).
    class EventLock {
    public:
        explicit EventLock(GameplayTasksComponent& owner) noexcept;
        ~EventLock() noexcept;

        EventLock(const EventLock&) = delete;
        EventLock& operator=(const EventLock&) = delete;

    private:
        GameplayTasksComponent& owner_;
    };

    enum class TaskEventKind : uint8 {
        Add,
        Remove,
    };

    struct TaskEvent {
        TaskEventKind kind = TaskEventKind::Add;
        SharedPtr<GameplayTask> task;
    };

    // InitTask가 부른다: task를 붙은 목록에 넣고 번호를 준다(해제 때 끊으려고 — 끝난 task도 World를
    // 쥐므로). 오류: 넣기 실패는 그 오류다.
    Result<GameplayTaskId> AttachTask(GameplayTask& task) noexcept;

    bool CanProcessEvents() const noexcept {
        return !inEventProcessing_ && eventLockCounter_ == 0;
    }

    void AddTaskEvent(TaskEventKind kind, GameplayTask& task) noexcept;
    void ProcessTaskEvents() noexcept;
    void AddTaskToPriorityQueue(GameplayTask& task) noexcept;
    void RemoveTaskFromPriorityQueue(GameplayTask& task) noexcept;
    void UpdateTaskActivations() noexcept;
    void SetCurrentlyClaimedResources(GameplayResourceSet claimed) noexcept;
    void UpdateShouldTick() noexcept;
    // 목록 넣기 실패를 알리고 task를 끝낸다(조용히 빠뜨리지 않는다).
    void FailTaskInsert(GameplayTask& task, StringView what, ErrorCode error) noexcept;

    ROCKS_NATIVE() Array<SharedPtr<GameplayTask>> priorityQueue_;
    ROCKS_NATIVE() Array<SharedPtr<GameplayTask>> tickingTasks_;
    ROCKS_NATIVE() Array<SharedPtr<GameplayTask>> knownTasks_;
    ROCKS_NATIVE() Array<TaskEvent> taskEvents_;
    // InitTask로 붙은 task다(소멸한 것은 늘릴 때 거둔다).
    ROCKS_NATIVE() Array<WeakPtr<GameplayTask>> attachedTasks_;
    // Tick·활성화의 재사용 사본이다(따로 둔다 — Tick 안에서 활성화가 돌 수 있다).
    ROCKS_NATIVE() Array<SharedPtr<GameplayTask>> tickScratch_;
    ROCKS_NATIVE() Array<SharedPtr<GameplayTask>> activationScratch_;
    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() GameplayResourceSet currentlyClaimedResources_;
    ROCKS_NATIVE() GameplayTaskId nextTaskId_ = 1;
    ROCKS_NATIVE() uint32 eventLockCounter_ = 0;
    ROCKS_NATIVE() bool inEventProcessing_ = false;
};

} // namespace rocks
