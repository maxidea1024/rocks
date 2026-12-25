#include "AbilityKitSaveTestSupport.h"

#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityWatchHandle.h>
#include <Abilities/CallerMagnitude.generated.h>
#include <Abilities/CallerMagnitude.h>
#include <Abilities/EffectAdditional.generated.h>
#include <Abilities/EffectAdditional.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>

// 저장하지 않는 AbilityKit(AbilityKitOptions::savable)이 복구하는 동안 남는
// 시험이다(Docs/Design/Abilities 10.3절).
namespace rocks::test {

namespace ability_kit_keep_tests_file {

namespace {

using abilities_fixture::TestPowerSet;
using ability_test::AbilityLogs;
using ability_test::AxeStrength;
using ability_test::KitSaveScene;
using ability_test::OwnMaxHealth;
using ability_test::RaisedStrength;
using ability_test::Same;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using Kind = AbilityEffectEventKind;

constexpr AbilityKitOptions Unsaved{.savable = false};

// 저장하지 않는 토템이 최대 체력 +50인 오라를 걸고, 오라가 함께 떨어질 분노(마나 +10) 한 겹을 건다.
// 저주(마나 +1)도 분노 한 겹을 건다.
struct TotemScene : KitSaveScene {
    TotemScene() noexcept : rage(Buff("mana", 10.0f)), curse(assets.Effect()), totem(assets.Kit()) {
        assets.Edit(rage).stacking = EffectStacking::ByTarget;
        // 부르는 쪽이 넣는 크기라 저장에서 지우면 셈하지 못한다.
        const ObjectHandle amount = assets.Sub<CallerMagnitude>(curse);
        assets.Get<CallerMagnitude>(amount).name = assets.Text(AmountName);
        (void)assets.Modifier(curse, "mana", AttributeOp::Add, amount);
        assets.Edit(curse).durationPolicy = EffectDurationPolicy::Infinite;
        const ObjectHandle aura = Buff("maxHealth", ability_test::BoostHealth);
        for (const ObjectHandle owner : {aura, curse}) {
            EffectLink& link = assets.AddLink(assets.AddRule<EffectAdditional>(owner), rage);
            link.endWithOwner = true;
            link.stacksToRemove = 1;
        }

        assets.AddKitEffect(totem, aura);
    }

    AbilityEffectHandle Curse() noexcept {
        AbilityEffectSpec spec = SpecFrom(owner, curse);
        if (!spec.SetCallerValue(assets.Text(AmountName), 1.0f)) {
            platform::Fatal("Test caller value could not be set");
        }

        return Attach(owner, spec);
    }

    ObjectHandle rage;
    ObjectHandle curse;
    ObjectHandle totem;
};

// component의 효과가 낸 알림을 센다. 살아 있는 동안 듣는다.
struct EffectCount {
    EffectCount(KitSaveScene& scene, ObjectHandle component) noexcept {
        auto watcher = AbilitySystemComponent::EffectWatcher::TryCreate(
            scene.world.system, [this](const AbilityEffectEvent& event) noexcept {
                ++all;
                stacksChanged += event.kind == Kind::StacksChanged ? 1u : 0u;
            });
        auto watching = scene.world.Abilities(component).WatchEffects(Move(watcher.Value()));
        if (!watching) {
            platform::Fatal("Test effects could not be watched");
        }

        watch = Move(watching.Value());
    }

    EffectCount(const EffectCount&) = delete;
    EffectCount& operator=(const EffectCount&) = delete;

    uint32 all = 0;
    uint32 stacksChanged = 0;
    AbilityWatchHandle watch;
};

} // namespace

// savable을 끈 것은 저장에 없고, 복구해도 그대로 남는다.
TEST(AbilityKitKeep_KeepsWhatIsNotSaved) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle weapon = scene.world.Spawn();
    const AbilityKitHandle axe =
        scene.GiveKit(scene.axe, {.sourceObject = weapon, .savable = false});
    const AbilityKitHandle ring = scene.GiveKit(scene.ring);
    REQUIRE(scene.MaxHealth(scene.owner) == 170.0f);
    REQUIRE(abilities.SetAttributeBase(scene.strength, RaisedStrength));
    // 반지의 몫만 저장한다. 알릴 일도 아니다. 함께 가진 묶음의 값은 반지 때문에 저장한다.
    const AbilitySaveState saved = scene.Save(scene.owner);
    CHECK(logs.Took(0));
    REQUIRE(saved.kits.Size() == 1 && saved.effects.Size() == 1);
    CHECK(saved.kits[0].kit.asset == scene.assets.Get<AbilityKit>(scene.ring).Id());
    CHECK(saved.effects[0].stacks == 1 && saved.abilities.IsEmpty());

