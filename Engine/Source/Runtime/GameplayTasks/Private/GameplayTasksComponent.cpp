#include <Core/Diagnostics/Log.h>
#include <GameplayTasks/GameplayTasksComponent.generated.h>
#include <GameplayTasks/GameplayTasksComponent.h>
#include <GameplayTasks/GameplayTasksLog.h>
#include <GameplayTasks/IGameplayTaskOwner.generated.h>
#include <Object/Interface.h>
#include <World/Component.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 목록에서 task를 가리키는 첫 자리다(없으면 Size()).
usize FindGameplayTaskSlot(const Array<SharedPtr<GameplayTask>>& tasks,
                           const GameplayTask& task) noexcept {
    for (usize index = 0; index < tasks.Size(); ++index) {
        if (tasks[index].Get() == &task) {
            return index;
        }
    }

    return tasks.Size();
}

// source를 target에 복사한다(target은 비운 뒤 채운다 — 용량은 남는다).
Result<void> CopyGameplayTaskList(const Array<SharedPtr<GameplayTask>>& source,
                                  Array<SharedPtr<GameplayTask>>& target) noexcept {
    target.Clear();
    if (auto reserved = target.TryReserve(source.Size()); !reserved) {
        return reserved;
    }

    for (const SharedPtr<GameplayTask>& task : source) {
        if (auto pushed = target.TryPushBack(task); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// owner object의 IGameplayTaskOwner로 function을 부른다(구현하지 않거나 접근할 수 없으면 부르지
// 않는다).
template <class Function>
void CallComponentTaskOwner(World& world, ObjectHandle owner, Function&& function) noexcept {
    if (owner.IsNull()) {
        return;
    }

    auto borrow = world.Resolve<Object>(owner);
    if (!borrow) {
        return;
    }

    auto cast = ObjectCast<IGameplayTaskOwner>(borrow.Value());
    if (cast && cast.Value() != nullptr) {
        function(*cast.Value());
    }
}

} // namespace

GameplayTasksComponent::EventLock::EventLock(GameplayTasksComponent& owner) noexcept
    : owner_(owner) {
    ++owner_.eventLockCounter_;
}

GameplayTasksComponent::EventLock::~EventLock() noexcept {
    --owner_.eventLockCounter_;
    if (!owner_.taskEvents_.IsEmpty() && owner_.CanProcessEvents()) {
        owner_.ProcessTaskEvents();
    }
}

GameplayTasksComponent::GameplayTasksComponent(Allocator& allocator) noexcept
    : Component(allocator), claimedResourcesChanged(allocator), priorityQueue_(allocator),
      tickingTasks_(allocator), knownTasks_(allocator), taskEvents_(allocator),
      attachedTasks_(allocator), tickScratch_(allocator), activationScratch_(allocator),
      allocator_(&allocator) {
    // UE: Tick은 할 수 있지만 처음에는 끈다(Tick task가 생기면 켠다). UE TG_DuringPhysics 자리는
    // 물리 앞 단계다(Rocks OnTick은 Physics 단계를 받지 않는다).
    PrimaryTick().tick = true;
    PrimaryTick().phase = TickPhase::PrePhysics;
    (void)SetTickEnabled(false);
}

GameplayTasksComponent::~GameplayTasksComponent() noexcept = default;

Result<GameplayTaskId> GameplayTasksComponent::AttachTask(GameplayTask& task) noexcept {
    // 늘려야 할 때 소멸한 task 자리를 먼저 거둔다.
    if (attachedTasks_.Size() == attachedTasks_.Capacity()) {
        for (usize index = attachedTasks_.Size(); index > 0; --index) {
            if (attachedTasks_[index - 1].IsExpired()) {
                (void)attachedTasks_.TryRemoveAtSwap(index - 1);
            }
        }
    }

    if (auto pushed = attachedTasks_.TryPushBack(task.WeakFromThis()); !pushed) {
        return Result<GameplayTaskId>::Failure(pushed.Error());
    }

    return Result<GameplayTaskId>::Success(nextTaskId_++);
}

Result<void> GameplayTasksComponent::ReserveTaskLists(usize count) noexcept {
    if (auto reserved = knownTasks_.TryEnsureCapacity(knownTasks_.Size() + count); !reserved) {
        return reserved;
    }

    if (auto reserved = tickingTasks_.TryEnsureCapacity(tickingTasks_.Size() + count); !reserved) {
        return reserved;
    }

    if (auto reserved = priorityQueue_.TryEnsureCapacity(priorityQueue_.Size() + count);
        !reserved) {
        return reserved;
    }

    return taskEvents_.TryEnsureCapacity(taskEvents_.Size() + count);
}

void GameplayTasksComponent::FailTaskInsert(GameplayTask& task, StringView what,
                                            ErrorCode error) noexcept {
    Log::Error(LogGameplayTasks, "Gameplay tasks could not {What} ({Task}): {Error}", what,
               task.DebugName(), ErrorCodeName(error));
    task.EndTask();
}

void GameplayTasksComponent::OnGameplayTaskActivated(GameplayTask& task) noexcept {
    // 모든 일을 마친 뒤 event를 처리한다(UE FEventLock).
    EventLock lock(*this);
    if (auto pushed = knownTasks_.TryPushBack(task.SharedFromThis()); !pushed) {
        FailTaskInsert(task, "add the task to the known tasks", pushed.Error());
        return;
    }

    if (task.IsTickingTask() && FindGameplayTaskSlot(tickingTasks_, task) == tickingTasks_.Size()) {
        if (auto pushed = tickingTasks_.TryPushBack(task.SharedFromThis()); !pushed) {
            FailTaskInsert(task, "add the task to the ticking tasks", pushed.Error());
            return;
        }

        if (tickingTasks_.Size() == 1) {
            UpdateShouldTick();
        }
    }

    if (!task.IsOwnedByTasksComponent()) {
        CallComponentTaskOwner(GetWorld(), task.Owner(), [&](IGameplayTaskOwner& owner) noexcept {
            owner.OnGameplayTaskActivated(task);
        });
    }
}

void GameplayTasksComponent::OnGameplayTaskDeactivated(GameplayTask& task) noexcept {
    EventLock lock(*this);
    const bool finished = task.IsFinished();
    // Tick 표지가 활성 중 바뀌었어도 목록에 남지 않게 늘 찾아 뺀다(UE는 표지를 본다).
    const usize tickingSlot = FindGameplayTaskSlot(tickingTasks_, task);
    if (tickingSlot < tickingTasks_.Size()) {
        (void)tickingTasks_.TryRemoveAtSwap(tickingSlot);
    }

    if (finished) {
        // 다시 시작 때 두 번 들어갈 수 있어 모두 뺀다(UE RemoveSwap).
        for (usize slot = FindGameplayTaskSlot(knownTasks_, task); slot < knownTasks_.Size();
             slot = FindGameplayTaskSlot(knownTasks_, task)) {
            (void)knownTasks_.TryRemoveAtSwap(slot);
        }
    }

    if (task.RequiresPriorityOrResourceManagement() && finished) {
        RemoveResourceConsumingTask(task);
    }

    if (!task.IsOwnedByTasksComponent() && !task.HasOwnerFinished()) {
        CallComponentTaskOwner(GetWorld(), task.Owner(), [&](IGameplayTaskOwner& owner) noexcept {
            owner.OnGameplayTaskDeactivated(task);
        });
    }

    UpdateShouldTick();
}

void GameplayTasksComponent::OnTick(const TickContext& context) noexcept {
    // task Tick이 자기나 다른 task를 끝낼 수 있어 사본을 돈다(UE TickComponent).
    if (auto copied = CopyGameplayTaskList(tickingTasks_, tickScratch_); !copied) {
        Log::Error(LogGameplayTasks, "Gameplay tasks could not copy the ticking tasks: {Error}",
                   ErrorCodeName(copied.Error()));
        tickScratch_.Clear();
        return;
    }

    usize ticked = 0;
    const float deltaSeconds = static_cast<float>(context.deltaSeconds);
    for (const SharedPtr<GameplayTask>& task : tickScratch_) {
        if (task && !task->IsFinished()) {
            task->CallTickTask(deltaSeconds);
            ++ticked;
        }
    }

    tickScratch_.Clear();
    if (ticked == 0) {
        tickingTasks_.Clear();
        UpdateShouldTick();
    }
}

void GameplayTasksComponent::UpdateShouldTick() noexcept {
    const bool shouldTick = !tickingTasks_.IsEmpty();
    if (IsTickEnabled() != shouldTick) {
        if (auto set = SetTickEnabled(shouldTick); !set) {
            Log::Error(LogGameplayTasks, "Gameplay tasks could not turn ticking {State}: {Error}",
                       shouldTick ? StringView("on") : StringView("off"),
                       ErrorCodeName(set.Error()));
        }
    }
}

void GameplayTasksComponent::AddTaskEvent(TaskEventKind kind, GameplayTask& task) noexcept {
    TaskEvent event;
    event.kind = kind;
    event.task = task.SharedFromThis();
    if (auto pushed = taskEvents_.TryPushBack(Move(event)); !pushed) {
        Log::Error(LogGameplayTasks,
                   "Gameplay tasks could not queue a task event ({Task}): {Error}",
                   task.DebugName(), ErrorCodeName(pushed.Error()));
        if (kind == TaskEventKind::Add) {
            task.EndTask();
        } else {
            // 빼기는 바로 한다(대기열에 남기지 않는다).
            RemoveTaskFromPriorityQueue(task);
        }

        return;
    }

    // 첫 event일 때만 처리를 시작한다(UE).
    if (taskEvents_.Size() == 1 && CanProcessEvents()) {
        ProcessTaskEvents();
    }
}

void GameplayTasksComponent::AddTaskReadyForActivation(GameplayTask& task) noexcept {
    if (!task.RequiresPriorityOrResourceManagement()) {
        Log::Error(LogGameplayTasks,
                   "Gameplay tasks contract violation: AddTaskReadyForActivation got {Task}, which "
                   "doesn't need priority or resource management",
                   task.DebugName());
    }

    AddTaskEvent(TaskEventKind::Add, task);
}

void GameplayTasksComponent::RemoveResourceConsumingTask(GameplayTask& task) noexcept {
    AddTaskEvent(TaskEventKind::Remove, task);
}

void GameplayTasksComponent::EndAllResourceConsumingTasksOwnedBy(ObjectHandle owner) noexcept {
    EventLock lock(*this);
    // 끝내기가 대기열을 바꾸지 않는다(빼기 event는 lock이 풀릴 때 처리한다).
    for (usize index = 0; index < priorityQueue_.Size(); ++index) {
        const SharedPtr<GameplayTask> task = priorityQueue_[index];
        if (task && task->Owner() == owner) {
            task->TaskOwnerEnded();
        }
    }
}

void GameplayTasksComponent::EndResourceConsumingTasks(ObjectHandle owner,
                                                       Span<const GameplayTaskId> ids) noexcept {
    EventLock lock(*this);
    for (usize index = 0; index < priorityQueue_.Size(); ++index) {
        const SharedPtr<GameplayTask> task = priorityQueue_[index];
        if (!task || task->Owner() != owner) {
            continue;
        }

        for (const GameplayTaskId id : ids) {
            if (task->Id() == id) {
                task->TaskOwnerEnded();
                break;
            }
        }
    }
}

Result<bool> GameplayTasksComponent::FindAllResourceConsumingTasksOwnedBy(
    ObjectHandle owner, Array<SharedPtr<GameplayTask>>& out) const noexcept {
    bool found = false;
    for (const SharedPtr<GameplayTask>& task : priorityQueue_) {
        if (task && task->Owner() == owner) {
            if (auto pushed = out.TryPushBack(task); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }

            found = true;
        }
    }

    return Result<bool>::Success(found);
}

SharedPtr<GameplayTask>
GameplayTasksComponent::FindResourceConsumingTaskByName(Name instanceName) const noexcept {
    for (const SharedPtr<GameplayTask>& task : priorityQueue_) {
        if (task && task->InstanceName() == instanceName) {
            return task;
        }
    }

    return SharedPtr<GameplayTask>();
}

SharedPtr<GameplayTask> GameplayTasksComponent::FindTask(GameplayTaskId id) const noexcept {
    if (id == InvalidGameplayTaskId) {
        return SharedPtr<GameplayTask>();
    }

    for (const SharedPtr<GameplayTask>& task : knownTasks_) {
        if (task && task->Id() == id) {
            return task;
        }
    }

    for (const SharedPtr<GameplayTask>& task : priorityQueue_) {
        if (task && task->Id() == id) {
            return task;
        }
    }

    return SharedPtr<GameplayTask>();
}

void GameplayTasksComponent::ProcessTaskEvents() noexcept {
    // UE ProcessTaskEvents: 활성화 변경이 새 event를 만들 수 있어 바퀴를 돈다.
    inEventProcessing_ = true;
    uint32 iterations = 0;
    while (!taskEvents_.IsEmpty()) {
        ++iterations;
        if (iterations > MaxTaskEventIterations) {
            Log::Error(LogGameplayTasks,
                       "Gameplay tasks exceeded {Max} task event iterations; the remaining events "
                       "are dropped",
                       MaxTaskEventIterations);
            taskEvents_.Clear();
            break;
        }

        // 처리 중 더해지는 event는 다음 바퀴다(이번 바퀴는 지금 수만큼).
        const usize count = taskEvents_.Size();
        for (usize index = 0; index < count; ++index) {
            const TaskEvent event = taskEvents_[index];
            if (!event.task) {
                continue;
            }

            if (event.kind == TaskEventKind::Add) {
                if (!event.task->IsFinished()) {
                    AddTaskToPriorityQueue(*event.task);
                } else {
                    Log::Info(LogGameplayTasks, "{Task} is finished; its add event is ignored",
                              event.task->DebugName());
                }
            } else {
                RemoveTaskFromPriorityQueue(*event.task);
            }
        }

        (void)taskEvents_.TryRemoveAt(0, count);
        UpdateTaskActivations();
    }

    inEventProcessing_ = false;
}

void GameplayTasksComponent::AddTaskToPriorityQueue(GameplayTask& task) noexcept {
    const TaskResourceOverlapPolicy policy = task.ResourceOverlapPolicy();
    if (policy == TaskResourceOverlapPolicy::RequestCancelAndStartOnTop ||
        policy == TaskResourceOverlapPolicy::RequestCancelAndStartAtEnd) {
        // 취소가 대기열을 바꿀 수 있어 모은 뒤 부른다(UE).
        const GameplayResourceSet claimed = task.ClaimedResources();
        Array<SharedPtr<GameplayTask>> cancel(*allocator_);
        for (const SharedPtr<GameplayTask>& queued : priorityQueue_) {
            if (queued && queued->Priority() <= task.Priority() &&
                queued->ClaimedResources().HasAnyId(claimed)) {
                if (auto pushed = cancel.TryPushBack(queued); !pushed) {
                    Log::Error(LogGameplayTasks,
                               "Gameplay tasks could not collect the tasks {Task} cancels: {Error}",
                               task.DebugName(), ErrorCodeName(pushed.Error()));
                    break;
                }
            }
        }

        for (const SharedPtr<GameplayTask>& cancelled : cancel) {
            cancelled->ExternalCancel();
        }
    }

    const bool onTop = policy == TaskResourceOverlapPolicy::StartOnTop ||
                       policy == TaskResourceOverlapPolicy::RequestCancelAndStartOnTop;
    usize insertAt = priorityQueue_.Size();
    for (usize index = 0; index < priorityQueue_.Size(); ++index) {
        const SharedPtr<GameplayTask>& queued = priorityQueue_[index];
        if (!queued) {
            continue;
        }

        if ((onTop && queued->Priority() <= task.Priority()) ||
            (!onTop && queued->Priority() < task.Priority())) {
            insertAt = index;
            break;
        }
    }

    if (auto inserted = priorityQueue_.TryInsert(task.SharedFromThis(), insertAt); !inserted) {
        FailTaskInsert(task, "add the task to the priority queue", inserted.Error());
    }
}

void GameplayTasksComponent::RemoveTaskFromPriorityQueue(GameplayTask& task) noexcept {
    const usize slot = FindGameplayTaskSlot(priorityQueue_, task);
    if (slot < priorityQueue_.Size()) {
        (void)priorityQueue_.TryRemoveAt(slot);
    } else {
        Log::Info(LogGameplayTasks, "RemoveTaskFromPriorityQueue for {Task} didn't find it",
                  task.DebugName());
    }
}

void GameplayTasksComponent::UpdateTaskActivations() noexcept {
    // UE UpdateTaskActivations: 앞에서부터 필요 자원이 막히지 않은 task를 모으고 막힌 task는
    // 멈춘다. 활성화는 모은 뒤 한다(MoveTo처럼 앞 task를 먼저 멈춰야 하는 task가 있다).
    GameplayResourceSet claimed;
    activationScratch_.Clear();
    if (!priorityQueue_.IsEmpty()) {
        if (auto reserved = activationScratch_.TryReserve(priorityQueue_.Size()); !reserved) {
            Log::Error(LogGameplayTasks,
                       "Gameplay tasks could not reserve the activation list: {Error}",
                       ErrorCodeName(reserved.Error()));
            return;
        }

        GameplayResourceSet blocked;
        for (usize index = 0; index < priorityQueue_.Size(); ++index) {
            const SharedPtr<GameplayTask> task = priorityQueue_[index];
            if (!task) {
                continue;
            }

            const GameplayResourceSet required = task->RequiredResources();
            const GameplayResourceSet taskClaimed = task->ClaimedResources();
            if (required.Overlap(blocked).IsEmpty()) {
                (void)activationScratch_.TryPushBack(task);
                claimed.AddSet(taskClaimed);
            } else {
                task->PauseInTaskQueue();
            }

            blocked.AddSet(taskClaimed);
        }

        for (usize index = 0; index < activationScratch_.Size(); ++index) {
            // 앞 활성화가 이 task를 끝냈을 수 있다.
            const SharedPtr<GameplayTask> task = activationScratch_[index];
            if (task && !task->IsFinished()) {
                task->ActivateInTaskQueue();
            }
        }

        activationScratch_.Clear();
    }

    SetCurrentlyClaimedResources(claimed);
}

void GameplayTasksComponent::SetCurrentlyClaimedResources(GameplayResourceSet claimed) noexcept {
    if (currentlyClaimedResources_ == claimed) {
        return;
    }

    const GameplayResourceSet released = currentlyClaimedResources_.Difference(claimed);
    const GameplayResourceSet newlyClaimed = claimed.Difference(currentlyClaimedResources_);
    currentlyClaimedResources_ = claimed;
    World& world = GetWorld();
    claimedResourcesChanged.Broadcast({world.Objects(), world.Access(), Handle()}, newlyClaimed,
                                      released);
}

GameplayTaskRunResult GameplayTasksComponent::RunGameplayTask(
    World& world, ObjectHandle owner, const SharedPtr<GameplayTask>& task, uint8 priority,
    GameplayResourceSet additionalRequired, GameplayResourceSet additionalClaimed) noexcept {
    if (!task) {
        return GameplayTaskRunResult::Error;
    }

    if (task->IsPaused() || task->IsActive()) {
        // 같은 owner가 이미 돌리면 성공, 아니면 실패다(UE).
        if (task->Owner() != owner) {
            return GameplayTaskRunResult::Error;
        }

        return task->IsPaused() ? GameplayTaskRunResult::SuccessPaused
                                : GameplayTaskRunResult::SuccessActive;
    }

    if (task->State() == GameplayTaskState::Uninitialized) {
        if (auto init = task->InitTask(world, owner, priority); !init) {
            Log::Warning(LogGameplayTasks, "RunGameplayTask could not initialize {Task}: {Error}",
                         task->DebugName(), ErrorCodeName(init.Error()));
            return GameplayTaskRunResult::Failed;
        }
    }

    task->AddRequiredResourceSet(additionalRequired);
    task->AddClaimedResourceSet(additionalClaimed);
    task->ReadyForActivation();
    switch (task->State()) {
    case GameplayTaskState::AwaitingActivation:
    case GameplayTaskState::Paused:
        return GameplayTaskRunResult::SuccessPaused;
    case GameplayTaskState::Active:
    case GameplayTaskState::Finished:
        // UE도 바로 끝난 task에 Success_Active를 돌려준다.
        return GameplayTaskRunResult::SuccessActive;
    case GameplayTaskState::Uninitialized:
        break;
    }

    return GameplayTaskRunResult::Error;
}

void GameplayTasksComponent::OnUnregister() noexcept {
    // 남은 task를 끝낸다(UE에 없음 — 7.5절 수명). owner가 끝낸 것이라 owner 비활성 hook은 없다.
    // 붙은 task 목록은 끝내기 동안 늘지 않는다(InitTask만 늘린다 — 끝내기 hook이 새 task를 붙이면
    // 그 task는 아래 끊기에서 함께 끊긴다).
    {
        EventLock lock(*this);
        for (usize index = 0; index < attachedTasks_.Size(); ++index) {
            const SharedPtr<GameplayTask> task = attachedTasks_[index].Lock();
            if (task && !task->IsFinished()) {
                task->TaskOwnerEnded();
            }
        }
    }

    for (const WeakPtr<GameplayTask>& attached : attachedTasks_) {
        if (const SharedPtr<GameplayTask> task = attached.Lock()) {
            task->DetachFromComponent();
        }
    }

    attachedTasks_.Clear();
    priorityQueue_.Clear();
    tickingTasks_.Clear();
    knownTasks_.Clear();
    taskEvents_.Clear();
    currentlyClaimedResources_.Clear();
    Component::OnUnregister();
}

} // namespace rocks
