#include "AbilityList.h"
#include "AbilityListScopes.h"
#include "AbilitySystemState.h"
#include "AbilityTaskAccess.h"
#include "AttributeSolver.h"
#include "Script/AbilityScriptWaits.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityTask.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GameplayTasks/GameplayTask.h>
#include <World/World.h>

// 능력이 쥔 task다(Docs/Design/Abilities 7.1절).
namespace rocks::detail {

namespace {

usize FindTaskSlot(const AbilityInstance& instance, const GameplayTask& task) noexcept {
    for (usize index = 0; index < instance.tasks.Size(); ++index) {
        if (instance.tasks[index].Get() == &task) {
            return index;
        }
    }

    return instance.tasks.Size();
}

} // namespace

Result<void> AbilityList::CheckTask(const AbilityInstance* instance) noexcept {
    if (AttributeSolver::IsSolving()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return instance != nullptr && instance->phase == Phase::Running
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> AbilityList::CheckSpawn(const AbilityInstance& instance) const noexcept {
    if (AttributeSolver::IsSolving()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!instance.commits) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return HasAuthority() ? Result<void>::Success()
                          : Result<void>::Failure(ErrorCode::WrongContext);
}

Result<void> AbilityList::StartTask(AbilityInstance& instance,
                                    const SharedPtr<AbilityTask>& task) noexcept {
    if (auto usable = CheckTask(&instance); !usable) {
        return usable;
    }

    // 기다리던 것이 이미 이루어졌으면 이 안에서 게임 코드를 부른다. 그 코드가 능력을 뺄 수 있다.
    const Lock lock(*this);
    const SharedPtr<AbilityInstance> held = instance.SharedFromThis();
    const uint64 run = held->run;
    const Nesting nesting(*world_);
    if (nesting.IsTooDeep()) {
        ReportGrant(*held->grant, "its tasks start each other too deep");
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    AbilityTaskAccess::Bind(*task, held, world_);
    if (auto prepared = AbilityTaskAccess::Prepare(*task); !prepared) {
        return prepared;
    }

    // Prepare가 만든 Actor의 게임 코드가 능력을 끝냈거나, 끝내고 새로 시작했을 수 있다.
    if (held->phase != Phase::Running || held->run != run) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // OnGameplayTaskInitialized가 실패하지 않는다.
    if (auto reserved = held->tasks.TryEnsureCapacity(held->tasks.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto started = task->InitTask(owner_.Component().GetWorld(), held->object,
                                      GameplayTaskPriority::Default);
        !started) {
        RemoveTask(*held, *task);
        return started;
    }

    if (task->IsFinished() || !HasTask(*held, *task)) {
        // 목록에 넣지 못했다.
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 함수를 부른 뒤에 목록에 넣으므로, 이 시작을 부른 바깥의 시작들이 넣을 자리까지 잡는다.
    if (auto reserved = owner_.Component().ReserveTaskLists(world_->depth); !reserved) {
        task->EndTask();
        return reserved;
    }

    task->ReadyForActivation();
    return Result<void>::Success();
}

bool AbilityList::CallFromTask(const SharedPtr<AbilityInstance>& instance, uint64 run, void* target,
                               void (*call)(void*) noexcept, Phase phase) noexcept {
    if (instance->run != run || instance->phase != phase || AttributeSolver::IsSolving()) {
        return false;
    }

    const Lock lock(*this);
    const Using use(instance);
    return Call(*instance, [&](Ability&) noexcept { call(target); });
}

void AbilityList::AddTask(AbilityInstance& instance, GameplayTask& task) noexcept {
    if (instance.phase != Phase::Running) {
        Log::Error(LogAbilities, "Ability {Asset} is not running, so {Task} ends at once",
                   instance.grant->asset, task.DebugName());
        return;
    }

    if (auto added = instance.tasks.TryPushBack(task.SharedFromThis()); !added) {
        Log::Error(LogAbilities,
                   "Ability {Asset} could not keep {Task}, which ends at once: {Error}",
                   instance.grant->asset, task.DebugName(), ErrorCodeName(added.Error()));
    }
}

void AbilityList::RemoveTask(AbilityInstance& instance, const GameplayTask& task) noexcept {
    if (const usize slot = FindTaskSlot(instance, task); slot < instance.tasks.Size()) {
        (void)instance.tasks.TryRemoveAt(slot);
    }
}

bool AbilityList::HasTask(const AbilityInstance& instance, const GameplayTask& task) noexcept {
    return FindTaskSlot(instance, task) < instance.tasks.Size();
}

void AbilityList::EndTasks(AbilityInstance& instance) noexcept {
    while (!instance.tasks.IsEmpty()) {
        const SharedPtr<GameplayTask> task = instance.tasks.Last();
        (void)instance.tasks.TryPopBack();
        task->TaskOwnerEnded();
        // 소유자가 끝낸 task는 OnGameplayTaskDeactivated로 알리지 않는다.
        AbilityScriptWaits::OnTaskEnded(instance, *task);
    }
}

Result<void> AbilityList::CheckDepth(const Nesting& nesting, const char* what) const noexcept {
    if (!nesting.IsTooDeep()) {
        return Result<void>::Success();
    }

    const AbilitySystemComponent& component = owner_.Component();
    Log::Error(LogAbilities, "The {What} of actor {Owner} cause each other too deep", what,
               component.GetWorld().GetEntityId(component.GetOwner()));
    return Result<void>::Failure(ErrorCode::CapacityExceeded);
}

// --- 확인 ---

Result<uint32> AbilityList::Answer(ConfirmAnswer answer) noexcept {
    if (auto usable = CheckUse(); !usable) {
        return Result<uint32>::Failure(usable.Error());
    }

    const Lock lock(*this);
    const Nesting nesting(*world_);
    if (auto shallow = CheckDepth(nesting, "confirmations"); !shallow) {
        return Result<uint32>::Failure(shallow.Error());
    }

    return Result<uint32>::Success(owner_.ConfirmWatches().Notify(
        [answer](bool cancelOnly) noexcept {
            return answer == ConfirmAnswer::Cancelled || !cancelOnly;
        },
        answer));
}

// --- 이름 붙은 상태 ---

uint32 AbilityList::SignalEndState(AbilityInstance& instance, Name state,
                                   const AbilityTask* except) noexcept {
    return instance.signals.Notify(
        [&](const AbilitySignalKey& key) noexcept {
            return key.signal == AbilitySignal::EndState && key.task != except &&
                   (state.IsNone() || key.state == state);
        },
        AbilitySignal::EndState);
}

Result<uint32> AbilityList::EndStates(AbilityInstance& instance, Name state) noexcept {
    if (auto usable = CheckTask(&instance); !usable) {
        return Result<uint32>::Failure(usable.Error());
    }

    // 상태의 함수가 능력을 뺄 수 있다.
    const Lock lock(*this);
    const SharedPtr<AbilityInstance> held = instance.SharedFromThis();
    const Nesting nesting(*world_);
    if (auto shallow = CheckDepth(nesting, "ability states"); !shallow) {
        return Result<uint32>::Failure(shallow.Error());
    }

    return Result<uint32>::Success(SignalEndState(*held, state, nullptr));
}

} // namespace rocks::detail