    REQUIRE(abilities.SetAttributeBase(scene.strength, 1.0f));
    CHECK(scene.Restore(scene.owner, saved).IsClean());
    CHECK(abilities.IsKitReady(axe) && abilities.KitSourceObject(axe) == weapon);
    CHECK(abilities.IsKitReady(ring) && scene.Strength(scene.owner) == RaisedStrength);
    CHECK(scene.MaxHealth(scene.owner) == 170.0f && scene.Given(scene.owner).Size() == 1);
    CHECK(Same(saved, scene.Save(scene.owner)));

    // 새 컴포넌트에는 저장한 것만 돌아온다.
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean() && scene.MaxHealth(second) == 110.0f);
    CHECK(scene.Find(second, scene.axe).IsNull() && scene.Given(second).IsEmpty());

    // 돌아온 뒤에도 준 만큼만 거둔다.
    CHECK(abilities.RemoveKit(axe) && scene.MaxHealth(scene.owner) == 110.0f);
    CHECK(scene.HasPower(scene.owner) && scene.Given(scene.owner).IsEmpty());
    CHECK(abilities.RemoveKit(ring) && scene.IsBare(scene.owner) && logs.Took(0));
}

// 저장하지 않는 것만 가진 묶음은 저장에도 없다. 복구해도 떨어지지 않고 지금 값이 남는다.
TEST(AbilityKitKeep_KeepsASetOfItsOwn) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle axe = scene.GiveKit(scene.axe, {.savable = false});
    const ObjectHandle set = abilities.FindAttributeSet(TypeIdOf<TestPowerSet>());
    const AbilitySaveState saved = scene.Save(scene.owner);
    CHECK(saved.kits.IsEmpty() && saved.effects.IsEmpty() && saved.abilities.IsEmpty());
    REQUIRE(abilities.SetAttributeBase(scene.strength, RaisedStrength));
    CHECK(scene.Restore(scene.owner, saved).IsClean());
    CHECK(abilities.FindAttributeSet(TypeIdOf<TestPowerSet>()) == set);
    CHECK(scene.HasAxe(scene.owner, RaisedStrength));
    // 묶음이 없는 컴포넌트에도 빠진 수치 없이 돌아온다.
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean() && scene.IsBare(second));
    CHECK(abilities.RemoveKit(axe) && scene.IsBare(scene.owner) && logs.Took(0));
}

// 같은 에셋을 저장하는 것과 저장하지 않는 것으로 받아도 handle이 섞이지 않는다.
TEST(AbilityKitKeep_KeepsHandlesOfTheSameAsset) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle first = scene.GiveKit(scene.axe);
    const AbilityKitHandle kept = scene.GiveKit(scene.axe, {.savable = false});
    REQUIRE(scene.MaxHealth(scene.owner) == 220.0f);
    const AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.kits.Size() == 1);
    CHECK(scene.Restore(scene.owner, saved).IsClean());
    CHECK(abilities.IsKitReady(first) && abilities.IsKitReady(kept));
    CHECK(scene.MaxHealth(scene.owner) == 220.0f && scene.Given(scene.owner).Size() == 2);
    CHECK(abilities.RemoveKit(kept) && scene.HasAxe(scene.owner, AxeStrength));
    // 저장에 없으면 저장하는 것만 사라진다.
    const AbilityKitHandle again = scene.GiveKit(scene.axe, {.savable = false});
    AbilitySaveState empty = scene.Save(scene.Fresh());
    CHECK(scene.Restore(scene.owner, empty).IsClean());
    CHECK(!abilities.HasKit(first) && abilities.IsKitReady(again));
    CHECK(scene.HasAxe(scene.owner, AxeStrength) && logs.Took(0));
}

// 즉시 효과는 다시 걸지 않는다. 바꾼 값은 저장한 수치에 이미 들었다.
TEST(AbilityKitKeep_DoesNotRepeatInstantEffects) {
    KitSaveScene scene;
    AbilityLogs logs;
    const ObjectHandle wound = scene.assets.Effect();
    (void)scene.assets.Modifier(wound, "health", AttributeOp::Add,
                                scene.assets.Leveled(wound, -10.0f));
    const ObjectHandle curse = scene.assets.Kit();
    scene.assets.AddKitEffect(curse, wound);
    scene.assets.AddKitEffect(curse, scene.boost);
    scene.Start();
    const AbilityKitHandle given = scene.GiveKit(curse, {.savable = false});
    REQUIRE(scene.Health(scene.owner) == 90.0f && scene.MaxHealth(scene.owner) == 150.0f);
    const AbilitySaveState saved = scene.Save(scene.owner);
    for (uint32 round = 0; round < 2; ++round) {
        CHECK(scene.Restore(scene.owner, saved).IsClean());
        CHECK(scene.Health(scene.owner) == 90.0f && scene.MaxHealth(scene.owner) == 150.0f);
    }

    CHECK(scene.Abilities().RemoveKit(given) && scene.Health(scene.owner) == 90.0f);
    CHECK(scene.MaxHealth(scene.owner) == OwnMaxHealth && logs.Took(0));
}

