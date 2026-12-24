#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <GameplayTasks/GameplayTask.h>
#include <GameplayTasks/GameplayTasksComponent.generated.h>
#include <GameplayTasks/GameplayTasksComponent.h>
#include <GameplayTasks/GameplayTasksLog.h>
#include <GameplayTasks/IGameplayTaskOwner.generated.h>
#include <GameplayTasks/IGameplayTaskOwner.h>
#include <Object/Interface.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks {

namespace {

// owner object의 IGameplayTaskOwner interface로 function을 부른다(구현하지 않거나 접근할 수 없으면
// 부르지 않고 거짓).
template <class Function>
bool CallGameplayTaskOwner(World& world, ObjectHandle owner, Function&& function) noexcept {
    if (owner.IsNull()) {
        return false;
    }

    auto borrow = world.Resolve<Object>(owner);
    if (!borrow) {
        return false;
    }

    auto cast = ObjectCast<IGameplayTaskOwner>(borrow.Value());
    if (!cast || cast.Value() == nullptr) {
        return false;
    }

    function(*cast.Value());
    return true;
}

} // namespace

template <class Function>
bool GameplayTask::WithOwner(Function&& function) const noexcept {
    return world_ != nullptr &&
           CallGameplayTaskOwner(*world_, owner_, static_cast<Function&&>(function));
}

template <class Function>
bool GameplayTask::WithComponent(Function&& function) const noexcept {
    if (world_ == nullptr || component_.IsNull()) {
        return false;
    }

    return world_
        ->With<GameplayTasksComponent>(
            component_, [&](GameplayTasksComponent& component) noexcept { function(component); })
        .IsOk();
}

ObjectHandle GameplayTask::ConvertToTaskOwner(World& world, ObjectHandle object) noexcept {
    // UE ConvertToTaskOwner: interface를 구현하면 그 객체, Actor면 그 task component다.
    if (CallGameplayTaskOwner(world, object, [](IGameplayTaskOwner&) noexcept {})) {
        return object;
    }

    auto actor = world.With<Actor>(object, [](Actor&) noexcept {});
    if (!actor) {
        return {};
    }

    return world.FindComponent<GameplayTasksComponent>(object);
}

GameplayTask::GameplayTask(Allocator& allocator) noexcept
    : allocator_(&allocator), children_(allocator) {
}

GameplayTask::~GameplayTask() noexcept = default;

