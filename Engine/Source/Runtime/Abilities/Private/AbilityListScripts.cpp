#include "AbilityList.h"
#include "AbilityListScopes.h"

#include <Abilities/AbilitiesLog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <World/World.h>

// Sparks 능력이 끝난 뒤의 일이다(Docs/Design/Abilities 9.1절).
namespace rocks::detail {

void AbilityList::CancelScriptWaits(const AbilityInstance& instance) noexcept {
    // 놓은 객체의 것은 World가 취소했다.
    if (instance.isScript && instance.grant != nullptr) {
        world_->world.CancelPendingScriptCalls(instance.object);
    }
}

void AbilityList::SettleEndedScript(const SharedPtr<AbilityInstance>& instance) noexcept {
    if (!instance->isScript || instance->grant == nullptr) {
        return;
    }

    CancelScriptWaits(*instance);
    // PerExecution의 객체는 곧 놓으므로 다시 시작할 일이 없다.
    if (instance.Get() != instance->grant->primary.Get()) {
        return;
    }

    if (auto waiting = WaitForScripts(instance); !waiting) {
        Log::Error(LogAbilities,
                   "Ability {Asset} ended inside a script, but the rest of that script could not "
                   "be watched ({Error}); what it still starts may outlive the ability",
                   instance->grant->asset, ErrorCodeName(waiting.Error()));
    }
}

Result<void> AbilityList::WaitForScripts(const SharedPtr<AbilityInstance>& instance) noexcept {
    AbilityWorldState& state = *world_;
    if (instance->waitsForScripts || state.closing || !state.world.InScriptEntry()) {
        return Result<void>::Success();
    }

    if (auto added = state.scriptWaiters.TryPushBack(WeakPtr<AbilityInstance>(instance)); !added) {
        return added;
    }

    if (!state.asksWorld) {
        const auto asked = state.world.RunAfterScriptCall(&AbilityList::OnScriptsReturned, &state);
        if (!asked) {
            (void)state.scriptWaiters.TryPopBack();
            return Result<void>::Failure(asked.Error());
        }

        state.asksWorld = true;
    }

    instance->waitsForScripts = true;
    return Result<void>::Success();
}

void AbilityList::OnScriptsReturned(void* context) noexcept {
    AbilityWorldState& state = *static_cast<AbilityWorldState*>(context);
    state.asksWorld = false;
    // 아래에서 시작한 능력이 또 기다리면 새 목록에 들어간다.
    Array<WeakPtr<AbilityInstance>> waiters = Move(state.scriptWaiters);
    for (const WeakPtr<AbilityInstance>& waiter : waiters) {
        const SharedPtr<AbilityInstance> instance = waiter.Lock();
        if (!instance) {
            continue;
        }

        instance->waitsForScripts = false;
        if (instance->grant == nullptr) {
            continue;
        }

        AbilityGrant& grant = *instance->grant;
        grant.scriptReturns = grant.scriptReturnFrame == state.frame ? grant.scriptReturns + 1 : 1;
        grant.scriptReturnFrame = state.frame;
        AbilityList& list = instance->list;
        if (!instance->IsActive()) {
            list.CancelScriptWaits(*instance);
        }

        list.hasEnded_ = list.hasEnded_ || grant.nextTemplates;
        // 풀리면서 새 사본으로 바꾸고 기다리던 시작을 한다.
        const Lock lock(list);
    }
}

} // namespace rocks::detail
