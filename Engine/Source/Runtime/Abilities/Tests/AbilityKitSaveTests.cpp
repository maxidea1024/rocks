#include "../Private/Script/AbilityStateText.h"
#include "AbilitySaveTestSupport.h"

#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilityKit.h>
#include <Abilities/AbilityKitHandle.h>
#include <Abilities/AbilityKitOptions.h>
#include <Abilities/AbilityKitTemplate.h>
#include <AbilitiesTestFixtures/TestPowerSet.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Gameplay/GameplayTypes.h>

// 받은 AbilityKit을 저장하고 복구하는 시험이다(Docs/Design/Abilities 10.1–10.3절, ABD19).
namespace rocks::test {

namespace ability_kit_save_tests_file {

namespace {

using abilities_fixture::TestPowerSet;
using ability_test::AbilityLogs;
using ability_test::Same;
using ability_test::SaveScene;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using Kind = AbilityEffectEventKind;

// 매니페스트에 없는 에셋이다.
constexpr uint64 MissingPackage = 0x3f;
constexpr float OwnMaxHealth = 100.0f;
constexpr float BoostHealth = 50.0f;
constexpr float ChargeHealth = 10.0f;
constexpr uint32 ChargeLimit = 3;
constexpr float AxeStrength = 25.0f;
constexpr float RaisedStrength = 40.0f;

// 도끼는 힘 25인 TestPowerSet, 최대 체력 +50, 쌓이는 최대 체력 +10, 능력 하나를 준다. 반지는
// TestPowerSet과 쌓이는 최대 체력 +10을 준다.
struct KitSaveScene : SaveScene {
    KitSaveScene() noexcept
        : boost(Buff("maxHealth", BoostHealth)), charge(Buff("maxHealth", ChargeHealth)),
          dash(assets.Definition()), axe(assets.Kit()), ring(assets.Kit()) {
        assets.Edit(charge).stacking = EffectStacking::ByTarget;
        assets.Edit(charge).stackLimit = ChargeLimit;
        assets.AddInitial(assets.AddKitSet(axe, TypeIdOf<TestPowerSet>()), "strength", AxeStrength);
        assets.AddKitEffect(axe, boost);
        assets.AddKitEffect(axe, charge);
        assets.AddKitAbility(axe, dash);
        (void)assets.AddKitSet(ring, TypeIdOf<TestPowerSet>());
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
        return !world.Abilities(component).FindAttributeSet(TypeIdOf<TestPowerSet>()).IsNull();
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

    ObjectHandle boost;
    ObjectHandle charge;
    ObjectHandle dash;
    ObjectHandle axe;
    ObjectHandle ring;
    AttributeKey strength = AttributeKey::Of<TestPowerSet>("strength");
};

} // namespace

// --- 왕복 ---

TEST(AbilityKitSave_ComesBackWithWhatItGave) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle weapon = scene.world.Spawn();
    const AbilityKitHandle axe = scene.GiveKit(scene.axe, {.sourceObject = weapon});
    REQUIRE(scene.HasAxe(scene.owner, AxeStrength));
    REQUIRE(abilities.SetAttributeBase(scene.strength, RaisedStrength));
    const AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.kits.Size() == 1);
    const AbilitySavedKit& kit = saved.kits[0];
    CHECK(kit.kit.asset == scene.assets.Get<AbilityKit>(scene.axe).Id() && kit.given);
    CHECK(kit.sourceObject.kind == AbilitySavedObjectKind::World);
    REQUIRE(kit.effects.Size() == 2 && kit.abilities.Size() == 1);
    CHECK(kit.effects[0].effect == 0 && kit.effects[0].stacks == 1);
    CHECK(kit.effects[1].effect == 1 && kit.effects[1].stacks == 1 && kit.abilities[0] == 0);
    String text(scene.world.system);
    REQUIRE(detail::AbilityStateText::Write(*scene.world.world, saved, text));
    const auto read = detail::AbilityStateText::Read(*scene.world.world, text.View());
    REQUIRE(read);
    CHECK(Same(saved, read.Value()));

