#pragma once

#include "AbilityListTestSupport.h"
#include "AbilityPreloadTestSupport.h"

// 능력 에셋을 읽는 시험의 환경이다(Docs/Design/Abilities 11.4절).
namespace rocks::ability_test {

// 쿠킹한 능력과 효과를 읽는 World이고, 능력의 기록이다.
struct GrantPreloadScene : PreloadScene {
    explicit GrantPreloadScene(OuterSubsystemLookup outer = {},
                               Span<const WorldSubsystemType> extra = {}) noexcept
        : PreloadScene(outer, extra), journal(world.system) {
        auto heard = decltype(probe.onCall)::TryCreate(
            world.system,
            [this](TestAbilityCall call, const TestAbility& ability, bool cancelled) noexcept {
                journal.Add(call, ability, cancelled);
            });
        if (!heard) {
            platform::Fatal("Test function could not be made");
        }

        probe.onCall = Move(heard.Value());
    }

    ~GrantPreloadScene() {
        recording.Reset();
        EndWorld();
    }

    void Record(ObjectHandle component) noexcept {
        auto made = AbilitySystemComponent::AbilityWatcher::TryCreate(
            world.system, [this](const AbilityEvent& event) noexcept { journal.Add(event); });
        if (!made) {
            platform::Fatal("Test watcher could not be made");
        }

        auto watch = world.Abilities(component).WatchAbilities(Move(made.Value()));
        if (!watch) {
            platform::Fatal("Test watcher could not be added");
        }

        recording = Move(watch.Value());
    }

    SoftObjectRef<AbilityDefinition> Ability(AssetId asset, StringView path = {}) noexcept {
        SoftObjectRef<AbilityDefinition> ref(world.system);
        if (!ref.TryAssign(asset, path)) {
            platform::Fatal("Test asset reference could not be made");
        }

        return ref;
    }

    TestAbilityProbe probe;
    AbilityJournal journal;
    AbilityWatchHandle recording;
};

} // namespace rocks::ability_test