Result<void> GameplayTask::InitTask(World& world, ObjectHandle owner, uint8 priority) noexcept {
    if (owner.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrow = world.Resolve<Object>(owner);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto cast = ObjectCast<IGameplayTaskOwner>(borrow.Value());
    if (!cast) {
        return Result<void>::Failure(cast.Error());
    }

    if (cast.Value() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // UE InitTask 차례: 우선순위·owner·상태 → 필요 자원 주장 → owner 알림 → component.
    IGameplayTaskOwner& ownerInterface = *cast.Value();
    const GameplayResourceSet claimedBefore = claimedResources_;
    world_ = &world;
    priority_ = priority;
    owner_ = owner;
    state_ = GameplayTaskState::AwaitingActivation;
    if (claimRequiredResources_) {
        claimedResources_.AddSet(requiredResources_);
    }

    ownerInterface.OnGameplayTaskInitialized(*this);
    component_ = ownerInterface.GameplayTasksComponentFor(*this);
    ownedByTasksComponent_ = !component_.IsNull() && owner_ == component_;
    if (component_.IsNull()) {
        // component가 없는 task는 돌 수 없다 — 해제가 끊을 수 없으므로 World를 쥐지 않는다.
        world_ = nullptr;
        return Result<void>::Success();
    }

    Result<GameplayTaskId> attached = Result<GameplayTaskId>::Failure(ErrorCode::NotFound);
    const bool reached = WithComponent([&](GameplayTasksComponent& component) noexcept {
        attached = component.AttachTask(*this);
        if (attached && !ownedByTasksComponent_) {
            component.OnGameplayTaskInitialized(*this);
        }
    });
    if (reached && !attached) {
        // 끊을 수 없는 task는 World를 쥐지 않는다(되돌리고 오류).
        Log::Error(LogGameplayTasks,
                   "{Task} could not be attached to its gameplay tasks component: "
                   "{Error}",
                   DebugName(), ErrorCodeName(attached.Error()));
        claimedResources_ = claimedBefore;
        state_ = GameplayTaskState::Uninitialized;
        world_ = nullptr;
        owner_ = {};
        component_ = {};
        ownedByTasksComponent_ = false;
        return Result<void>::Failure(attached.Error());
    }

    if (reached) {
        id_ = attached.Value();
    } else {
        Log::Warning(LogGameplayTasks,
                     "{Task} owner names a gameplay tasks component that can't be reached; the "
                     "task has no component",
                     DebugName());
        component_ = {};
        world_ = nullptr;
        ownedByTasksComponent_ = false;
    }

    return Result<void>::Success();
}

void GameplayTask::ReadyForActivation() noexcept {
    // UE ReadyForActivation: component가 없으면 끝낸다.
    bool reached = false;
    if (!RequiresPriorityOrResourceManagement()) {
        reached = WithComponent([](GameplayTasksComponent&) noexcept {});
        if (reached) {
            PerformActivation();
            return;
        }
    } else {
        reached = WithComponent([&](GameplayTasksComponent& component) noexcept {
            component.AddTaskReadyForActivation(*this);
        });
    }

    if (!reached) {
        EndTask();
    }
}

void GameplayTask::LogCall(StringView call) const noexcept {
    Log::Info(LogGameplayTasks, "{Task} {Call} called, current State: {State}", DebugName(), call,
              GameplayTaskStateName(state_));
}

void GameplayTask::EndTask() noexcept {
    LogCall("EndTask");
    if (state_ == GameplayTaskState::Finished) {
        return;
    }

    // 목록에서 빠지며 마지막 참조가 사라져도 OnDestroy의 재정의는 끝까지 돈다.
    const SharedPtr<GameplayTask> hold = SharedFromThis();
    if (world_ == nullptr) {
        // 끊긴 task다(UE IsValid 거짓 갈래 — 상태만).
        state_ = GameplayTaskState::Finished;
        EndChildren(false);
        return;
    }

    OnDestroy(false);
}

void GameplayTask::TaskOwnerEnded() noexcept {
    LogCall("TaskOwnerEnded");
    if (state_ == GameplayTaskState::Finished) {
        return;
    }

    const SharedPtr<GameplayTask> hold = SharedFromThis();
    ownerFinished_ = true;
    if (world_ == nullptr) {
        state_ = GameplayTaskState::Finished;
        EndChildren(true);
        return;
    }

    OnDestroy(true);
}

void GameplayTask::ExternalConfirm(bool endTask) noexcept {
    Log::Info(LogGameplayTasks,
              "{Task} ExternalConfirm called, endTask = {EndTask}, State: {State}", DebugName(),
              endTask ? StringView("TRUE") : StringView("FALSE"), GameplayTaskStateName(state_));
    if (endTask) {
        EndTask();
    }
}

void GameplayTask::ExternalCancel() noexcept {
    LogCall("ExternalCancel");
    EndTask();
}

Result<void> GameplayTask::AddChildTask(const SharedPtr<GameplayTask>& child) noexcept {
    if (!child || child.Get() == this) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (IsFinished()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (child->IsFinished()) {
        return Result<void>::Success();
    }

    // 끝난 자식을 부모가 끝날 때까지 쌓아 두지 않는다.
    for (usize left = children_.Size(); left != 0; --left) {
        if (children_[left - 1]->IsFinished()) {
            (void)children_.TryRemoveAt(left - 1);
        }
    }

    return children_.TryPushBack(SharedPtr<GameplayTask>(child));
}

void GameplayTask::EndChildren(bool ownerFinished) noexcept {
    while (!children_.IsEmpty()) {
        const SharedPtr<GameplayTask> child = children_.Last();
        (void)children_.TryPopBack();
        // 다른 주인의 자식이면 그 주인은 끝나지 않았으므로 알려야 한다.
        if (ownerFinished && child->owner_ == owner_) {
            child->TaskOwnerEnded();
        } else {
            child->EndTask();
        }
    }
}

void GameplayTask::Activate() noexcept {
    LogCall("Activate");
}

void GameplayTask::OnDestroy(bool ownerFinished) noexcept {
    if (state_ == GameplayTaskState::Finished) {
        Log::Error(LogGameplayTasks, "{Task} OnDestroy called on a finished task", DebugName());
        return;
    }

    state_ = GameplayTaskState::Finished;
    (void)WithComponent([&](GameplayTasksComponent& component) noexcept {
        component.OnGameplayTaskDeactivated(*this);
    });
    EndChildren(ownerFinished);
}

void GameplayTask::Pause() noexcept {
    LogCall("Pause");
    state_ = GameplayTaskState::Paused;
    (void)WithComponent([&](GameplayTasksComponent& component) noexcept {
        component.OnGameplayTaskDeactivated(*this);
    });
}

void GameplayTask::Resume() noexcept {
    LogCall("Resume");
    state_ = GameplayTaskState::Active;
    const bool reached = WithComponent([&](GameplayTasksComponent& component) noexcept {
        component.OnGameplayTaskActivated(*this);
    });
    if (!reached) {
        Log::Error(LogGameplayTasks, "{Task} Resume called while TasksComponent is no longer valid",
                   DebugName());
    }
}

void GameplayTask::PerformActivation() noexcept {
    // UE PerformActivation.
    if (state_ == GameplayTaskState::Active) {
        Log::Warning(LogGameplayTasks,
                     "{Task} PerformActivation called while TaskState is already Active. Bailing "
                     "out.",
                     DebugName());
        return;
    }

    state_ = GameplayTaskState::Active;
    Activate();
    // Activate가 바로 끝냈으면 component에 알리지 않는다.
    if (!IsFinished()) {
        (void)WithComponent([&](GameplayTasksComponent& component) noexcept {
            component.OnGameplayTaskActivated(*this);
        });
    }
}

void GameplayTask::ActivateInTaskQueue() noexcept {
    switch (state_) {
    case GameplayTaskState::Uninitialized:
        Log::Error(LogGameplayTasks,
                   "GameplayTask::ActivateInTaskQueue Task {Task} passed for activation without "
                   "having InitTask called on it!",
                   DebugName());
        break;
    case GameplayTaskState::AwaitingActivation:
    case GameplayTaskState::Finished:
        // 끝난 task를 되살리는 것도 처음 활성화처럼 한다(UE).
        PerformActivation();
        break;
    case GameplayTaskState::Paused:
        Resume();
        break;
    case GameplayTaskState::Active:
        break;
    }
}

void GameplayTask::PauseInTaskQueue() noexcept {
    switch (state_) {
    case GameplayTaskState::Uninitialized:
        Log::Error(LogGameplayTasks,
                   "GameplayTask::PauseInTaskQueue Task {Task} passed for pausing without having "
                   "InitTask called on it!",
                   DebugName());
        break;
    case GameplayTaskState::AwaitingActivation:
    case GameplayTaskState::Paused:
        break;
    case GameplayTaskState::Active:
        Pause();
        break;
    case GameplayTaskState::Finished:
        Log::Warning(LogGameplayTasks,
                     "GameplayTask::PauseInTaskQueue Task {Task} being pause while already "
                     "marked as Finished",
                     DebugName());
        break;
    }
}

void GameplayTask::DetachFromComponent() noexcept {
    world_ = nullptr;
    component_ = {};
}

World& GameplayTask::GetWorld() const noexcept {
    if (world_ == nullptr) {
        platform::Fatal("GameplayTask::GetWorld called on a task without a world");
    }

    return *world_;
}

ObjectHandle GameplayTask::OwnerActor() const noexcept {
    ObjectHandle actor;
    if (WithOwner([&](IGameplayTaskOwner& owner) noexcept {
            actor = owner.GameplayTaskOwnerActor(this);
        })) {
        return actor;
    }

    (void)WithComponent([&](GameplayTasksComponent& component) noexcept {
        actor = component.GameplayTaskOwnerActor(this);
    });
    return actor;
}

ObjectHandle GameplayTask::AvatarActor() const noexcept {
    ObjectHandle actor;
    if (WithOwner([&](IGameplayTaskOwner& owner) noexcept {
            actor = owner.GameplayTaskAvatarActor(this);
        })) {
        return actor;
    }

    (void)WithComponent([&](GameplayTasksComponent& component) noexcept {
        actor = component.GameplayTaskAvatarActor(this);
    });
    return actor;
}

Result<void> GameplayTask::DescribeTo(String& out, NamePool* names) const noexcept {
    StringBuilder<> text(*allocator_);
    if (!RequiresPriorityOrResourceManagement()) {
        if (auto appended = text.TryAppend(DebugName()); !appended) {
            return appended;
        }

        return out.TryAppend(text.View());
    }

    StringView instance = "-";
    NameLease lease;
    if (!instanceName_.IsNone()) {
        instance = "?";
        if (names != nullptr) {
            auto acquired = names->Acquire(instanceName_);
            if (acquired) {
                lease = Move(acquired.Value());
                instance = lease.View();
            }
        }
    }

    String resources(*allocator_);
    if (auto described = requiredResources_.DescribeTo(resources); !described) {
        return described;
    }

    auto formatted = text.TryAppendFormat("{}:{} Pri:{} Owner:{}/{} Res:{}", DebugName(), instance,
                                          static_cast<uint32>(priority_), owner_.slot,
                                          owner_.generation, resources.View());
    if (!formatted) {
        return formatted;
    }

    return out.TryAppend(text.View());
}

} // namespace rocks