    // 게임이 쥔 handle이 그대로 듣는다.
    REQUIRE(abilities.SetAttributeBase(scene.strength, 1.0f));
    CHECK(scene.Restore(scene.owner, saved).IsClean());
    CHECK(abilities.IsKitReady(axe) && abilities.KitSourceObject(axe) == weapon);
    CHECK(scene.HasAxe(scene.owner, RaisedStrength) && Same(saved, scene.Save(scene.owner)));

    // 새 컴포넌트에는 수치 묶음도 붙인다. 저장한 바탕값이 에셋의 처음 값을 덮는다.
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean());
    CHECK(scene.HasAxe(second, RaisedStrength) && Same(saved, scene.Save(second)));
    const AbilityKitHandle found = scene.Find(second, scene.axe);
    REQUIRE(!found.IsNull());
    CHECK(scene.world.Abilities(second).KitSourceObject(found) == weapon);

    // 돌아온 뒤에 빼도 모두 거둔다.
    CHECK(abilities.RemoveKit(axe) && scene.IsBare(scene.owner));
    CHECK(scene.world.Abilities(second).RemoveKit(found) && scene.IsBare(second));
    CHECK(logs.Took(0));
}

TEST(AbilityKitSave_SharesComeBack) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    (void)scene.GiveKit(scene.axe);
    (void)scene.GiveKit(scene.ring);
    REQUIRE(scene.MaxHealth(scene.owner) == 170.0f);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean() && scene.MaxHealth(second) == 170.0f);
    AbilitySystemComponent& abilities = scene.world.Abilities(second);
    // 함께 가진 묶음은 마지막 것을 뺄 때 떨어지고, 쌓인 수는 준 만큼만 준다.
    CHECK(abilities.RemoveKit(scene.Find(second, scene.axe)));
    CHECK(scene.HasPower(second) && scene.Effects(second).Size() == 1);
    CHECK(scene.MaxHealth(second) == 110.0f && scene.Given(second).IsEmpty());
    CHECK(abilities.RemoveKit(scene.Find(second, scene.ring)) && scene.IsBare(second));

    // 컴포넌트가 스스로 가진 묶음은 AbilityKit의 것이 되지 않는다.
    const ObjectHandle own = scene.Fresh();
    REQUIRE(scene.world.Abilities(own).AddAttributeSet<TestPowerSet>());
    CHECK(scene.Restore(own, saved).IsClean() && scene.Strength(own) == AxeStrength);
    CHECK(scene.world.Abilities(own).RemoveKit(scene.Find(own, scene.axe)));
    CHECK(scene.world.Abilities(own).RemoveKit(scene.Find(own, scene.ring)));
    CHECK(scene.HasPower(own) && scene.Effects(own).IsEmpty() && logs.Took(0));
}

TEST(AbilityKitSave_HandlesFollowTheOrder) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilitySaveState empty = scene.Save(scene.owner);
    const AbilityKitHandle first = scene.GiveKit(scene.axe);
    const AbilityKitHandle second = scene.GiveKit(scene.axe);
    REQUIRE(abilities.RemoveKit(first));
    const AbilitySaveState saved = scene.Save(scene.owner);
    const AbilityKitHandle third = scene.GiveKit(scene.axe);
    const AbilityKitHandle ring = scene.GiveKit(scene.ring);
    CHECK(scene.Restore(scene.owner, saved).IsClean());
    CHECK(!abilities.HasKit(first) && abilities.HasKit(second));
    CHECK(!abilities.HasKit(third) && !abilities.HasKit(ring));
    CHECK(scene.HasAxe(scene.owner, AxeStrength));

    // 이미 뺀 번호는 다시 쓰지 않는다.
    REQUIRE(abilities.RemoveKit(second));
    CHECK(scene.Restore(scene.owner, saved).IsClean() && !abilities.HasKit(second));
    CHECK(!scene.Find(scene.owner, scene.axe).IsNull());

    // 저장에 없는 AbilityKit은 수치 묶음까지 사라진다.
    CHECK(scene.Restore(scene.owner, empty).IsClean() && scene.IsBare(scene.owner));
    CHECK(logs.Took(0));
}

