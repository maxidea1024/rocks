#include "AbilityKitTestSupport.h"

#include <AbilitiesTestFixtures/AbilitiesTestFixtures.module.generated.h>
#include <AbilitiesTestFixtures/TestEliteVitalsSet.generated.h>
#include <AbilitiesTestFixtures/TestEliteVitalsSet.h>
#include <AbilitiesTestFixtures/TestGuardVitalsSet.generated.h>
#include <AbilitiesTestFixtures/TestGuardVitalsSet.h>
#include <AbilitiesTestFixtures/TestHeroActor.generated.h>
#include <AbilitiesTestFixtures/TestHeroActor.h>
#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityRemoval.h>
#include <Abilities/AttributeSet.generated.h>
#include <Abilities/EffectChance.generated.h>
#include <Abilities/EffectChance.h>
#include <Base/InitializerList.h>
#include <Object/SoftObjectRef.h>
#include <Platform/PlatformMath.h>

#include <cstdio>

// 한꺼번에 주고 빼는 목록의 시험이다(Docs/Design/Abilities 11.2.1절).
namespace rocks::test {

namespace ability_kit_tests_file {

namespace {

using abilities_fixture::TestEliteVitalsSet;
using abilities_fixture::TestGuardVitalsSet;
using abilities_fixture::TestHeroActor;
using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::DeclareSets;
using ability_test::EffectScene;
using ability_test::InitialValue;
using ability_test::KitScene;
using ability_test::SetSpec;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;
using ability_test::TestPowerSet;
using ability_test::TestVitalsSet;

using Kind = AbilityKitIssue::Kind;
using Part = AbilityKitIssue::Part;

constexpr StringView DashInput = "Input.Dash";

} // namespace

// --- 에셋 ---

TEST(AbilityKit_BuildsEveryItemInOrder) {
    EffectScene scene;
    const ObjectHandle burn = scene.Effect();
    const ObjectHandle dash = scene.Definition();
    const ObjectHandle slash = scene.Definition();
    const ObjectHandle kit = scene.Kit();
    AttributeSetEntry& power = scene.AddKitSet(kit, TypeIdOf<TestPowerSet>());
    scene.AddInitial(power, "strength", 25.0f);
    scene.AddInitial(power, "attack", 3.0f);
    (void)scene.AddKitSet(kit, TypeIdOf<TestVitalsSet>());
    // 같은 효과나 능력을 여러 번 주어도 된다.
    scene.AddKitEffect(kit, burn, 2.0f);
    scene.AddKitEffect(kit, burn);
    scene.AddKitAbility(kit, slash, 3.0f, DashInput);
    scene.AddKitAbility(kit, dash);
    scene.AddKitAbility(kit, slash);
    CHECK(scene.KitIssues(kit).IsEmpty());
    const auto built = scene.BuildKit(kit);
    REQUIRE(built && built.Value()->Kit() != nullptr);
    const AbilityTemplateSet& templates = *built.Value();
    const AbilityKitTemplate& data = *templates.Kit();
    CHECK(data.asset == scene.Get<AbilityKit>(kit).Id() && !data.name.View().IsEmpty());
    REQUIRE(data.sets.Size() == 2 && data.effects.Size() == 2 && data.abilities.Size() == 3);
    CHECK(data.sets[0].type == TypeIdOf<TestPowerSet>());
    CHECK(data.sets[1].type == TypeIdOf<TestVitalsSet>() && data.sets[1].initial.IsEmpty());
    REQUIRE(data.sets[0].initial.Size() == 2);
    CHECK(data.sets[0].initial[0].attribute == scene.Text("strength") &&
          data.sets[0].initial[0].value == 25.0f && data.sets[0].initial[1].value == 3.0f);
    CHECK(data.effects[0].effect == data.effects[1].effect);
    CHECK(templates.Effect(data.effects[0].effect).asset == scene.Edit(burn).Id());
    CHECK(data.effects[0].level == 2.0f && data.effects[1].level == 1.0f);
    CHECK(templates.Ability(data.abilities[0].ability).asset == scene.EditDefinition(slash).Id());
    CHECK(templates.Ability(data.abilities[1].ability).asset == scene.EditDefinition(dash).Id());
    CHECK(data.abilities[2].ability == data.abilities[0].ability);
    CHECK(data.abilities[0].level == 3.0f && data.abilities[1].level == 1.0f);
    CHECK(data.abilities[0].inputTag == scene.dictionary.Find(DashInput) &&
          !data.abilities[1].inputTag.IsValid());

    // 빈 것도 쓸 수 있다. 다른 에셋의 사본에는 없다.
    const auto empty = scene.BuildKit(scene.Kit());
    CHECK(empty && empty.Value()->Kit()->sets.IsEmpty());
    CHECK(scene.Built(burn)->Kit() == nullptr);
    CHECK(scene.BuildKit(burn).Error() == ErrorCode::TypeMismatch);
}

TEST(AbilityKit_ReportsEveryProblem) {
    EffectScene scene;
    const ObjectHandle effect = scene.Effect();
    const ObjectHandle lost = scene.Effect();
    const ObjectHandle definition = scene.Definition();
    const ObjectHandle kit = scene.Kit();
    (void)scene.AddKitSet(kit, {});
    (void)scene.AddKitSet(kit, TypeId{Guid{1, 2}});
    (void)scene.AddKitSet(kit, TypeIdOf<Actor>());
    AttributeSetEntry& vitals = scene.AddKitSet(kit, TypeIdOf<TestVitalsSet>());
    scene.AddInitial(vitals, "strength", 1.0f);
    scene.AddInitial(vitals, "health", platform::PlatformMath::Infinity<float>());
    // 앞의 묶음의 파생 클래스다.
    (void)scene.AddKitSet(kit, TypeIdOf<TestEliteVitalsSet>());
    // 앞의 묶음들의 기반이면서 추상 클래스다.
    (void)scene.AddKitSet(kit, TypeIdOf<AttributeSet>());
    scene.AddKitEffect(kit, effect);
    scene.AddKitEffect(kit, {}, platform::PlatformMath::QuietNaN<float>());
    scene.AddKitEffect(kit, lost);
    scene.AddKitEffect(kit, scene.Sub<AbilityEffect>(kit));
    scene.AddKitAbility(kit, definition, 1.0f, DashInput);
    scene.AddKitAbility(kit, {});
    scene.AddKitAbility(kit, definition, platform::PlatformMath::Infinity<float>());
    scene.Get<AbilityKit>(kit).abilities[0].inputTag = tags::Tag{1};
    scene.Discard(lost);
    const AbilityKitIssue expected[] = {
        {Kind::MissingSet, Part::AttributeSet, 0},
        {Kind::UnknownSet, Part::AttributeSet, 1},
        {Kind::NotAnAttributeSet, Part::AttributeSet, 2},
        {Kind::UnknownAttribute, Part::AttributeSet, 3},
        {Kind::InitialNotFinite, Part::AttributeSet, 3},
        {Kind::RepeatedSet, Part::AttributeSet, 4},
        {Kind::AbstractSet, Part::AttributeSet, 5},
        {Kind::RepeatedSet, Part::AttributeSet, 5},
        {Kind::LevelNotFinite, Part::Effect, 1},
        {Kind::UnreadableEffect, Part::Effect, 1},
        {Kind::UnreadableEffect, Part::Effect, 2},
        {Kind::NotMainAsset, Part::Effect, 3},
        {Kind::UnknownTag, Part::Ability, 0},
        {Kind::UnreadableAbility, Part::Ability, 1},
        {Kind::LevelNotFinite, Part::Ability, 2},
    };
    constexpr usize Count = sizeof(expected) / sizeof(expected[0]);
    const Array<AbilityKitIssue> issues = scene.KitIssues(kit);
    if (issues.Size() != Count) {
        for (const AbilityKitIssue& issue : issues) {
            printf("  %s (%s %u)\n", DescribeAbilityKitIssue(issue.kind),
                   AbilityKitPartName(issue.part), issue.item);
        }
    }

    REQUIRE(issues.Size() == Count);
    for (usize index = 0; index < issues.Size(); ++index) {
        CHECK(issues[index] == expected[index]);
    }

    AbilityLogs logs;
    CHECK(scene.BuildKit(kit).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(static_cast<uint32>(Count), 0, "the level is not finite (ability 2)"));
}

// --- 주고 빼기 ---

// 능력을 줄 때는 수치와 효과가 다 정해졌고, 끝나는 능력은 아직 그것을 본다.
// 상속으로 이어지지 않아도 같은 기반에서 받은 수치가 겹치면 함께 붙일 수 없다.
TEST(AbilityKit_ReportsSetsWithASharedBase) {
    EffectScene scene;
    const ObjectHandle kit = scene.Kit();
    (void)scene.AddKitSet(kit, TypeIdOf<TestEliteVitalsSet>());
    (void)scene.AddKitSet(kit, TypeIdOf<TestPowerSet>());
    (void)scene.AddKitSet(kit, TypeIdOf<TestGuardVitalsSet>());
    const Array<AbilityKitIssue> issues = scene.KitIssues(kit);
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0] == (AbilityKitIssue{Kind::RepeatedSet, Part::AttributeSet, 2}));
}