// 아직 읽는 중이던 것도 남아서, 다 읽으면 받는다.
TEST(AbilityKitKeep_KeepsWhatIsStillLoading) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    const AbilitySaveState saved = scene.Save(scene.owner);
    const AbilityStateLease lease = scene.Load(saved);
    const AbilityKitHandle axe = scene.Request(scene.axe, {.savable = false});
    REQUIRE(!scene.Abilities().IsKitReady(axe));
    CHECK(scene.Save(scene.owner).kits.IsEmpty());
    CHECK(scene.Abilities().RestoreState(saved, lease));
    CHECK(scene.Abilities().HasKit(axe) && !scene.HasPower(scene.owner));
    scene.Settle();
    CHECK(scene.Abilities().IsKitReady(axe) && scene.HasAxe(scene.owner, AxeStrength));
    CHECK(scene.Abilities().RemoveKit(axe) && scene.IsBare(scene.owner) && logs.Took(0));
}

// 복구가 다시 주는 가운데 빼면 모두 거둔다.
TEST(AbilityKitKeep_KeptKitMayBeRemovedDuringTheRestore) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle axe = scene.GiveKit(scene.axe, {.savable = false});
    const AbilitySaveState saved = scene.Save(scene.owner);
    for (const TestAbilityCall moment : {TestAbilityCall::Removed, TestAbilityCall::Granted}) {
        const AbilityKitHandle target =
            abilities.HasKit(axe) ? axe : scene.GiveKit(scene.axe, {.savable = false});
        uint32 calls = 0;
        scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
            if (call == moment && calls == 0) {
                ++calls;
                const auto removed = abilities.RemoveKit(target);
                // 지우는 동안에는 바꿀 수 없다.
                CHECK(moment == TestAbilityCall::Granted
                          ? removed.IsOk()
                          : !removed && removed.Error() == ErrorCode::Busy);
            }
        });
        CHECK(scene.Restore(scene.owner, saved).IsClean() && calls == 1);
        scene.probe.hook.Reset();
        if (moment == TestAbilityCall::Granted) {
            CHECK(!abilities.HasKit(target) && scene.IsBare(scene.owner));
        } else {
            CHECK(abilities.IsKitReady(target) && scene.HasAxe(scene.owner, AxeStrength));
        }
    }

    CHECK(logs.Took(0));
}

// 남는 AbilityKit은 어느 할당이 실패해도 목록을 떠나지 않는다. 덜 받았으면 다시 복구할 때 받는다.
TEST(AbilityKitKeep_KeptKitSurvivesAllocationFailure) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle axe = scene.GiveKit(scene.axe, {.savable = false});
    (void)scene.GiveKit(scene.ring);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const AbilityStateLease lease = scene.Load(saved);
    uint32 refused = 0;
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto restored = abilities.RestoreState(saved, lease);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        (void)logs.Took(0);
        CHECK(abilities.HasKit(axe));
        if (!restored) {
            ++refused;
            CHECK(restored.Error() == ErrorCode::OutOfMemory);
            CHECK(Same(saved, scene.Save(scene.owner)) && abilities.IsKitReady(axe));
            CHECK(scene.MaxHealth(scene.owner) == 170.0f);
        }

        CHECK(abilities.RestoreState(saved, lease) && abilities.IsKitReady(axe));
        CHECK(Same(saved, scene.Save(scene.owner)) && scene.MaxHealth(scene.owner) == 170.0f);
        CHECK(scene.Given(scene.owner).Size() == 1 && logs.Took(0));
    }

    CHECK(refused > 10);
}

// --- 남는 효과 ---