// --- 빠진 것 ---

TEST(AbilityKitSave_LeavesOutWhatWasGone) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.assets.Edit(scene.charge).savable = false;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle axe = scene.GiveKit(scene.axe);
    REQUIRE(abilities.RemoveAbility(scene.Given(scene.owner)[0]));
    AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.kits.Size() == 1 && saved.effects.Size() == 1 && saved.abilities.IsEmpty());
    CHECK(saved.kits[0].effects.Size() == 1 && saved.kits[0].abilities.IsEmpty());
    // 준 것이 줄어 있어도 다시 주지 않는다.
    CHECK(scene.Restore(scene.owner, saved).IsClean() && abilities.IsKitReady(axe));
    CHECK(scene.Effects(scene.owner).Size() == 1 && scene.Given(scene.owner).IsEmpty());
    CHECK(scene.MaxHealth(scene.owner) == OwnMaxHealth + BoostHealth);
    CHECK(abilities.RemoveKit(axe) && scene.IsBare(scene.owner) && logs.Took(0));
}

TEST(AbilityKitSave_SkipsAKitTheGameLost) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    (void)scene.GiveKit(scene.axe);
    (void)scene.GiveKit(scene.ring);
    AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.kits.Size() == 2);
    saved.kits[0].kit.asset = SaveScene::Id(MissingPackage);
    const ObjectHandle second = scene.Fresh();
    const AbilityStateLease lease = scene.Load(saved);
    CHECK(logs.Took(0, 1, "can't be loaded"));
    AbilitySystemComponent& abilities = scene.world.Abilities(second);
    const auto restored = abilities.RestoreState(saved, lease);
    REQUIRE(restored);
    const AbilityRestoreReport& report = restored.Value();
    CHECK(!report.IsClean() && report.skippedKits == 1 && report.skippedAbilities == 1);
    CHECK(report.skippedEffects == 1 && report.reducedStacks == 1);
    CHECK(report.skippedAttributes == 0 && logs.Took(0, 1, "1 ability kits"));
    // 반지가 준 것만 남는다.
    CHECK(scene.MaxHealth(second) == 110.0f && scene.Given(second).IsEmpty());
    CHECK(abilities.RemoveKit(scene.Find(second, scene.ring)) && scene.IsBare(second));
}

TEST(AbilityKitSave_LeavesOutAKitWithoutAnAsset) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    auto built = scene.assets.BuildKit(scene.axe);
    REQUIRE(built);
    // 에셋 없이 만든 사본이다.
    const_cast<AbilityKitTemplate*>(built.Value()->Kit())->asset = AssetId{};
    REQUIRE(scene.Abilities().GiveKit(built.Value()));
    (void)scene.GiveKit(scene.ring);
    REQUIRE(scene.MaxHealth(scene.owner) == 170.0f && logs.Took(0));
    const AbilitySaveState saved = scene.Save(scene.owner);
    CHECK(logs.Took(0, 1, "1 ability kits that were not made from an asset"));
    REQUIRE(saved.kits.Size() == 1 && saved.effects.Size() == 1);
    CHECK(saved.effects[0].stacks == 1 && saved.abilities.IsEmpty());
    CHECK(saved.kits[0].effects.Size() == 1 && saved.kits[0].effects[0].stacks == 1);
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean() && scene.MaxHealth(second) == 110.0f);
    CHECK(scene.world.Abilities(second).RemoveKit(scene.Find(second, scene.ring)));
    CHECK(scene.IsBare(second) && logs.Took(0));
}