TEST(AbilityKit_GivesInOrderAndTakesBackInReverse) {
    KitScene scene;
    AbilityLogs logs;
    const ObjectHandle weapon = scene.world.Spawn();
    const ObjectHandle kit = scene.PowerKit(25.0f);
    scene.assets.AddKitEffect(kit, scene.Raising(50.0f));
    scene.assets.AddKitAbility(kit, scene.Definition(), 2.0f, DashInput);
    uint32 sawAll = 0;
    scene.OnCall([&](TestAbilityCall call, TestAbility& ability) noexcept {
        if (call == TestAbilityCall::Granted || call == TestAbilityCall::End) {
            sawAll += scene.Strength() == 25.0f && scene.MaxHealth() == 150.0f ? 1u : 0u;
            CHECK(ability.SourceObject() == weapon && ability.Level() == 2.0f);
        }
    });
    const AbilityKitHandle given = scene.GiveKit(kit, {.sourceObject = weapon});
    AbilitySystemComponent& abilities = scene.Abilities();
    CHECK(!given.IsNull() && given.Component() == scene.component);
    CHECK(abilities.HasKit(given) && abilities.IsKitReady(given));
    CHECK(abilities.KitAsset(given) == scene.assets.Get<AbilityKit>(kit).Id());
    CHECK(abilities.KitSourceObject(given) == weapon);
    CHECK(sawAll == 1 && scene.journal.Took("granted1 Granted1"));
    Array<AbilityEffectHandle> effects(scene.world.system);
    REQUIRE(abilities.ActiveEffects(effects) && effects.Size() == 1);
    REQUIRE(abilities.EffectContext(effects[0]) != nullptr);
    CHECK(abilities.EffectContext(effects[0])->sourceObject == weapon);

    // 묶음의 입력으로 시작한다.
    REQUIRE(abilities.PressInput(scene.world.Tag(DashInput)));
    CHECK(scene.journal.Took("can1 Activated1 activate1"));
    REQUIRE(abilities.RemoveKit(given));
    CHECK(sawAll == 2 && scene.journal.Took("end1! Ended1! removed1 Removed1"));
    CHECK(scene.IsBare() && logs.Took(0));
    CHECK(!abilities.HasKit(given) && !abilities.IsKitReady(given));
    CHECK(abilities.KitAsset(given).IsNull() && abilities.KitSourceObject(given).IsNull());
    CHECK(abilities.RemoveKit(given).Error() == ErrorCode::NotFound);
}

