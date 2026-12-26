#pragma once

#include "AbilityGrantPreloadTestSupport.h"
#include "AbilityScriptTestSupport.h"

#include <Abilities/EffectAssetTags.generated.h>
#include <Abilities/EffectAssetTags.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Base/InitializerList.h>

// Sparks의 Actor가 능력 컴포넌트를 쓰는 시험의 환경이다(Docs/Design/Abilities 9.4절, 11.4절).
namespace rocks::ability_test {

// 에셋 여섯 개와, 그것을 쓰는 스크립트와 능력 컴포넌트가 있는 World다. 능력 클래스는
// TestAbility(C++)이고 끝내 줄 때까지 돈다.
struct ScriptSystemScene : AbilityScripts, GrantPreloadScene {
    // 에셋의 순서다.
    // 끝없이 붙는다. 최대 체력 +20, 자신의 태그 Ability.Dash, 대상에 주는 태그 State.Rooted.
    static constexpr uint64 Boost = 1;
    // BurnSeconds 동안 붙는다. 마나에 쓰는 쪽이 준 크기 Drain을 더한다.
    static constexpr uint64 Burn = 2;
    // 체력 -10의 즉시 효과다.
    static constexpr uint64 Hurt = 3;
    // 태그가 Ability.Dash인 능력과 Ability.Attack.Heavy인 능력이다.
    static constexpr uint64 Dash = 4;
    static constexpr uint64 Slash = 5;
    // Boost를 걸고 Dash를 준다.
    static constexpr uint64 Kit = 6;
    static constexpr float BurnSeconds = 5.0f;

    explicit ScriptSystemScene(const NamedProgram& used) noexcept
        : AbilityScripts(used), GrantPreloadScene(Outer(), Subsystems()) {
        const ObjectHandle boost = AddMaxHealth(20.0f, EffectDurationPolicy::Infinite);
        assets.AddTag(assets.AddRule<EffectAssetTags>(boost).tags, "Ability.Dash");
        assets.AddTag(assets.AddRule<EffectGrantedTags>(boost).tags, "State.Rooted");
        const ObjectHandle burn = assets.Effect();
        const ObjectHandle drain = assets.Sub<CallerMagnitude>(burn);
        assets.Get<CallerMagnitude>(drain).name = assets.Text("Drain");
        (void)assets.Modifier(burn, "mana", AttributeOp::Add, drain);
        assets.SetDuration(burn, BurnSeconds);
        const ObjectHandle hurt = assets.Effect();
        (void)assets.Modifier(hurt, "health", AttributeOp::Add, assets.Leveled(hurt, -10.0f));
        const ObjectHandle dash = assets.Definition();
        assets.AddTag(assets.EditDefinition(dash).abilityTags, "Ability.Dash");
        const ObjectHandle slash = assets.Definition();
        assets.AddTag(assets.EditDefinition(slash).abilityTags, "Ability.Attack.Heavy");
        const ObjectHandle kit = assets.Kit();
        assets.AddKitEffect(kit, boost);
        assets.AddKitAbility(kit, dash);
        Publish();
        component = world.MakeWith<TestVitalsSet>();
        ready = AttachTo(world) && world.Frame();
    }

    AbilitySystemComponent& Abilities() noexcept {
        return world.Abilities(component);
    }

    // 에셋을 모두 읽어 쥐고 있는다. 부르지 않으면 스크립트가 읽는다.
    void Load() noexcept {
        for (const uint64 effect : {Boost, Burn, Hurt}) {
            Hold(Subsystem().Preload(Ref(Id(effect))));
        }

        for (const uint64 definition : {Dash, Slash}) {
            Hold(Subsystem().Preload(Ability(Id(definition))));
        }

        SoftObjectRef<AbilityKit> kit(world.system);
        if (!kit.TryAssign(Id(Kit), StringView())) {
            platform::Fatal("Test asset reference could not be made");
        }

        Hold(Subsystem().Preload(kit));
        Settle();
    }

    // className(Checker 파생)의 Actor다. 다음 Frame에 Run을 부른다. 필드 Checker.Subject이
    // component다.
    ObjectHandle SpawnChecker(StringView className) noexcept {
        const ObjectHandle made = SpawnScript(className);
        SetObject(made, "Checker.Subject", component);
        return made;
    }

    // checker의 Run이 checks개를 확인했고 모두 맞았는지다.
    bool Checked(ObjectHandle checker, int32 checks) noexcept {
        return IntIs(checker, "Checker.Failed", 0) && IntIs(checker, "Checker.Checks", checks);
    }

    // 컴파일해 붙였는지다.
    bool ready = false;
    ObjectHandle component;

private:
    void Hold(Result<AbilityTemplateLease>&& lease) noexcept {
        if (!lease || held_ == AssetCount) {
            platform::Fatal("Test asset could not be requested");
        }

        leases_[held_++] = Move(lease.Value());
    }

    static constexpr usize AssetCount = 6;

    AbilityTemplateLease leases_[AssetCount];
    usize held_ = 0;
};

} // namespace rocks::ability_test
