#include "AbilityKitTestSupport.h"

#include <AbilitiesTestFixtures/TestEliteVitalsSet.generated.h>
#include <AbilitiesTestFixtures/TestEliteVitalsSet.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/AttributeDefaultsHandle.h>
#include <Abilities/AttributeSetEntry.h>
#include <Abilities/CheckAttributeDefaults.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/PlatformMath.h>

// World에 등록하는 수치의 처음 값이다(Docs/Design/Abilities 11.2.2절).
namespace rocks::test {

namespace attribute_defaults_tests_file {

namespace {

using abilities_fixture::TestEliteVitalsSet;
using abilities_fixture::TestPowerSet;
using abilities_fixture::TestVitalsSet;
using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::InitialValue;
using ability_test::KitScene;
using ability_test::SetSpec;
using ability_test::VitalKeys;

constexpr float ClassMana = 50.0f;

AttributeSetEntry Entry(AbilityScene& scene, TypeId set,
                        std::initializer_list<InitialValue> values) noexcept {
    AttributeSetEntry entry(scene.system);
    entry.set = ClassRef<AttributeSet>(set);
    for (const InitialValue& value : values) {
        const auto name = scene.names.TryIntern(value.attribute);
        if (!name || !entry.initial.TryPushBack(AttributeInitial{name.Value(), value.value})) {
            platform::Fatal("Test attribute default could not be made");
        }
    }

    return entry;
}

AbilityWorldSubsystem& SubsystemOf(AbilityScene& scene) noexcept {
    return *scene.world->GetSubsystem<AbilityWorldSubsystem>();
}

// 등록하지 못하면 Fatal이다.
AttributeDefaultsHandle Register(AbilityScene& scene, TypeId set,
                                 std::initializer_list<InitialValue> values) noexcept {
    const AttributeSetEntry entry = Entry(scene, set, values);
    auto added = SubsystemOf(scene).AddAttributeDefaults(Span<const AttributeSetEntry>(&entry, 1));
    if (!added) {
        platform::Fatal("Test attribute defaults could not be added");
    }

    return Move(added.Value());
}

// entries의 문제가 expected인지다. 비면 문제가 없어야 한다. World에 등록할 때도 같은 답이다.
bool Says(AbilityScene& scene, AbilityLogs& logs, Span<const AttributeSetEntry> entries,
          StringView expected) noexcept {
    StringBuilder<> problem(scene.system);
    const auto valid = CheckAttributeDefaults(scene.world->Objects(), entries, problem);
    const auto added = SubsystemOf(scene).AddAttributeDefaults(entries);
    const bool same = problem.View() == expected;
    if (!same) {
        printf("  %.*s\n", static_cast<int>(problem.View().ByteCount()), problem.View().Data());
    }

    if (expected.IsEmpty()) {
        return same && valid && added && logs.Took(0);
    }

    return same && !valid && valid.Error() == ErrorCode::InvalidArgument && !added &&
           added.Error() == ErrorCode::InvalidArgument && logs.Took(1, 0, expected);
}

} // namespace

// 클래스에 적힌 값, 기반 클래스의 항목, 파생 클래스의 항목, 컴포넌트의 initial 순서로 이긴다.
TEST(AttributeDefaults_LayerInOrder) {
    AbilityScene scene;
    AbilityLogs logs;
    const VitalKeys keys;
    const AttributeKey shield = AttributeKey::Of<TestEliteVitalsSet>("shield");
    // 파생 클래스의 것을 먼저 등록해도 기반 클래스의 것을 이긴다.
    const AttributeDefaultsHandle derived =
        Register(scene, TypeIdOf<TestEliteVitalsSet>(), {{"maxHealth", 300.0f}, {"shield", 40.0f}});
    const AttributeDefaultsHandle base =
        Register(scene, TypeIdOf<TestVitalsSet>(),
                 {{"health", 150.0f}, {"maxHealth", 200.0f}, {"mana", 20.0f}});
    REQUIRE(derived.IsValid() && base.IsValid());

    const ObjectHandle plain = scene.MakeWith<TestVitalsSet>();
    CHECK(scene.Current(plain, keys.maxHealth) == 200.0f && scene.Current(plain, keys.mana) == 20);
    // 모든 값을 적은 뒤에 자른다. 그래서 체력이 클래스의 최대 체력에서 잘리지 않는다.
    CHECK(scene.Current(plain, keys.health) == 150.0f && scene.Base(plain, keys.health) == 150.0f);

    const ObjectHandle elite = scene.MakeWith<TestEliteVitalsSet>();
    CHECK(scene.Current(elite, keys.maxHealth) == 300.0f && scene.Current(elite, shield) == 40.0f);
    CHECK(scene.Current(elite, keys.health) == 150.0f && scene.Current(elite, keys.mana) == 20.0f);

    const InitialValue initial[] = {{"maxHealth", 120.0f}};
    const SetSpec own{TypeIdOf<TestEliteVitalsSet>(), initial};
    const ObjectHandle chosen = scene.Make(Span<const SetSpec>(&own, 1));
    CHECK(scene.Current(chosen, keys.maxHealth) == 120.0f);
    CHECK(scene.Current(chosen, keys.health) == 120.0f && scene.Current(chosen, shield) == 40.0f);
    CHECK(scene.Current(chosen, keys.mana) == 20.0f && logs.Took(0));
}

// 같은 클래스면 나중에 등록한 것이 이긴다. 내린 것은 그 뒤에 붙는 묶음만 잃는다.
TEST(AttributeDefaults_LaterRegistrationWins) {
    const VitalKeys keys;
    AbilityScene scene;
    AbilityLogs logs;
    const auto manaOfNew = [&]() noexcept {
        return scene.Current(scene.MakeWith<TestVitalsSet>(), keys.mana);
    };
    const ObjectHandle before = scene.MakeWith<TestVitalsSet>();
    AttributeDefaultsHandle first = Register(scene, TypeIdOf<TestVitalsSet>(), {{"mana", 20.0f}});
    CHECK(scene.Current(before, keys.mana) == ClassMana && manaOfNew() == 20.0f);
    AttributeDefaultsHandle second = Register(scene, TypeIdOf<TestVitalsSet>(), {{"mana", 30.0f}});
    const ObjectHandle during = scene.MakeWith<TestVitalsSet>();
    CHECK(scene.Current(during, keys.mana) == 30.0f);

    // 옮긴 handle이 등록을 이어 갖는다.
    AttributeDefaultsHandle moved = Move(second);
    CHECK(moved.IsValid() && !second.IsValid() && manaOfNew() == 30.0f);
    moved.Reset();
    CHECK(!moved.IsValid() && manaOfNew() == 20.0f);
    first.Reset();
    CHECK(manaOfNew() == ClassMana);
    CHECK(scene.Current(before, keys.mana) == ClassMana);
    CHECK(scene.Current(during, keys.mana) == 30.0f && logs.Took(0));

    // World가 먼저 끝나도 놓을 수 있다.
    AttributeDefaultsHandle late = Register(scene, TypeIdOf<TestVitalsSet>(), {{"mana", 1.0f}});
    scene.End();
    CHECK(late.IsValid());
    late.Reset();
    CHECK(!late.IsValid());
}

// 실행 중에 붙인 묶음과 AbilityKit이 준 묶음도 듣는다. AbilityKit에 적힌 값이 이긴다.
TEST(AttributeDefaults_ReachKitsAndLateSets) {
    KitScene scene;
    AbilityLogs logs;
    const AttributeKey attack = AttributeKey::Of<TestPowerSet>("attack");
    const AttributeDefaultsHandle defaults =
        Register(scene.world, TypeIdOf<TestPowerSet>(), {{"strength", 40.0f}, {"attack", 5.0f}});
    REQUIRE(scene.Abilities().AddAttributeSet<TestPowerSet>());
    CHECK(scene.Strength() == 40.0f && scene.world.Current(scene.component, attack) == 5.0f);
    REQUIRE(scene.Abilities().RemoveAttributeSet(TypeIdOf<TestPowerSet>()));
    const AbilityKitHandle kit = scene.GiveKit(scene.PowerKit(25.0f));
    CHECK(scene.Strength() == 25.0f && scene.world.Current(scene.component, attack) == 5.0f);
    CHECK(scene.Abilities().RemoveKit(kit) && scene.IsBare() && logs.Took(0));
}

TEST(AttributeDefaults_RefusesWrongEntries) {
    AbilityScene scene;
    AbilityLogs logs;
    const VitalKeys keys;
    const TypeId vitals = TypeIdOf<TestVitalsSet>();
    const auto says = [&](const AttributeSetEntry& entry, StringView expected) noexcept {
        return Says(scene, logs, Span<const AttributeSetEntry>(&entry, 1), expected);
    };
    CHECK(Says(scene, logs, {}, ""));
    CHECK(says(Entry(scene, vitals, {{"mana", 1.0f}}), ""));
    CHECK(says(Entry(scene, {}, {{"mana", 1.0f}}),
               "attribute defaults entry 0 has no attribute set class"));
    CHECK(says(Entry(scene, TypeId{Guid{1, 2}}, {{"mana", 1.0f}}),
               "attribute defaults entry 0 names a class that does not exist"));
    CHECK(says(Entry(scene, TypeIdOf<Actor>(), {{"mana", 1.0f}}),
               "attribute defaults entry 0 names a class that is not an attribute set"));
    CHECK(says(Entry(scene, vitals, {}),
               "attribute defaults entry 0 (TestVitalsSet) has no initial values"));
    CHECK(says(Entry(scene, vitals, {{"mana", 1.0f}, {"wisdom", 1.0f}}),
               "attribute defaults entry 0: TestVitalsSet has no attribute 'wisdom'"));
    // 수치가 아닌 필드다.
    CHECK(says(Entry(scene, vitals, {{"regeneration", 1.0f}}),
               "attribute defaults entry 0: TestVitalsSet has no attribute 'regeneration'"));
    // 기반 클래스에는 파생 클래스의 수치가 없다.
    CHECK(says(Entry(scene, vitals, {{"shield", 1.0f}}),
               "attribute defaults entry 0: TestVitalsSet has no attribute 'shield'"));
    CHECK(says(Entry(scene, vitals, {{"mana", platform::PlatformMath::QuietNaN<float>()}}),
               "attribute defaults entry 0: the value of TestVitalsSet.mana is not a finite "
               "number"));
    Array<AttributeSetEntry> twice(scene.system);
    REQUIRE(twice.TryPushBack(Entry(scene, vitals, {{"mana", 1.0f}})));
    REQUIRE(twice.TryPushBack(Entry(scene, TypeIdOf<TestPowerSet>(), {{"attack", 1.0f}})));
    REQUIRE(twice.TryPushBack(Entry(scene, vitals, {{"mana", 2.0f}})));
    CHECK(
        Says(scene, logs, twice.View(), "attribute defaults entries 0 and 2 name the same class"));
    // 아무것도 등록되지 않았다. 성공한 것도 handle을 바로 놓았다.
    CHECK(scene.Current(scene.MakeWith<TestVitalsSet>(), keys.mana) == ClassMana);
}

// 등록과 붙이기의 할당을 하나씩 실패시킨다. 반만 등록하거나 반만 붙이지 않는다.
TEST(AttributeDefaults_SurvivesAllocationFailure) {
    AbilityScene scene;
    AbilityLogs logs;
    const AttributeKey strength = AttributeKey::Of<TestPowerSet>("strength");
    const AttributeKey attack = AttributeKey::Of<TestPowerSet>("attack");
    const AttributeSetEntry entry =
        Entry(scene, TypeIdOf<TestPowerSet>(), {{"strength", 40.0f}, {"attack", 5.0f}});
    const ObjectHandle component = scene.Make();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    AttributeDefaultsHandle handle;
    uint32 refused = 0;
    for (usize attempt = 1; !handle.IsValid(); ++attempt) {
        scene.memory.FailOnAttempt(attempt);
        auto added =
            SubsystemOf(scene).AddAttributeDefaults(Span<const AttributeSetEntry>(&entry, 1));
        scene.memory.DisableFailure();
        if (added) {
            handle = Move(added.Value());
        } else {
            ++refused;
            CHECK(added.Error() == ErrorCode::OutOfMemory);
            REQUIRE(abilities.AddAttributeSet<TestPowerSet>());
            CHECK(scene.Current(component, strength) == 10.0f);
            REQUIRE(abilities.RemoveAttributeSet(TypeIdOf<TestPowerSet>()));
        }
    }

    CHECK(refused != 0);
    refused = 0;
    bool attached = false;
    for (usize attempt = 1; !attached; ++attempt) {
        scene.memory.FailOnAttempt(attempt);
        const auto added = abilities.AddAttributeSet<TestPowerSet>();
        scene.memory.DisableFailure();
        attached = added.IsOk();
        if (!attached) {
            ++refused;
            CHECK(added.Error() == ErrorCode::OutOfMemory);
            CHECK(abilities.FindAttributeSet(TypeIdOf<TestPowerSet>()).IsNull());
        }
    }

    CHECK(refused != 0 && scene.Current(component, strength) == 40.0f);
    CHECK(scene.Current(component, attack) == 5.0f);
    (void)logs.Took(0);
}

} // namespace attribute_defaults_tests_file

} // namespace rocks::test