TEST(AbilityKit_RefusesWrongInput) {
    KitScene scene;
    AbilityLogs logs;
    AbilitySystemComponent& abilities = scene.Abilities();
    CHECK(abilities.GiveKit(SharedPtr<const AbilityTemplateSet>{}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(abilities.GiveKit(scene.assets.Built(scene.assets.Effect())).Error() ==
          ErrorCode::InvalidArgument);
    // 다른 사전의 태그로 만든 사본이다.
    EffectScene other;
    CHECK(abilities.GiveKit(other.BuildKit(other.Kit()).Value()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(abilities.RemoveKit({}).Error() == ErrorCode::NotFound);
    // 다른 컴포넌트의 handle은 듣지 않는다.
    const ObjectHandle kit = scene.PowerKit(25.0f);
    const AbilityKitHandle given = scene.GiveKit(kit);
    AbilitySystemComponent& neighbor = scene.world.Abilities(scene.world.MakeWith<TestVitalsSet>());
    CHECK(!neighbor.HasKit(given) && neighbor.KitAsset(given).IsNull());
    CHECK(neighbor.RemoveKit(given).Error() == ErrorCode::NotFound);
    CHECK(abilities.HasKit(given) && logs.Took(0));

    // 편집 World와 태그 사전이 없는 World에는 능력이 없다.
    const auto built = scene.BuiltKit(kit);
    AbilityScene editor(WorldKind::Editor);
    SoftObjectRef<AbilityKit> ref(editor.system);
    REQUIRE(ref.TryAssign(scene.assets.Get<AbilityKit>(kit).Id(), {}));
    CHECK(editor.Abilities(editor.Make()).GiveKit(ref).Error() == ErrorCode::NotReady);
    AbilityScene untagged(WorldKind::Game, false);
    CHECK(untagged.Abilities(untagged.Make()).GiveKit(built).Error() == ErrorCode::Unsupported);
}

// 묶음의 hook 안에서는 묶음을 붙이고 뗄 수 없다.
TEST(AbilityKit_WaitsOutsideAHook) {
    KitScene scene;
    struct Tried {
        SharedPtr<const AbilityTemplateSet> templates;
        AbilityKitHandle given;
        uint32 busy = 0;
    };

    Tried tried;
    tried.templates = scene.BuiltKit(scene.PowerKit(25.0f));
    tried.given = scene.GiveKit(tried.templates);
    TestVitalsSet& set = scene.world.Attached<TestVitalsSet>(scene.component);
    set.hookData = &tried;
    set.baseHook = [](TestVitalsSet& self, const AttributeKey&, float, float) {
        Tried& data = *static_cast<Tried*>(self.hookData);
        AbilitySystemComponent& owner = *self.AbilitySystem();
        data.busy += owner.GiveKit(data.templates).Error() == ErrorCode::Busy ? 1u : 0u;
        data.busy += owner.RemoveKit(data.given).Error() == ErrorCode::Busy ? 1u : 0u;
    };
    REQUIRE(scene.Abilities().SetAttributeBase(scene.keys.mana, 10.0f));
    set.baseHook = nullptr;
    CHECK(tried.busy == 2 && scene.Abilities().HasKit(tried.given));
    CHECK(scene.Abilities().RemoveKit(tried.given) && scene.IsBare());
}

TEST(AbilityKit_ListsWhatWasGiven) {
    KitScene scene;
    const ObjectHandle first = scene.PowerKit(25.0f);
    const ObjectHandle second = scene.assets.Kit();
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle a = scene.GiveKit(first);
    const AbilityKitHandle b = scene.GiveKit(second);
    // 같은 것을 또 받아도 된다.
    const AbilityKitHandle c = scene.GiveKit(first);
    CHECK(!(a == b) && !(a == c) && !(b == c));
    Array<AbilityKitHandle> all(scene.world.system);
    REQUIRE(all.TryPushBack(AbilityKitHandle{}));
    REQUIRE(abilities.GivenKits(all) && all.Size() == 4);
    CHECK(all[1] == a && all[2] == b && all[3] == c);
    const auto find = [&](ObjectHandle kit, StringView path = {}) noexcept {
        SoftObjectRef<AbilityKit> ref(scene.world.system);
        if (!kit.IsNull()) {
            CHECK(ref.TryAssign(scene.assets.Get<AbilityKit>(kit).Id(), path));
        }

        return abilities.FindKit(ref);
    };
    CHECK(find(first) == a && find(second) == b);
    CHECK(find(scene.assets.Kit()).IsNull() && find({}).IsNull());
    CHECK(find(first, "Inner").IsNull());
    REQUIRE(abilities.RemoveKit(a));
    CHECK(find(first) == c);
    REQUIRE(abilities.RemoveKit(c));
    CHECK(find(first).IsNull() && abilities.HasKit(b));
}

TEST(AbilityKit_SourceObjectFollowsRegeneration) {
    KitScene scene;
    struct Change {
        ObjectHandle from;
        ObjectHandle to;
    };

    Change change{scene.world.Spawn(), scene.world.Spawn()};
    const AbilityKitHandle given = scene.GiveKit(scene.assets.Kit(), {.sourceObject = change.from});
    REQUIRE(scene.world.world->RemapRegeneratedHandles(
        [](void* user, ObjectHandle handle) noexcept {
            const Change& data = *static_cast<const Change*>(user);
            return handle == data.from ? data.to : handle;
        },
        &change));
    CHECK(scene.Abilities().KitSourceObject(given) == change.to);
}

// --- 수치 묶음이 겹칠 때 ---

TEST(AbilityKit_SharesAttributeSets) {
    KitScene scene;
    AbilityLogs logs;
    AbilitySystemComponent& abilities = scene.Abilities();
    const AbilityKitHandle first = scene.GiveKit(scene.PowerKit(25.0f));
    // 이미 있는 묶음이면 처음 값을 쓰지 않는다.
    const AbilityKitHandle second = scene.GiveKit(scene.PowerKit(40.0f));
    CHECK(scene.Strength() == 25.0f);
    REQUIRE(abilities.RemoveKit(first));
    CHECK(scene.HasPower() && scene.Strength() == 25.0f);
    REQUIRE(abilities.RemoveKit(second));
    CHECK(scene.IsBare() && logs.Took(0));
}

// 컴포넌트가 스스로 가진 묶음과 게임이 다시 붙인 묶음은 떼지 않는다.
TEST(AbilityKit_LeavesSetsItDidNotGive) {
    KitScene scene;
    AbilityLogs logs;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle own = abilities.FindAttributeSet(TypeIdOf<TestVitalsSet>());
    const AbilityKitHandle vitals = scene.GiveKit(scene.KitWith(TypeIdOf<TestVitalsSet>()));
    REQUIRE(abilities.RemoveKit(vitals));
    CHECK(abilities.FindAttributeSet(TypeIdOf<TestVitalsSet>()) == own);

    const AbilityKitHandle power = scene.GiveKit(scene.PowerKit(25.0f));
    REQUIRE(abilities.RemoveAttributeSet(TypeIdOf<TestPowerSet>()));
    REQUIRE(abilities.AddAttributeSet(TypeIdOf<TestPowerSet>()));
    REQUIRE(abilities.RemoveKit(power));
    CHECK(scene.HasPower() && scene.Strength() == 10.0f);

    // 게임이 떼기만 했으면 넘어간다.
    REQUIRE(abilities.RemoveAttributeSet(TypeIdOf<TestPowerSet>()));
    const AbilityKitHandle again = scene.GiveKit(scene.PowerKit(25.0f));
    REQUIRE(abilities.RemoveAttributeSet(TypeIdOf<TestPowerSet>()));
    CHECK(abilities.RemoveKit(again) && scene.IsBare() && logs.Took(0));
}

// 파생 클래스를 가졌으면 기반 클래스를 준 것으로 본다. 거꾸로는 붙일 수 없다.
TEST(AbilityKit_FollowsDerivedAttributeSets) {
    KitScene scene;
    AbilityLogs logs;
    const ObjectHandle elite = scene.KitWith(TypeIdOf<TestEliteVitalsSet>());
    const ObjectHandle vitals = scene.KitWith(TypeIdOf<TestVitalsSet>());
    // 묶음은 붙지 않지만 나머지는 준다.
    scene.assets.AddKitEffect(elite, scene.Raising(50.0f));
    const AbilityKitHandle refused = scene.GiveKit(elite);
    CHECK(logs.Took(1, 0, "could not create attribute set"));
    CHECK(scene.MaxHealth() == 150.0f && scene.Abilities().IsKitReady(refused));
    CHECK(scene.Abilities().RemoveKit(refused) && scene.IsBare());

    const ObjectHandle empty = scene.world.Make();
    AbilitySystemComponent& other = scene.world.Abilities(empty);
    const auto first = other.GiveKit(scene.BuiltKit(elite));
    const auto second = other.GiveKit(scene.BuiltKit(vitals));
    REQUIRE(first && second);
    const ObjectHandle shared = other.FindAttributeSet(TypeIdOf<TestVitalsSet>());
    CHECK(!shared.IsNull() && other.FindAttributeSet(TypeIdOf<TestEliteVitalsSet>()) == shared);
    REQUIRE(other.RemoveKit(first.Value()));
    CHECK(other.FindAttributeSet(TypeIdOf<TestVitalsSet>()) == shared);
    REQUIRE(other.RemoveKit(second.Value()));
    CHECK(other.FindAttributeSet(TypeIdOf<TestVitalsSet>()).IsNull() && logs.Took(0));
}

// --- 효과 ---

// 쌓인 수는 늘린 만큼만 뺀다.
TEST(AbilityKit_TakesBackItsShareOfStacks) {
    KitScene scene;
    AbilityLogs logs;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle effect = scene.Stacking(10.0f, 4);
    const ObjectHandle twice = scene.assets.Kit();
    scene.assets.AddKitEffect(twice, effect);
    scene.assets.AddKitEffect(twice, effect);
    const ObjectHandle once = scene.assets.Kit();
    scene.assets.AddKitEffect(once, effect);
    const AbilityKitHandle first = scene.GiveKit(twice);
    scene.Apply(effect);
    const AbilityKitHandle second = scene.GiveKit(once);
    CHECK(scene.EffectCount() == 1 && scene.MaxHealth() == 140.0f);
    // 가득 찼으면 늘린 것이 없고, 뺄 것도 없다.
    const AbilityKitHandle none = scene.GiveKit(once);
    CHECK(scene.MaxHealth() == 140.0f);
    REQUIRE(abilities.RemoveKit(none));
    CHECK(scene.MaxHealth() == 140.0f);
    REQUIRE(abilities.RemoveKit(first));
    CHECK(scene.MaxHealth() == 120.0f);
    REQUIRE(abilities.RemoveKit(second));
    CHECK(scene.EffectCount() == 1 && scene.MaxHealth() == 110.0f && logs.Took(0));
}

// 즉시 효과는 한 번 실행되고 되돌리지 않는다. 이미 사라진 효과는 넘어간다.
TEST(AbilityKit_SkipsWhatIsGone) {
    KitScene scene;
    AbilityLogs logs;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle hurt = scene.assets.Effect();
    (void)scene.assets.Modifier(hurt, "health", AttributeOp::Add,
                                scene.assets.Leveled(hurt, -30.0f));
    const ObjectHandle kit = scene.assets.Kit();
    scene.assets.AddKitEffect(kit, hurt);
    scene.assets.AddKitEffect(kit, scene.Raising(50.0f));
    scene.assets.AddKitAbility(kit, scene.Definition());
    const AbilityKitHandle given = scene.GiveKit(kit);
    CHECK(scene.world.Current(scene.component, scene.keys.health) == 70.0f);
    Array<AbilityEffectHandle> effects(scene.world.system);
    Array<AbilityHandle> granted(scene.world.system);
    REQUIRE(abilities.ActiveEffects(effects) && effects.Size() == 1);
    REQUIRE(abilities.GivenAbilities(granted) && granted.Size() == 1);
    REQUIRE(abilities.RemoveEffect(effects[0]) && abilities.RemoveAbility(granted[0]));
    CHECK(abilities.HasKit(given));
    REQUIRE(abilities.RemoveKit(given));
    CHECK(scene.IsBare() && logs.Took(0));
    CHECK(scene.world.Current(scene.component, scene.keys.health) == 70.0f);
}

// 대상이 받지 않은 효과는 게임의 사정이다.
TEST(AbilityKit_WarnsAboutRefusedEffects) {
    KitScene scene;
    AbilityLogs logs;
    const ObjectHandle never = scene.Raising(50.0f);
    scene.assets.AddRule<EffectChance>(never).chance.value = 0.0f;
    const ObjectHandle kit = scene.assets.Kit();
    scene.assets.AddKitEffect(kit, never);
    scene.assets.AddKitEffect(kit, scene.Raising(5.0f));
    const AbilityKitHandle given = scene.GiveKit(kit);
    CHECK(logs.Took(0, 1, "refused Ability Effect"));
    CHECK(scene.EffectCount() == 1 && scene.MaxHealth() == 105.0f);
    CHECK(scene.Abilities().RemoveKit(given) && scene.IsBare() && logs.Took(0));
}

// --- 부르는 가운데 ---

// 도는 능력은 남지만 효과와 묶음은 바로 떨어진다.
TEST(AbilityKit_RemovalCanWaitForTheEnd) {
    KitScene scene;
    const ObjectHandle kit = scene.PowerKit(25.0f);
    scene.assets.AddKitEffect(kit, scene.Raising(50.0f));
    scene.assets.AddKitAbility(kit, scene.Definition(), 1.0f, DashInput);
    scene.assets.AddKitAbility(kit, scene.Definition());
    const AbilityKitHandle given = scene.GiveKit(kit);
    REQUIRE(scene.Abilities().PressInput(scene.world.Tag(DashInput)));
    CHECK(scene.journal.Took("granted1 Granted1 granted2 Granted2 can1 Activated1 activate1"));
    Array<AbilityHandle> granted(scene.world.system);
    REQUIRE(scene.Abilities().GivenAbilities(granted) && granted.Size() == 2);
    REQUIRE(scene.Abilities().RemoveKit(given, AbilityRemoval::WhenEnded));
    CHECK(scene.journal.Took("removed2 Removed2"));
    CHECK(!scene.HasPower() && scene.MaxHealth() == KitScene::OwnMaxHealth);
    CHECK(scene.Abilities().IsAbilityActive(granted[0]));
    REQUIRE(scene.Object(granted[0]).End());
    CHECK(scene.journal.Took("end1 Ended1 removed1 Removed1") && scene.IsBare());
}

// 자기 능력 안에서 빼면 능력은 그 함수가 끝난 뒤에 빠지고, 이어서 준 것과 섞이지 않는다.
TEST(AbilityKit_AnAbilityMaySwapItsOwnKit) {
    KitScene scene;
    AbilityLogs logs;
    const ObjectHandle axe = scene.PowerKit(25.0f);
    scene.assets.AddKitEffect(axe, scene.Raising(50.0f));
    scene.assets.AddKitAbility(axe, scene.Definition(), 1.0f, DashInput);
    const auto sword = scene.BuiltKit(scene.PowerKit(40.0f));
    const AbilityKitHandle given = scene.GiveKit(axe);
    AbilityKitHandle next;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Activate) {
            CHECK(scene.Abilities().RemoveKit(given));
            CHECK(!scene.HasPower() && scene.MaxHealth() == KitScene::OwnMaxHealth);
            next = scene.GiveKit(sword);
        }
    });
    REQUIRE(scene.Abilities().PressInput(scene.world.Tag(DashInput)));
    CHECK(scene.journal.Took(
        "granted1 Granted1 can1 Activated1 activate1 end1! Ended1! removed1 Removed1"));
    CHECK(!scene.Abilities().HasKit(given) && scene.Abilities().IsKitReady(next));
    CHECK(scene.Strength() == 40.0f && scene.AbilityCount() == 0 && logs.Took(0));
}

// 거두는 가운데 받은 것은 아직 떼지 않은 수치 묶음을 이어 갖는다.
TEST(AbilityKit_ASwapWhileTakingBackKeepsTheSet) {
    KitScene scene;
    AbilityLogs logs;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle axe = scene.PowerKit(25.0f);
    scene.assets.AddKitAbility(axe, scene.Definition());
    const auto sword = scene.BuiltKit(scene.PowerKit(40.0f));
    const AbilityKitHandle given = scene.GiveKit(axe);
    const ObjectHandle set = abilities.FindAttributeSet(TypeIdOf<TestPowerSet>());
    AbilityKitHandle next;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Removed) {
            CHECK(!abilities.HasKit(given) && scene.HasPower());
            next = scene.GiveKit(sword);
        }
    });
    REQUIRE(abilities.RemoveKit(given));
    CHECK(abilities.IsKitReady(next) && scene.AbilityCount() == 0);
    CHECK(abilities.FindAttributeSet(TypeIdOf<TestPowerSet>()) == set);
    CHECK(scene.Strength() == 25.0f);
    CHECK(abilities.RemoveKit(next) && scene.IsBare() && logs.Took(0));
}