// 저장한 뒤 에셋의 한도가 줄었으면 몫도 줄어든다.
TEST(AbilityKitSave_SharesFollowNewLimits) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    (void)scene.GiveKit(scene.ring);
    AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.effects.Size() == 1 && saved.kits.Size() == 1);
    saved.effects[0].stacks = ChargeLimit + 2;
    saved.kits[0].effects[0].stacks = ChargeLimit + 2;
    const AbilityRestoreReport report = scene.Restore(scene.owner, saved);
    CHECK(report.reducedStacks == 1 && scene.MaxHealth(scene.owner) == 130.0f);
    const AbilitySaveState again = scene.Save(scene.owner);
    REQUIRE(again.kits.Size() == 1 && again.kits[0].effects.Size() == 1);
    CHECK(again.kits[0].effects[0].stacks == ChargeLimit);
    CHECK(scene.Abilities().RemoveKit(scene.Find(scene.owner, scene.ring)));
    CHECK(scene.IsBare(scene.owner) && logs.Took(0, 1, "1 effects lost stacks"));
}

// --- 읽는 동안 ---

TEST(AbilityKitSave_GivesWhatWasStillLoading) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    const AbilityKitHandle axe = scene.Request(scene.axe);
    REQUIRE(!scene.Abilities().IsKitReady(axe));
    const AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.kits.Size() == 1 && saved.effects.IsEmpty());
    CHECK(!saved.kits[0].given);
    scene.Settle();
    REQUIRE(scene.HasAxe(scene.owner, AxeStrength));
    // 이미 받은 컴포넌트에도 처음부터 다시 준다. 두 번 받은 것이 되지 않는다.
    const ObjectHandle second = scene.Fresh();
    for (const ObjectHandle target : {second, scene.owner}) {
        CHECK(scene.Restore(target, saved).IsClean());
        CHECK(scene.HasAxe(target, AxeStrength));
        const AbilityKitHandle found = scene.Find(target, scene.axe);
        CHECK(scene.world.Abilities(target).IsKitReady(found));
        CHECK(scene.world.Abilities(target).RemoveKit(found) && scene.IsBare(target));
    }

    CHECK(logs.Took(0));
}

TEST(AbilityKitSave_ForgetsWhatWasStillLoading) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    const AbilitySaveState saved = scene.Save(scene.owner);
    const AbilityStateLease lease = scene.Load(saved);
    const AbilityKitHandle axe = scene.Request(scene.axe);
    REQUIRE(scene.Abilities().HasKit(axe));
    CHECK(scene.Abilities().RestoreState(saved, lease));
    scene.Settle();
    CHECK(!scene.Abilities().HasKit(axe) && scene.IsBare(scene.owner) && logs.Took(0));
}

// --- 도는 게임 코드 ---

TEST(AbilityKitSave_BusyWhileAKitChanges) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilitySaveState empty = scene.Save(scene.owner);
    const AbilityStateLease lease = scene.Load(empty);
    uint32 calls = 0;
    auto watcher = AbilitySystemComponent::EffectWatcher::TryCreate(
        scene.world.system, [&](const AbilityEffectEvent&) noexcept {
            ++calls;
            CHECK(abilities.SaveState().Error() == ErrorCode::Busy);
            CHECK(abilities.RestoreState(empty, lease).Error() == ErrorCode::Busy);
        });
    REQUIRE(watcher);
    auto watch = abilities.WatchEffects(Move(watcher.Value()));
    REQUIRE(watch);
    const AbilityKitHandle axe = scene.GiveKit(scene.axe);
    CHECK(calls >= 2);
    calls = 0;
    CHECK(abilities.RemoveKit(axe) && calls >= 2);
    watch.Value().Reset();
    CHECK(abilities.SaveState() && scene.IsBare(scene.owner) && logs.Took(0));
}

