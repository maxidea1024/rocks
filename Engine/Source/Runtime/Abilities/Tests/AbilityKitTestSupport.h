#pragma once

#include "AbilityListTestSupport.h"

#include <AbilitiesTestFixtures/TestPowerSet.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.h>
#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/AbilityKitHandle.h>
#include <Abilities/AbilityKitOptions.h>

// AbilityKit을 주고 빼는 시험의 환경이다(Docs/Design/Abilities 11.2.1절).
namespace rocks::ability_test {

using abilities_fixture::TestPowerSet;

// 컴포넌트는 TestVitalsSet만 갖고 시작한다. 시험의 AbilityKit은 TestPowerSet과 최대 체력을 바꾸는
// 효과, 능력을 준다.
struct KitScene : AbilityListScene {
    static constexpr float OwnMaxHealth = 100.0f;

    // 최대 체력을 amount만큼 더하는 끝없는 효과다. 두 번 걸면 둘이 붙는다.
    ObjectHandle Raising(float amount) noexcept {
        const ObjectHandle effect = assets.Effect();
        (void)assets.Modifier(effect, "maxHealth", AttributeOp::Add,
                              assets.Leveled(effect, amount));
        assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
        return effect;
    }

    // 같지만 한 효과에 쌓인다.
    ObjectHandle Stacking(float amount, uint32 limit = 0) noexcept {
        const ObjectHandle effect = Raising(amount);
        assets.Edit(effect).stacking = EffectStacking::ByTarget;
        assets.Edit(effect).stackLimit = limit;
        return effect;
    }

    // set 하나를 주는 AbilityKit이다.
    ObjectHandle KitWith(TypeId set) noexcept {
        const ObjectHandle kit = assets.Kit();
        (void)assets.AddKitSet(kit, set);
        return kit;
    }

    // TestPowerSet의 힘을 strength로 주는 AbilityKit이다.
    ObjectHandle PowerKit(float strength) noexcept {
        const ObjectHandle kit = assets.Kit();
        assets.AddInitial(assets.AddKitSet(kit, TypeIdOf<TestPowerSet>()), "strength", strength);
        return kit;
    }

    SharedPtr<const AbilityTemplateSet> BuiltKit(ObjectHandle kit) noexcept {
        auto made = assets.BuildKit(kit);
        if (!made) {
            platform::Fatal("Test ability kit could not be built");
        }

        return Move(made.Value());
    }

    // 주지 못하면 Fatal이다.
    AbilityKitHandle GiveKit(const SharedPtr<const AbilityTemplateSet>& kit,
                             const AbilityKitOptions& options = {}) noexcept {
        const auto given = Abilities().GiveKit(kit, options);
        if (!given) {
            platform::Fatal("Test ability kit could not be given");
        }

        return given.Value();
    }

    AbilityKitHandle GiveKit(ObjectHandle kit, const AbilityKitOptions& options = {}) noexcept {
        return GiveKit(BuiltKit(kit), options);
    }

    // 받은 것 가운데 첫째다. 없으면 null이다.
    AbilityKitHandle FirstKit() noexcept {
        Array<AbilityKitHandle> kits(world.system);
        if (!Abilities().GivenKits(kits)) {
            platform::Fatal("Test ability kits could not be listed");
        }

        return kits.IsEmpty() ? AbilityKitHandle{} : kits[0];
    }

    // effect를 자신에게 건다.
    void Apply(ObjectHandle effect) noexcept {
        const auto spec =
            Abilities().MakeEffectSpec(assets.Built(effect), AbilityTemplateSet::Root, 1.0f);
        if (!spec || !Abilities().ApplyEffect(spec.Value())) {
            platform::Fatal("Test effect could not be applied");
        }
    }

    // component가 붙인 효과의 수다.
    usize EffectCount() noexcept {
        Array<AbilityEffectHandle> effects(world.system);
        if (!Abilities().ActiveEffects(effects)) {
            platform::Fatal("Test effects could not be listed");
        }

        return effects.Size();
    }

    usize AbilityCount() noexcept {
        Array<AbilityHandle> given(world.system);
        if (!Abilities().GivenAbilities(given)) {
            platform::Fatal("Test abilities could not be listed");
        }

        return given.Size();
    }

    float MaxHealth() noexcept {
        return world.Current(component, keys.maxHealth);
    }

    bool HasPower() noexcept {
        return !Abilities().FindAttributeSet(TypeIdOf<TestPowerSet>()).IsNull();
    }

    float Strength() noexcept {
        return world.Current(component, strength);
    }

    // AbilityKit이 준 것이 아무것도 남지 않았는지다.
    bool IsBare() noexcept {
        return !HasPower() && EffectCount() == 0 && AbilityCount() == 0 &&
               MaxHealth() == OwnMaxHealth && FirstKit().IsNull();
    }

    VitalKeys keys;
    AttributeKey strength = AttributeKey::Of<TestPowerSet>("strength");
};

} // namespace rocks::ability_test