// 주는 가운데 빼고 다른 것을 받아도 같다. 앞의 것은 그 함수가 돌아온 뒤에 거둔다.
TEST(AbilityKit_ASwapWhileGivingKeepsTheSet) {
    KitScene scene;
    AbilityLogs logs;
    AbilitySystemComponent& abilities = scene.Abilities();
    const ObjectHandle axe = scene.PowerKit(25.0f);
    scene.assets.AddKitEffect(axe, scene.Raising(50.0f));
    const auto sword = scene.BuiltKit(scene.PowerKit(40.0f));
    AbilityKitHandle next;
    auto watcher = AbilitySystemComponent::EffectWatcher::TryCreate(
        scene.world.system, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == AbilityEffectEventKind::Applied) {
                CHECK(abilities.RemoveKit(scene.FirstKit()));
                next = scene.GiveKit(sword);
            }
        });
    REQUIRE(watcher);
    auto watch = abilities.WatchEffects(Move(watcher.Value()));
    REQUIRE(watch);
    const AbilityKitHandle first = scene.GiveKit(axe);
    CHECK(!abilities.HasKit(first) && abilities.IsKitReady(next));
    CHECK(scene.EffectCount() == 0 && scene.HasPower() && scene.Strength() == 25.0f);
    CHECK(abilities.RemoveKit(next) && scene.IsBare() && logs.Took(0));
}