TEST(AbilityKitSave_KitsCannotChangeWhileReplacing) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle axe = scene.GiveKit(scene.axe);
    const AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(abilities.TryActivate(scene.Given(scene.owner)[0]));
    uint32 ended = 0;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::End) {
            ++ended;
            CHECK(abilities.GiveKit(scene.KitRef(scene.ring)).Error() == ErrorCode::Busy);
            CHECK(abilities.RemoveKit(axe).Error() == ErrorCode::Busy);
        }
    });
    CHECK(scene.Restore(scene.owner, saved).IsClean() && ended == 1);
    CHECK(abilities.IsKitReady(axe) && scene.HasAxe(scene.owner, AxeStrength) && logs.Took(0));
}

TEST(AbilityKitSave_RemovedDuringTheRestore) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle axe = scene.GiveKit(scene.axe);
    const AbilitySaveState saved = scene.Save(scene.owner);
    uint32 granted = 0;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Granted) {
            ++granted;
            CHECK(abilities.RemoveKit(axe) && !abilities.HasKit(axe));
        }
    });
    (void)scene.Restore(scene.owner, saved);
    CHECK(granted == 1 && scene.IsBare(scene.owner));
    (void)logs.logs.Pump();
    CHECK(logs.sink.errors == 0);
}

// 어느 차례에 컴포넌트가 떠나도 안전하게 멈춘다.
TEST(AbilityKitSave_ComponentMayLeave) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    (void)scene.GiveKit(scene.axe);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const AbilityStateLease lease = scene.Load(saved);
    for (const TestAbilityCall moment : {TestAbilityCall::End, TestAbilityCall::Granted}) {
        const ObjectHandle target = scene.Fresh();
        AbilitySystemComponent& abilities = scene.world.Abilities(target);
        REQUIRE(abilities.RestoreState(saved, lease));
        REQUIRE(abilities.TryActivate(scene.Given(target)[0]));
        bool left = false;
        scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
            if (call == moment && !left) {
                left = true;
                CHECK(scene.world.world->DestroyComponent(target) && scene.world.world->Settle());
            }
        });
        CHECK(abilities.RestoreState(saved, lease).Error() == ErrorCode::NotReady && left);
        scene.probe.hook.Reset();
    }

    CHECK(Same(saved, scene.Save(scene.owner)) && logs.Took(0));
}

// --- 할당 실패 ---

// 준비하다 실패하면 붙였던 수치 묶음까지 되돌린다. 그 뒤에 실패해도 다시 복구할 수 있다.
TEST(AbilityKitSave_SurvivesAllocationFailure) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    (void)scene.GiveKit(scene.axe);
    (void)scene.GiveKit(scene.ring);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const AbilityStateLease lease = scene.Load(saved);
    const ObjectHandle second = scene.Fresh();
    AbilitySystemComponent& abilities = scene.world.Abilities(second);
    const AbilitySaveState fresh = scene.Save(second);
    uint32 refused = 0;
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        const AbilitySaveState before = scene.Save(second);
        const bool hadPower = scene.HasPower(second);
        scene.world.memory.FailOnAttempt(attempt);
        const auto restored = abilities.RestoreState(saved, lease);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        if (!restored) {
            CHECK(restored.Error() == ErrorCode::OutOfMemory && logs.Took(0));
            CHECK(Same(before, scene.Save(second)) && scene.HasPower(second) == hadPower);
            ++refused;
        } else if (finished) {
            CHECK(restored.Value().IsClean() && logs.Took(0));
            CHECK(Same(saved, scene.Save(second)));
        } else {
            CHECK(!restored.Value().IsClean() || Same(saved, scene.Save(second)));
        }

        CHECK(abilities.RestoreState(saved, lease));
        CHECK(Same(saved, scene.Save(second)) && scene.MaxHealth(second) == 170.0f);
        // 차례를 바꿔, 있던 것을 바꾸는 복구와 새로 붙이는 복구를 모두 본다.
        if (attempt % 2 == 0) {
            CHECK(abilities.RestoreState(fresh, lease) && scene.IsBare(second));
        }

        (void)logs.Took(0);
    }

    CHECK(refused > 10);
    CHECK(abilities.RestoreState(fresh, lease) && scene.IsBare(second));
}

} // namespace ability_kit_save_tests_file

} // namespace rocks::test
