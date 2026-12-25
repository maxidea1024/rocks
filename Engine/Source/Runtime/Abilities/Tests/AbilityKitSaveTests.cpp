#include "../Private/Script/AbilityStateText.h"
#include "AbilitySaveTestSupport.h"

#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilityKit.h>
#include <Abilities/AbilityKitHandle.h>
#include <Abilities/AbilityKitOptions.h>
#include <Abilities/AbilityKitTemplate.h>
#include <AbilitiesTestFixtures/TestEliteVitalsSet.generated.h>
#include <AbilitiesTestFixtures/TestEliteVitalsSet.h>
#include <AbilitiesTestFixtures/TestGuardVitalsSet.generated.h>
#include <AbilitiesTestFixtures/TestGuardVitalsSet.h>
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

using abilities_fixture::TestEliteVitalsSet;
using abilities_fixture::TestGuardVitalsSet;
using abilities_fixture::TestPowerSet;
using abilities_fixture::TestVitalsSet;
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

// 사라진 AbilityKit의 몫을 뺀 뒤에 한도로 자른다.
TEST(AbilityKitSave_LostSharesLeaveBeforeTheLimit) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    (void)scene.GiveKit(scene.axe);
    (void)scene.GiveKit(scene.ring);
    AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.kits.Size() == 2 && saved.effects.Size() == 2);
    saved.effects[1].stacks = ChargeLimit + 2;
    saved.kits[0].kit.asset = SaveScene::Id(MissingPackage);
    saved.kits[0].effects[1].stacks = ChargeLimit;
    saved.kits[1].effects[0].stacks = 2;
    const ObjectHandle second = scene.Fresh();
    const AbilityRestoreReport report = scene.Restore(second, saved);
    CHECK(report.skippedKits == 1 && report.skippedEffects == 1 && report.reducedStacks == 1);
    CHECK(scene.MaxHealth(second) == OwnMaxHealth + 2.0f * ChargeHealth);
    AbilitySystemComponent& abilities = scene.world.Abilities(second);
    CHECK(abilities.RemoveKit(scene.Find(second, scene.ring)) && scene.IsBare(second));
    CHECK(logs.Took(0, 2, "1 effects lost stacks"));
}

// 준 것이 없다면서 준 것을 적은 저장은 처음부터 준다. 적힌 것을 따로 되돌리면 두 벌이 된다.
TEST(AbilityKitSave_IgnoresItemsOfAKitThatGaveNothing) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    (void)scene.GiveKit(scene.axe);
    AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.kits.Size() == 1);
    saved.kits[0].given = false;
    const AbilityRestoreReport report = scene.Restore(scene.owner, saved);
    CHECK(report.skippedKits == 0 && report.skippedEffects == 2 && report.skippedAbilities == 1);
    CHECK(scene.HasAxe(scene.owner, AxeStrength) && logs.Took(0, 1));
    const AbilityKitHandle axe = scene.Find(scene.owner, scene.axe);
    CHECK(abilities.RemoveKit(axe) && scene.IsBare(scene.owner));
    // 되돌리는 가운데 빼도 안전하다.
    (void)scene.Attach(scene.owner, scene.charge);
    AbilitySaveState other = scene.Save(scene.owner);
    REQUIRE(other.effects.Size() == 1 && other.kits.TryPushBack(Move(saved.kits[0])));
    other.kits[0].effects.Clear();
    REQUIRE(other.abilities.TryPushBack(Move(saved.abilities[0])));
    const AbilityStateLease lease = scene.Load(other);
    uint32 told = 0;
    auto watcher = AbilitySystemComponent::EffectWatcher::TryCreate(
        scene.world.system, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::Restored) {
                ++told;
                CHECK(abilities.RemoveKit(scene.Find(scene.owner, scene.axe)));
            }
        });
    REQUIRE(watcher);
    auto watch = abilities.WatchEffects(Move(watcher.Value()));
    REQUIRE(watch);
    const auto restored = abilities.RestoreState(other, lease);
    CHECK(restored && restored.Value().skippedAbilities == 1 && told == 1);
    CHECK(scene.Find(scene.owner, scene.axe).IsNull() && !scene.HasPower(scene.owner));
    CHECK(scene.Effects(scene.owner).Size() == 1 && scene.Given(scene.owner).IsEmpty());
    CHECK(logs.Took(0, 1));
}