// Actor의 OnAwake는 컴포넌트보다 먼저 불린다. 거기서 받은 것은 컴포넌트가 선언한 수치 묶음이 붙은
// 뒤에 온다.
TEST(AbilityKit_WaitsForTheComponentToWake) {
    KitScene scene;
    AbilityLogs logs;
    constexpr float DeclaredStrength = 70.0f;
    struct Gift {
        SharedPtr<const AbilityTemplateSet> first;
        SharedPtr<const AbilityTemplateSet> second;
        ObjectHandle component;
        AbilityKitHandle kits[2];
    };
    const ObjectHandle axe = scene.PowerKit(25.0f);
    scene.assets.AddKitEffect(axe, scene.Raising(50.0f));
    const ObjectHandle ring = scene.assets.Kit();
    scene.assets.AddKitEffect(ring, scene.Raising(5.0f));
    Gift gift{scene.BuiltKit(axe), scene.BuiltKit(ring), {}, {}};
    TestHeroActor::SetAwakeHook(
        [](World& world, ObjectHandle abilities, void* user) noexcept {
            Gift& made = *static_cast<Gift*>(user);
            const InitialValue strength{"strength", DeclaredStrength};
            const SetSpec power{TypeIdOf<TestPowerSet>(), Span<const InitialValue>(&strength, 1)};
            DeclareSets(world, abilities, Span<const SetSpec>(&power, 1));
            made.component = abilities;
            CHECK(world.With<AbilitySystemComponent>(
                abilities, [&](AbilitySystemComponent& component) noexcept {
                    const auto first = component.GiveKit(made.first);
                    const auto second = component.GiveKit(made.second);
                    REQUIRE(first && second);
                    made.kits[0] = first.Value();
                    made.kits[1] = second.Value();
                    CHECK(component.HasKit(made.kits[0]) && !component.IsKitReady(made.kits[0]));
                    CHECK(component.FindAttributeSet(TypeIdOf<TestPowerSet>()).IsNull());
                }));
        },
        &gift);
    const auto hero = scene.world.world->SpawnActor<TestHeroActor>();
    TestHeroActor::SetAwakeHook(nullptr, nullptr);
    REQUIRE(hero);
    AbilitySystemComponent& component = scene.world.Abilities(gift.component);
    CHECK(component.IsKitReady(gift.kits[0]) && component.IsKitReady(gift.kits[1]));
    CHECK(scene.world.Current(gift.component, scene.strength) == DeclaredStrength);
    CHECK(scene.world.Current(gift.component, scene.keys.maxHealth) == 155.0f);
    // 선언한 묶음은 AbilityKit의 것이 아니다.
    CHECK(component.RemoveKit(gift.kits[0]));
    CHECK(scene.world.Current(gift.component, scene.strength) == DeclaredStrength);
    CHECK(scene.world.Current(gift.component, scene.keys.maxHealth) == 105.0f && logs.Took(0));
}

