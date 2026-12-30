#include "../AbilityList.h"
#include "AbilityScriptLog.h"
#include "AbilityScriptWaits.h"
#include "FindAbilityWorldSystem.h"

#include <Abilities/Ability.h>
#include <Abilities/Script/AbilityWait.generated.h>
#include <Abilities/Script/AbilityWorldSystem.generated.h>
#include <Abilities/Script/AbilityWorldSystem.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks::detail {

SharedPtr<AbilityWaitRecord> AbilityScriptWaits::Make(Ability& ability, StringView function,
                                                      bool once, TypeId type) noexcept {
    const auto make = [&]() noexcept -> Result<SharedPtr<AbilityWaitRecord>> {
        using Made = Result<SharedPtr<AbilityWaitRecord>>;
        // 능력 체계가 만든 객체가 아니면 어느 World의 것인지도 모른다.
        World* const world = ability.world_;
        const ObjectHandle system =
            world != nullptr ? FindAbilityWorldSystem(*world) : ObjectHandle{};
        const auto board =
            world != nullptr
                ? world->With<AbilityWorldSystem>(
                      system,
                      [](const AbilityWorldSystem& value) noexcept { return value.WaitBoard(); })
                : Result<SharedPtr<AbilityWaitBoard>>::Failure(ErrorCode::NotReady);
        if (!board || !board.Value()) {
            return Made::Failure(ErrorCode::NotReady);
        }

        auto object = world->Objects().NewObject<AbilityWait>(world->Access(), type);
        if (!object) {
            return Made::Failure(object.Error());
        }

        if (auto reserved = board.Value()->Reserve(); !reserved) {
            return Made::Failure(reserved.Error());
        }

        auto record = SharedPtr<AbilityWaitRecord>::TryMake(world->Objects().ObjectAllocator(),
                                                            *world, board.Value(),
                                                            Move(object.Value()), function, once);
        if (!record) {
            // 자리를 놓을 record가 없다.
            board.Value()->Release();
            return record;
        }

        (void)world->With<AbilityWait>(
            record.Value()->object.Handle(), [&](AbilityWait& wait) noexcept {
                wait.world_ = world;
                wait.record_ = WeakPtr<AbilityWaitRecord>(record.Value());
                if (once && ability.instance_ != nullptr) {
                    wait.owner_ = WeakPtr<AbilityInstance>(ability.instance_->SharedFromThis());
                    wait.run_ = ability.instance_->run;
                }
            });
        return record;
    };
    auto made = make();
    if (!made) {
        WarnAbilityScript("Ability", function, made.Error());
        return {};
    }

    return Move(made.Value());
}

AbilityScriptWaits::Run
AbilityScriptWaits::Join(Ability& ability, const SharedPtr<AbilityWaitRecord>& record) noexcept {
    auto joined = AbilityList::CheckTask(ability.instance_);
    if (joined) {
        joined = ability.instance_->scriptWaits.TryPushBack(SharedPtr<AbilityWaitRecord>(record));
    }

    if (!joined) {
        record->Warn(joined.Error());
        record->Finish(true);
        return {};
    }

    return {ability.instance_->SharedFromThis(), ability.instance_->run};
}

void AbilityScriptWaits::Settle(const Run& run, const SharedPtr<AbilityWaitRecord>& record,
                                Result<SharedPtr<GameplayTask>>&& started) noexcept {
    AbilityInstance& instance = *run.instance;
    if (started && !started.Value()->IsFinished()) {
        record->task = WeakPtr<GameplayTask>(started.Value());
        return;
    }

    if (!started) {
        record->Warn(started.Error());
    }

    // 시작하는 가운데 끝났다. 능력이 끝났거나 다시 시작했을 수도 있다.
    Forget(instance, *record);
    record->Finish(!started || instance.run != run.run ||
                   instance.phase != AbilityInstance::Phase::Running);
}

void AbilityScriptWaits::OnTaskEnded(AbilityInstance& instance, const GameplayTask& task) noexcept {
    for (usize index = 0; index < instance.scriptWaits.Size(); ++index) {
        const SharedPtr<AbilityWaitRecord> record = instance.scriptWaits[index];
        if (record->task.Lock().Get() == &task) {
            (void)instance.scriptWaits.TryRemoveAt(index);
            record->Finish(instance.phase != AbilityInstance::Phase::Running);
            return;
        }
    }
}

void AbilityScriptWaits::Forget(AbilityInstance& instance,
                                const AbilityWaitRecord& record) noexcept {
    for (usize index = 0; index < instance.scriptWaits.Size(); ++index) {
        if (instance.scriptWaits[index].Get() == &record) {
            (void)instance.scriptWaits.TryRemoveAt(index);
            return;
        }
    }
}

} // namespace rocks::detail
