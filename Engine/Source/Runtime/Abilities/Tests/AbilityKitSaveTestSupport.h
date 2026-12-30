#pragma once

#include "AbilitySaveTestSupport.h"

#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilityKit.h>
#include <Abilities/AbilityKitHandle.h>
#include <Abilities/AbilityKitOptions.h>
#include <Abilities/AbilityKitTemplate.h>
#include <AbilitiesTestFixtures/TestPowerSet.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>

namespace rocks::ability_test {

inline constexpr float OwnMaxHealth = 100.0f;
inline constexpr float BoostHealth = 50.0f;
inline constexpr float ChargeHealth = 10.0f;
inline constexpr uint32 ChargeLimit = 3;
inline constexpr float AxeStrength = 25.0f;
inline constexpr float RaisedStrength = 40.0f;
// 반지만 준 TestPowerSet의 힘이다. 클래스의 기본값이다.
inline constexpr float RingStrength = 10.0f;

// 도끼는 힘 25인 TestPowerSet, 최대 체력 +50, 쌓이는 최대 체력 +10, 능력 하나를 준다. 반지는
// TestPowerSet과 쌓이는 최대 체력 +10을 준다.
struct KitSaveScene : SaveScene {
    KitSaveScene() noexcept
        : boost(Buff("maxHealth", BoostHealth)), charge(Buff("maxHealth", ChargeHealth)),
          dash(assets.Definition()), axe(assets.Kit()), ring(assets.Kit()) {
        assets.Edit(charge).stacking = EffectStacking::ByTarget;
        assets.Edit(charge).stackLimit = ChargeLimit;
        assets.AddInitial(assets.AddKitSet(axe, TypeIdOf<abilities_fixture::TestPowerSet>()),
                          "strength", AxeStrength);
        assets.AddKitEffect(axe, boost);
        assets.AddKitEffect(axe, charge);
        assets.AddKitAbility(axe, dash);
        (void)assets.AddKitSet(ring, TypeIdOf<abilities_fixture::TestPowerSet>());
        assets.AddKitEffect(ring, charge);
    }

    AbilitySystemComponent& Abilities() noexcept {
        return world.Abilities(owner);
    }

    SoftObjectRef<AbilityKit> KitRef(ObjectHandle kit) noexcept {
        SoftObjectRef<AbilityKit> ref(world.system);
        if (!ref.TryAssign(assets.Get<AbilityKit>(kit).Id(), {})) {
            platform::Fatal("Test asset reference could not be made");
        }

        return ref;
    }

    // owner가 받는다. 읽지는 않는다. 주지 못하면 Fatal이다.
    AbilityKitHandle Request(ObjectHandle kit, const AbilityKitOptions& options = {}) noexcept {
        const auto given = Abilities().GiveKit(KitRef(kit), options);
        if (!given) {
            platform::Fatal("Test ability kit could not be given");
        }

        return given.Value();
    }

    AbilityKitHandle GiveKit(ObjectHandle kit, const AbilityKitOptions& options = {}) noexcept {
        const AbilityKitHandle given = Request(kit, options);
        Settle();
        return given;
    }

    AbilityKitHandle Find(ObjectHandle component, ObjectHandle kit) noexcept {
        return world.Abilities(component).FindKit(KitRef(kit));
    }

    bool HasPower(ObjectHandle component) noexcept {
        return !world.Abilities(component)
                    .FindAttributeSet(TypeIdOf<abilities_fixture::TestPowerSet>())
                    .IsNull();
    }

    float Strength(ObjectHandle component) noexcept {
        return world.Current(component, strength);
    }

    // component가 도끼 하나가 준 것을 모두 가졌는지다. 힘은 power다.
    bool HasAxe(ObjectHandle component, float power) noexcept {
        return HasPower(component) && Strength(component) == power &&
               Effects(component).Size() == 2 && Given(component).Size() == 1 &&
               MaxHealth(component) == OwnMaxHealth + BoostHealth + ChargeHealth;
    }

    // AbilityKit이 준 것이 아무것도 남지 않았는지다.
    bool IsBare(ObjectHandle component) noexcept {
        Array<AbilityKitHandle> kits(world.system);
        return world.Abilities(component).GivenKits(kits) && kits.IsEmpty() &&
               !HasPower(component) && Effects(component).IsEmpty() && Given(component).IsEmpty() &&
               MaxHealth(component) == OwnMaxHealth;
    }

    template <class Function>
    void OnCall(Function function) noexcept {
        auto made = decltype(probe.hook)::TryCreate(world.system, Move(function));
        if (!made) {
            platform::Fatal("Test function could not be made");
        }

        probe.hook = Move(made.Value());
    }

    // set만 주는 AbilityKit이다. Start 전에 만든다.
    ObjectHandle KitWith(TypeId set) noexcept {
        const ObjectHandle kit = assets.Kit();
        (void)assets.AddKitSet(kit, set);
        return kit;
    }

    // component의 체력 묶음이 바로 Set인지다.
    template <class Set>
    bool HasExactly(ObjectHandle component) noexcept {
        const ObjectHandle set =
            world.Abilities(component).FindAttributeSet(TypeIdOf<TestVitalsSet>());
        const ObjectAccessScope scope(world.world->Access());
        const auto type = world.world->Objects().AcquireType(world.world->Access(), set);
        return type && type.Value().Id() == TypeIdOf<Set>();
    }

    ObjectHandle boost;
    ObjectHandle charge;
    ObjectHandle dash;
    ObjectHandle axe;
    ObjectHandle ring;
    AttributeKey strength = AttributeKey::Of<abilities_fixture::TestPowerSet>("strength");
};

} // namespace rocks::ability_test