// 주는 가운데 빼면 남은 것은 주지 않고, 준 것은 거둔다.
TEST(AbilityKit_CanBeRemovedWhileGiving) {
    KitScene scene;
    AbilityLogs logs;
    const ObjectHandle kit = scene.PowerKit(25.0f);
    scene.assets.AddKitEffect(kit, scene.Raising(50.0f));
    scene.assets.AddKitEffect(kit, scene.Raising(5.0f));
    scene.assets.AddKitAbility(kit, scene.Definition());
    uint32 applied = 0;
    auto watcher = AbilitySystemComponent::EffectWatcher::TryCreate(
        scene.world.system, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == AbilityEffectEventKind::Applied) {
                ++applied;
                const AbilityKitHandle giving = scene.FirstKit();
                CHECK(scene.Abilities().HasKit(giving) && !scene.Abilities().IsKitReady(giving));
                CHECK(scene.Abilities().RemoveKit(giving));
                CHECK(!scene.Abilities().HasKit(giving));
            }
        });
    REQUIRE(watcher);
    auto watch = scene.Abilities().WatchEffects(Move(watcher.Value()));
    REQUIRE(watch);
    const AbilityKitHandle first = scene.GiveKit(kit);
    CHECK(applied == 1 && !scene.Abilities().HasKit(first) && scene.IsBare());
    CHECK(scene.journal.Took(""));

    // 능력을 주는 때다. 능력은 모두 넣은 뒤에 준비하므로 둘째도 빠진다.
    watch.Value().Reset();
    scene.assets.AddKitAbility(kit, scene.Definition());
    bool removed = false;
    scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
        if (call == TestAbilityCall::Granted && !removed) {
            removed = true;
            CHECK(scene.Abilities().RemoveKit(scene.FirstKit()));
        }
    });
    const AbilityKitHandle second = scene.GiveKit(kit);
    CHECK(removed && !scene.Abilities().HasKit(second) && scene.IsBare() && logs.Took(0));
}

