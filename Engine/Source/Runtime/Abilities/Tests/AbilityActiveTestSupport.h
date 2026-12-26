#pragma once

#include "../Private/ActiveEffectList.h"
#include "AbilitySpecTestSupport.h"

#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEffectEvent.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>

// 붙은 효과를 다루는 시험의 환경이다(Docs/Design/Abilities 11.4절).
namespace rocks::ability_test {

// 받은 효과 알림의 기록이다.
struct EffectEvents {
    static constexpr usize Capacity = 128;

    struct Seen {
        AbilityEffectEventKind kind = AbilityEffectEventKind::Applied;
        AbilityEffectHandle effect{};
        ObjectHandle target{};
        uint32 oldStacks = 0;
        uint32 stacks = 0;
        AbilityEffectRemoval removal = AbilityEffectRemoval::None;
        bool inhibited = false;
    };

    void Add(const AbilityEffectEvent& event) noexcept {
        if (count < Capacity) {
            seen[count++] = Seen{event.kind,   event.effect,  event.target,   event.oldStacks,
                                 event.stacks, event.removal, event.inhibited};
        }
    }

    // 지난 확인 뒤 받은 것이 정확히 kinds인지다. 본 것은 비운다. seen은 남으므로 바로 뒤에 읽어도
    // 된다.
    bool Took(std::initializer_list<AbilityEffectEventKind> kinds) noexcept {
        bool matched = count == kinds.size();
        usize index = 0;
        for (const AbilityEffectEventKind kind : kinds) {
            matched = matched && seen[index].kind == kind;
            ++index;
        }

        count = 0;
        return matched;
    }

    // 지난 확인 뒤 받은 kind의 수다. 비우지 않는다.
    usize CountOf(AbilityEffectEventKind kind) const noexcept {
        usize found = 0;
        for (usize index = 0; index < count; ++index) {
            found += seen[index].kind == kind ? 1u : 0u;
        }

        return found;
    }

    Seen seen[Capacity]{};
    usize count = 0;
};

// 원본이 효과를 쓰고 대상이 받는다. 둘 다 체력 100, 최대 체력 100, 마나 50이다.
struct ActiveScene : SpecScene {
    AbilitySystemComponent& Target() noexcept {
        return world.Abilities(target);
    }

    detail::ActiveEffectList& Effects() noexcept {
        return world.State(target).Effects();
    }

    float Health() noexcept {
        return world.Current(target, keys.health);
    }

    float MaxHealth() noexcept {
        return world.Current(target, keys.maxHealth);
    }

    float Mana() noexcept {
        return world.Current(target, keys.mana);
    }

    // World의 시간을 한 번에 흘린다. 실패하면 Fatal이다.
    void Advance(double seconds) noexcept {
        if (!world.Frame(seconds)) {
            platform::Fatal("Test world did not tick");
        }
    }

    // from이 쓰는 effect의 적용 값이다.
    AbilityEffectSpec SpecOf(ObjectHandle data, ObjectHandle from, float level = 1.0f) noexcept {
        auto made = world.Abilities(from).MakeEffectSpec(assets.Built(data),
                                                         AbilityTemplateSet::Root, level);
        if (!made) {
            platform::Fatal("Test effect spec could not be made");
        }

        return Move(made.Value());
    }

    // 대상에 적용한다. 오류면 Fatal이다. 거절은 그대로 돌려준다.
    AbilityEffectApplied Apply(const AbilityEffectSpec& spec) noexcept {
        auto applied = Target().ApplyEffect(spec);
        if (!applied) {
            platform::Fatal("Test effect could not be applied");
        }

        return applied.Value();
    }

    AbilityEffectApplied Apply(float level = 1.0f) noexcept {
        return Apply(Spec(level));
    }

    // effect에 레벨과 상관없는 크기의 변경을 더한다.
    EffectModifier& Change(ObjectHandle data, StringView attribute, AttributeOp op,
                           float value) noexcept {
        return assets.Get<EffectModifier>(
            assets.Modifier(data, attribute, op, assets.Leveled(data, value)));
    }

    // effect를 끝없이 붙는 효과로 바꾼다.
    AbilityEffect& MakeInfinite(ObjectHandle data) noexcept {
        AbilityEffect& edit = assets.Edit(data);
        edit.durationPolicy = EffectDurationPolicy::Infinite;
        return edit;
    }

    AbilityEffect& MakeTimed(ObjectHandle data, float seconds) noexcept {
        assets.SetDuration(data, seconds);
        return assets.Edit(data);
    }

    template <class Function>
    AbilitySystemComponent::EffectWatcher Watcher(Function function) noexcept {
        auto made = AbilitySystemComponent::EffectWatcher::TryCreate(world.system, Move(function));
        if (!made) {
            platform::Fatal("Test watcher could not be made");
        }

        return Move(made.Value());
    }

    // component의 모든 효과 알림에 function을 건다.
    template <class Function>
    AbilityWatchHandle Watch(ObjectHandle component, Function function) noexcept {
        auto watch = world.Abilities(component).WatchEffects(Watcher(Move(function)));
        if (!watch) {
            platform::Fatal("Test watcher could not be added");
        }

        return Move(watch.Value());
    }

    AbilityWatchHandle Record(ObjectHandle component, EffectEvents& events) noexcept {
        return Watch(component,
                     [&events](const AbilityEffectEvent& event) noexcept { events.Add(event); });
    }

    // 대상 컴포넌트를 World에서 바로 뺀다. 알림을 받는 함수 안에서 부른다. 뒤에는 Target을 쓰지
    // 못한다.
    void LeaveNow() noexcept {
        if (!world.world->DestroyComponent(target) || !world.world->Settle()) {
            platform::Fatal("Test component did not leave the World");
        }
    }

    // 대상에 붙어 있는 효과의 수다.
    usize Count() noexcept {
        Array<AbilityEffectHandle> found(world.system);
        if (!Target().ActiveEffects(found)) {
            platform::Fatal("Test effects could not be listed");
        }

        return found.Size();
    }
};

} // namespace rocks::ability_test