// 능력 하나를 저장에서 빼도 나머지는 제 주인을 찾는다.
TEST(AbilityKitSave_AnAbilityCanBeLeftOut) {
    KitSaveScene scene;
    AbilityLogs logs;
    const ObjectHandle own = scene.assets.Definition();
    scene.Start();
    (void)scene.Grant(scene.owner, own);
    (void)scene.GiveKit(scene.axe);
    (void)scene.Grant(scene.owner, own);
    AbilitySaveState saved = scene.Save(scene.owner);
    REQUIRE(saved.abilities.Size() == 3 && saved.kits.Size() == 1);
    REQUIRE(saved.kits[0].abilities.Size() == 1 && saved.kits[0].abilities[0] == 1);
    saved.RemoveAbility(3);
    saved.RemoveAbility(0);
    REQUIRE(saved.abilities.Size() == 2 && saved.kits[0].abilities.Size() == 1);
    CHECK(saved.kits[0].abilities[0] == 0);
    const ObjectHandle second = scene.Fresh();
    CHECK(scene.Restore(second, saved).IsClean() && scene.Given(second).Size() == 2);
    CHECK(scene.world.Abilities(second).RemoveKit(scene.Find(second, scene.axe)));
    CHECK(scene.Given(second).Size() == 1);
    saved.RemoveAbility(0);
    CHECK(saved.abilities.Size() == 1 && saved.kits[0].abilities.IsEmpty());
    CHECK(scene.Restore(second, saved).IsClean() && scene.Given(second).Size() == 1);
    CHECK(logs.Took(0));
}

// --- 겹치는 수치 묶음 ---

// 지금 가진 AbilityKit의 묶음과 저장한 것의 묶음이 기반이나 수치를 나눠 가져도 저장한 것이
// 돌아온다.
TEST(AbilityKitSave_ReplacesRelatedSets) {
    KitSaveScene scene;
    AbilityLogs logs;
    const ObjectHandle elite = scene.KitWith(TypeIdOf<TestEliteVitalsSet>());
    const ObjectHandle guard = scene.KitWith(TypeIdOf<TestGuardVitalsSet>());
    const ObjectHandle vitals = scene.KitWith(TypeIdOf<TestVitalsSet>());
    scene.assets.AddKitEffect(elite, scene.boost);
    scene.Start();
    const ObjectHandle target = scene.Fresh();
    AbilitySystemComponent& abilities = scene.world.Abilities(target);
    REQUIRE(abilities.RemoveAttributeSet(TypeIdOf<TestVitalsSet>()));
    REQUIRE(abilities.GiveKit(scene.KitRef(elite)));
    scene.Settle();
    REQUIRE(scene.HasExactly<TestEliteVitalsSet>(target) && scene.MaxHealth(target) == 150.0f);
    REQUIRE(abilities.SetAttributeBase(AttributeKey::Of<TestVitalsSet>("health"), 30.0f));
    const AbilitySaveState saved = scene.Save(target);
    for (const ObjectHandle other : {guard, vitals}) {
        REQUIRE(abilities.RemoveKit(scene.Find(target, elite)));
        const auto given = abilities.GiveKit(scene.KitRef(other));
        REQUIRE(given);
        scene.Settle();
        REQUIRE(!scene.HasExactly<TestEliteVitalsSet>(target));
        const AbilitySaveState now = scene.Save(target);
        CHECK(scene.Restore(target, saved).IsClean() && !abilities.HasKit(given.Value()));
        CHECK(scene.HasExactly<TestEliteVitalsSet>(target) && scene.MaxHealth(target) == 150.0f);
        CHECK(Same(saved, scene.Save(target)));
        // 파생 클래스를 가진 채 그 기반이나 형제를 되돌려도 저장한 클래스가 된다.
        CHECK(scene.Restore(target, now).IsClean() && Same(now, scene.Save(target)));
        CHECK(!scene.HasExactly<TestEliteVitalsSet>(target) && scene.MaxHealth(target) == 100.0f);
        CHECK(scene.Restore(target, saved).IsClean());
    }

    CHECK(abilities.RemoveKit(scene.Find(target, elite)));
    CHECK(abilities.FindAttributeSet(TypeIdOf<TestVitalsSet>()).IsNull() && logs.Took(0));

    // 컴포넌트가 스스로 가진 묶음은 내리지 않는다.
    const AbilityRestoreReport report = scene.Restore(scene.owner, saved);
    CHECK(report.skippedAttributes == 1 && scene.HasExactly<TestVitalsSet>(scene.owner));
    CHECK(logs.Took(1, 1) && scene.MaxHealth(scene.owner) == 150.0f);
}