// 받는 동안이나 빼는 동안 컴포넌트가 World를 떠나도 된다.
TEST(AbilityKit_AnyListenerMayLeaveTheWorld) {
    enum class When : uint8 {
        Applied,
        Granted,
        End,
        EffectRemoved,
    };

    for (const When when : {When::Applied, When::Granted, When::End, When::EffectRemoved}) {
        KitScene scene;
        AbilityLogs logs;
        const ObjectHandle kit = scene.PowerKit(25.0f);
        scene.assets.AddKitEffect(kit, scene.Raising(50.0f));
        scene.assets.AddKitEffect(kit, scene.Raising(5.0f));
        scene.assets.AddKitAbility(kit, scene.Definition(), 1.0f, DashInput);
        const auto built = scene.BuiltKit(kit);
        bool left = false;
        const auto leave = [&](bool now) noexcept {
            if (now && !left) {
                left = true;
                scene.LeaveNow();
            }
        };
        scene.OnCall([&](TestAbilityCall call, TestAbility&) noexcept {
            leave((call == TestAbilityCall::Granted && when == When::Granted) ||
                  (call == TestAbilityCall::End && when == When::End));
        });
        auto watcher = AbilitySystemComponent::EffectWatcher::TryCreate(
            scene.world.system, [&](const AbilityEffectEvent& event) noexcept {
                leave(
                    (event.kind == AbilityEffectEventKind::Applied && when == When::Applied) ||
                    (event.kind == AbilityEffectEventKind::Removed && when == When::EffectRemoved));
            });
        REQUIRE(watcher);
        AbilitySystemComponent& abilities = scene.Abilities();
        auto watch = abilities.WatchEffects(Move(watcher.Value()));
        REQUIRE(watch);
        const auto given = abilities.GiveKit(built);
        CHECK(given);
        if (!left) {
            REQUIRE(abilities.PressInput(scene.world.Tag(DashInput)));
            CHECK(abilities.RemoveKit(given.Value()));
        }

        CHECK(left && logs.Took(0));
        scene.probe.hook.Reset();
    }
}