// 남는 효과가 올린 최대 체력까지 찬 체력은 복구해도 잘리지 않는다.
TEST(AbilityKitKeep_HealthAboveTheBaseStays) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle axe = scene.GiveKit(scene.axe, Unsaved);
    constexpr float Full = 160.0f;
    REQUIRE(scene.MaxHealth(scene.owner) == Full);
    REQUIRE(abilities.SetAttributeBase(scene.keys.health, Full));
    const AbilitySaveState saved = scene.Save(scene.owner);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(abilities.SetAttributeBase(scene.keys.health, 30.0f));
        CHECK(scene.Restore(scene.owner, saved).IsClean());
        CHECK(scene.Health(scene.owner) == Full && scene.HasAxe(scene.owner, AxeStrength));
    }

    CHECK(abilities.RemoveKit(axe) && scene.IsBare(scene.owner));
    CHECK(scene.Health(scene.owner) == OwnMaxHealth && logs.Took(0));
}

// 남는 효과는 떼었다가 다시 걸지 않는다. 남은 시간이 이어지고, 게임이 뗀 것은 돌아오지 않는다.
TEST(AbilityKitKeep_EffectsAreNotTouched) {
    KitSaveScene scene;
    AbilityLogs logs;
    const ObjectHandle rush = scene.Buff("mana", 5.0f);
    scene.assets.SetDuration(rush, 10.0f);
    scene.assets.AddKitEffect(scene.axe, rush);
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle axe = scene.GiveKit(scene.axe, Unsaved);
    const AbilitySaveState saved = scene.Save(scene.owner);
    Array<AbilityEffectHandle> effects = scene.Effects(scene.owner);
    REQUIRE(effects.Size() == 3);
    scene.Advance(4.0);
    REQUIRE(abilities.RemoveEffect(effects[0]));
    REQUIRE(scene.MaxHealth(scene.owner) == 110.0f);
    const auto before = abilities.EffectRemaining(effects[2]);
    REQUIRE(before.HasValue() && before.Value() < 7.0f);
    const AbilityStateLease lease = scene.Load(saved);
    {
        const EffectCount events(scene, scene.owner);
        const auto now = abilities.EffectRemaining(effects[2]);
        CHECK(abilities.RestoreState(saved, lease) && events.all == 0);
        const auto after = abilities.EffectRemaining(effects[2]);
        CHECK(now.HasValue() && after.HasValue() && now.Value() == after.Value());
    }

    CHECK(abilities.HasEffect(effects[1]) && scene.MaxHealth(scene.owner) == 110.0f);
    CHECK(scene.Given(scene.owner).Size() == 1 && scene.Mana(scene.owner) == 55.0f);
    scene.Advance(7.0);
    CHECK(!abilities.HasEffect(effects[2]) && scene.Mana(scene.owner) == 50.0f);
    CHECK(abilities.RemoveKit(axe) && scene.IsBare(scene.owner) && logs.Took(0));
}

// 저장한 몫이 남은 효과에 쌓인다. 한도를 넘는 만큼은 세어 알린다.
TEST(AbilityKitKeep_SavedStacksJoinTheKeptOnes) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle axe = scene.GiveKit(scene.axe, Unsaved);
    const AbilityKitHandle ring = scene.GiveKit(scene.ring);
    const AbilitySaveState one = scene.Save(scene.owner);
    const AbilityKitHandle second = scene.GiveKit(scene.ring);
    const AbilitySaveState two = scene.Save(scene.owner);
    REQUIRE(scene.MaxHealth(scene.owner) == 180.0f && two.effects.Size() == 1);
    const AbilityStateLease lease = scene.Load(one);
    {
        const EffectCount events(scene, scene.owner);
        const auto restored = abilities.RestoreState(one, lease);
        CHECK(restored && restored.Value().IsClean());
        CHECK(events.all == 1 && events.stacksChanged == 1);
    }

    CHECK(scene.MaxHealth(scene.owner) == 170.0f && !abilities.HasKit(second));
    CHECK(Same(one, scene.Save(scene.owner)) && logs.Took(0));

    REQUIRE(abilities.RemoveKit(ring));
    const AbilityKitHandle other = scene.GiveKit(scene.axe, Unsaved);
    const AbilityRestoreReport report = scene.Restore(scene.owner, two);
    CHECK(report.reducedStacks == 1 && report.skippedEffects == 0 && logs.Took(0, 1));
    CHECK(scene.MaxHealth(scene.owner) == 230.0f && scene.Effects(scene.owner).Size() == 3);
    CHECK(abilities.RemoveKit(axe) && abilities.RemoveKit(other));
    CHECK(scene.MaxHealth(scene.owner) == 110.0f);
    CHECK(abilities.RemoveKit(scene.Find(scene.owner, scene.ring)));
    CHECK(abilities.RemoveKit(scene.Find(scene.owner, scene.ring)));
    CHECK(scene.IsBare(scene.owner) && logs.Took(0));
}

