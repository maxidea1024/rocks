#include "AbilityList.h"
#include "AbilityListScopes.h"
#include "AbilitySystemState.h"
#include "AbilityTaskAccess.h"
#include "AttributeSolver.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityTask.h>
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

Result<void> AbilityList::StartTask(AbilityInstance& instance,
                                    const SharedPtr<AbilityTask>& task) noexcept {
    if (auto usable = CheckTask(&instance); !usable) {
        return usable;
    }

    // 기다리던 것이 이미 이루어졌으면 이 안에서 게임 코드를 부른다. 그 코드가 능력을 뺄 수 있다.
    const Lock lock(*this);
    const SharedPtr<AbilityInstance> held = instance.SharedFromThis();
    const Nesting nesting(*world_);
    if (nesting.IsTooDeep()) {
        ReportGrant(*held->grant, "its tasks start each other too deep");
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // OnGameplayTaskInitialized가 실패하지 않는다.
    if (auto reserved = held->tasks.TryReserve(held->tasks.Size() + 1); !reserved) {
        return reserved;
    }

    AbilityTaskAccess::Bind(*task, held, world_);
    if (auto prepared = AbilityTaskAccess::Prepare(*task); !prepared) {
        return prepared;
    }

    if (auto started = task->InitTask(owner_.Component().GetWorld(), held->object,
                                      GameplayTaskPriority::Default);
        !started) {
        RemoveTask(*held, *task);
        return started;
    }

    if (task->IsFinished()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    task->ReadyForActivation();
    return Result<void>::Success();
}

bool AbilityList::CallFromTask(const SharedPtr<AbilityInstance>& instance, uint64 run, void* target,
                               void (*call)(void*) noexcept) noexcept {
    if (instance->run != run || !CheckTask(instance.Get())) {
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
    }
}

} // namespace rocks::detail