// 준비하다 실패하면 내려 둔 묶음을 그대로 다시 붙인다.
TEST(AbilityKitSave_PutsRelatedSetsBack) {
    KitSaveScene scene;
    AbilityLogs logs;
    const ObjectHandle elite = scene.KitWith(TypeIdOf<TestEliteVitalsSet>());
    const ObjectHandle guard = scene.KitWith(TypeIdOf<TestGuardVitalsSet>());
    scene.assets.AddKitEffect(elite, scene.boost);
    scene.assets.AddKitEffect(guard, scene.charge);
    scene.Start();
    const ObjectHandle target = scene.Fresh();
    AbilitySystemComponent& abilities = scene.world.Abilities(target);
    REQUIRE(abilities.RemoveAttributeSet(TypeIdOf<TestVitalsSet>()));
    REQUIRE(abilities.GiveKit(scene.KitRef(elite)));
    scene.Settle();
    const AbilitySaveState saved = scene.Save(target);
    const AbilityStateLease savedLease = scene.Load(saved);
    REQUIRE(abilities.RemoveKit(scene.Find(target, elite)));
    REQUIRE(abilities.GiveKit(scene.KitRef(guard)));
    scene.Settle();
    REQUIRE(abilities.SetAttributeBase(AttributeKey::Of<TestGuardVitalsSet>("armor"), 8.0f));
    const AbilitySaveState now = scene.Save(target);
    const AbilityStateLease nowLease = scene.Load(now);
    uint32 refused = 0;
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        const ObjectHandle before = abilities.FindAttributeSet(TypeIdOf<TestGuardVitalsSet>());
        scene.world.memory.FailOnAttempt(attempt);
        const auto restored = abilities.RestoreState(saved, savedLease);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        if (restored) {
            CHECK(scene.HasExactly<TestEliteVitalsSet>(target));
            CHECK(!finished || Same(saved, scene.Save(target)));
            REQUIRE(abilities.RestoreState(now, nowLease));
        } else {
            ++refused;
            CHECK(restored.Error() == ErrorCode::OutOfMemory);
            CHECK(abilities.FindAttributeSet(TypeIdOf<TestGuardVitalsSet>()) == before);
        }

        CHECK(Same(now, scene.Save(target)) && scene.MaxHealth(target) == 110.0f);
        (void)logs.Took(0);
    }

    CHECK(refused > 10);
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

// 되돌리는 가운데 바꾼 것도 수치 묶음을 이어 갖는다.
TEST(AbilityKitSave_SwappedDuringTheRestore) {
    KitSaveScene scene;
    AbilityLogs logs;
    scene.Start();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle axe = scene.GiveKit(scene.axe);
    const AbilitySaveState saved = scene.Save(scene.owner);
    const auto ring = scene.assets.BuildKit(scene.ring);
    REQUIRE(ring);
    AbilityKitHandle next;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Granted) {
            CHECK(abilities.RemoveKit(axe));
            const auto given = abilities.GiveKit(ring.Value());
            REQUIRE(given);
            next = given.Value();
        }
    });
    (void)scene.Restore(scene.owner, saved);
    CHECK(!abilities.HasKit(axe) && abilities.IsKitReady(next) && scene.HasPower(scene.owner));
    CHECK(scene.Strength(scene.owner) == AxeStrength && scene.MaxHealth(scene.owner) == 110.0f);
    CHECK(abilities.RemoveKit(next) && scene.IsBare(scene.owner));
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

// --- 저장하지 않는 것 ---

// savable을 끈 것은 저장에 없고, 복구해도 그대로 남는다.
TEST(AbilityKitSave_KeepsWhatIsNotSaved) {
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
TEST(AbilityKitSave_KeepsASetOfItsOwn) {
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
TEST(AbilityKitSave_KeepsHandlesOfTheSameAsset) {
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

// 즉시 효과가 바꾼 값은 저장한 수치에 이미 들었다. 다시 걸지 않는다.
TEST(AbilityKitSave_DoesNotRepeatInstantEffects) {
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
TEST(AbilityKitSave_KeepsWhatIsStillLoading) {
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
TEST(AbilityKitSave_KeptKitMayBeRemovedDuringTheRestore) {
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

// --- 할당 실패 ---

// 남는 AbilityKit은 어느 할당이 실패해도 목록을 떠나지 않는다. 덜 받았으면 다시 복구할 때 받는다.
TEST(AbilityKitSave_KeptKitSurvivesAllocationFailure) {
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
            CHECK(restored.Error() == ErrorCode::OutOfMemory);
            (void)logs.Took(0);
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