// 남는 효과와 함께 떨어질 효과도 그 몫만큼 남는다.
TEST(AbilityKitKeep_LinkedEffectsStayWithTheirOwner) {
    TotemScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle totem = scene.GiveKit(scene.totem, Unsaved);
    REQUIRE(scene.Effects(scene.owner).Size() == 2 && scene.Mana(scene.owner) == 60.0f);
    const AbilitySaveState empty = scene.Save(scene.owner);
    CHECK(empty.effects.IsEmpty());
    (void)scene.Curse();
    REQUIRE(scene.Mana(scene.owner) == 71.0f);
    const AbilitySaveState cursed = scene.Save(scene.owner);
    REQUIRE(cursed.effects.Size() == 2);
    CHECK(scene.Restore(scene.owner, cursed).IsClean());
    CHECK(scene.Mana(scene.owner) == 71.0f && scene.MaxHealth(scene.owner) == 150.0f);
    CHECK(Same(cursed, scene.Save(scene.owner)));

    // 저주는 돌아온 뒤에도 자기 몫만 거둔다.
    const AssetId curseId = scene.assets.Edit(scene.curse).Id();
    for (const AbilityEffectHandle& effect : scene.Effects(scene.owner)) {
        const auto data = abilities.EffectData(effect);
        if (data && data->asset == curseId) {
            CHECK(abilities.RemoveEffect(effect));
        }
    }

    CHECK(scene.Effects(scene.owner).Size() == 2 && scene.Mana(scene.owner) == 60.0f);
    (void)scene.Curse();
    CHECK(scene.Restore(scene.owner, empty).IsClean() && scene.Mana(scene.owner) == 60.0f);
    CHECK(abilities.RemoveKit(totem) && scene.IsBare(scene.owner));
    CHECK(scene.Mana(scene.owner) == 50.0f && logs.Took(0));
}

// 끝내 셈하지 못한 효과는, 남은 효과가 받아들인 것에서도 자기 몫을 뺀다.
TEST(AbilityKitKeep_LostOwnersTakeTheirShareBack) {
    TotemScene scene;
    AbilityLogs logs;
    scene.Start();
    const AbilityKitHandle totem = scene.GiveKit(scene.totem, Unsaved);
    (void)scene.Curse();
    AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.effects.Size() == 2);
    for (AbilitySavedEffect& effect : saved.effects) {
        effect.callerValues.Clear();
    }

    const AbilityRestoreReport report = scene.Restore(scene.owner, saved);
    CHECK(report.skippedEffects == 1 && report.reducedStacks == 1);
    CHECK(scene.Effects(scene.owner).Size() == 2 && scene.Mana(scene.owner) == 60.0f);
    CHECK(scene.Abilities().RemoveKit(totem) && scene.IsBare(scene.owner));
    (void)logs.logs.Pump();
    CHECK(logs.sink.errors >= 1 && logs.sink.warnings == 1);
}

// --- 순서 ---

// 복구해도 받은 순서 그대로고, 같은 에셋이면 저장하는 것을 먼저 찾는다.
TEST(AbilityKitKeep_KitsStayInOrder) {
    KitSaveScene scene;
    AbilityLogs logs;
    const ObjectHandle gem = scene.KitWith(TypeIdOf<TestPowerSet>());
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle given[] = {scene.GiveKit(scene.axe, Unsaved), scene.GiveKit(gem),
                                      scene.GiveKit(gem, Unsaved), scene.GiveKit(scene.axe),
                                      scene.GiveKit(gem, Unsaved)};
    const auto isInOrder = [&]() noexcept {
        Array<AbilityKitHandle> kits(scene.world.system);
        bool same = abilities.GivenKits(kits).IsOk() && kits.Size() == 5;
        for (usize index = 0; same && index < kits.Size(); ++index) {
            same = kits[index] == given[index];
        }

        return same;
    };
    REQUIRE(isInOrder());
    CHECK(scene.Find(scene.owner, scene.axe) == given[3]);
    CHECK(scene.Find(scene.owner, gem) == given[1]);
    const AbilitySaveState saved = scene.Save(scene.owner);
    for (uint32 round = 0; round < 2; ++round) {
        CHECK(scene.Restore(scene.owner, saved).IsClean() && isInOrder());
        CHECK(scene.Find(scene.owner, scene.axe) == given[3]);
    }

    CHECK(abilities.RemoveKit(given[3]) && scene.Find(scene.owner, scene.axe) == given[0]);
    CHECK(logs.Took(0));
}

} // namespace ability_kit_keep_tests_file

} // namespace rocks::test