// --- 메모리 ---

TEST(AbilityKit_SurvivesOutOfMemory) {
    KitScene scene;
    AbilityLogs logs;
    const ObjectHandle kit = scene.PowerKit(25.0f);
    scene.assets.AddKitEffect(kit, scene.Raising(50.0f));
    scene.assets.AddKitAbility(kit, scene.Definition());
    const auto built = scene.BuiltKit(kit);
    AbilitySystemComponent& abilities = scene.Abilities();
    scene.recording.Reset();
    bool finished = false;
    uint32 refused = 0;
    uint32 partial = 0;
    for (uint32 attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto given = abilities.GiveKit(built);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        if (!given) {
            CHECK(given.Error() == ErrorCode::OutOfMemory && logs.Took(0));
            CHECK(scene.IsBare());
            ++refused;
            continue;
        }

        const bool whole = scene.HasPower() && scene.MaxHealth() == 150.0f &&
                           scene.AbilityCount() == 1 && abilities.IsKitReady(given.Value());
        (void)logs.logs.Pump();
        // 주지 못한 것이 있으면 알린다.
        CHECK(whole || logs.sink.errors + logs.sink.warnings != 0);
        partial += whole ? 0u : 1u;
        logs.sink.errors = 0;
        logs.sink.warnings = 0;
        if (abilities.HasKit(given.Value())) {
            CHECK(abilities.RemoveKit(given.Value()));
        }

        CHECK(scene.IsBare());
    }

    CHECK(refused > 1 && partial > 1);
}

} // namespace ability_kit_tests_file
} // namespace rocks::test
