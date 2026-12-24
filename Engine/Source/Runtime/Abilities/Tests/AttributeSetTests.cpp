#include "AbilityTestSupport.h"

#include <AbilitiesTestFixtures/TestEliteVitalsSet.generated.h>
#include <AbilitiesTestFixtures/TestEliteVitalsSet.h>
#include <AbilitiesTestFixtures/TestGuardVitalsSet.generated.h>
#include <AbilitiesTestFixtures/TestGuardVitalsSet.h>
#include <AbilitiesTestFixtures/TestPowerSet.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.h>
#include <Abilities/AttributeRef.h>
#include <Abilities/AttributeSet.generated.h>
#include <Platform/PlatformMath.h>

// 수치 묶음을 만들고 붙이고 떼는 시험이다(Docs/Design/Abilities 2.1·2.2절).
namespace rocks::test {

namespace attribute_set_tests_file {

namespace {

using namespace ability_test;
using abilities_fixture::TestEliteVitalsSet;
using abilities_fixture::TestGuardVitalsSet;
using abilities_fixture::TestPowerSet;

constexpr TypeId UnknownSet{Guid{0x4e4f544845524531ull, 0x4e4f544845524532ull}};

} // namespace

// 수치는 필드의 id다. 파생 묶음에서도 같고, 수치가 아닌 필드는 이름으로 찾지 못한다.
TEST(AttributeKey_NamesAField) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const VitalKeys keys;
    CHECK(keys.health.IsValid() && keys.mana.IsValid() && !(keys.health == keys.mana));
    CHECK(AttributeKey::Of<TestEliteVitalsSet>("health") == keys.health);
    CHECK(AttributeKey::Of<TestVitalsSet>("HEALTH") == keys.health);
    CHECK(AttributeKey::Of<TestEliteVitalsSet>("shield").IsValid());
    CHECK(!AttributeKey::Of<TestVitalsSet>("shield").IsValid());
    CHECK(!AttributeKey::Of<TestVitalsSet>("regeneration").IsValid());
    CHECK(!AttributeKey::Of<TestVitalsSet>("").IsValid() && !AttributeKey{}.IsValid());
}

TEST(AttributeRef_Resolves) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const auto resolve = [&](TypeId set, StringView attribute) noexcept {
        AttributeRef ref;
        ref.set = ClassRef<AttributeSet>(set);
        auto name = scene.names.TryIntern(attribute);
        CHECK(name);
        ref.attribute = name ? name.Value() : Name{};
        return ref.Resolve(scene.types, scene.names);
    };
    const auto health = resolve(TypeIdOf<TestEliteVitalsSet>(), "health");
    CHECK(health && health.Value() == VitalKeys{}.health);
    CHECK(resolve(TypeIdOf<TestVitalsSet>(), "shield").Error() == ErrorCode::NotFound);
    CHECK(resolve(TypeIdOf<TestVitalsSet>(), "regeneration").Error() == ErrorCode::NotFound);
    CHECK(resolve(TypeIdOf<Actor>(), "health").Error() == ErrorCode::InvalidArgument);
    CHECK(resolve(UnknownSet, "health").Error() == ErrorCode::NotFound);
    CHECK(AttributeRef{}.IsNull());
    CHECK(AttributeRef{}.Resolve(scene.types, scene.names).Error() == ErrorCode::InvalidArgument);
}

// 처음 값을 모두 적은 뒤에 자른다. 체력을 최대 체력보다 먼저 적어도 최대 체력까지 찬다.
TEST(AttributeSet_InitialValues) {
    AbilityLogs logs;
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const VitalKeys keys;
    const InitialValue values[] = {{"health", 150.0f}, {"maxHealth", 200.0f}};
    const InitialValue tooMuch[] = {{"health", 500.0f}, {"maxHealth", 80.0f}};
    const SetSpec set{TypeIdOf<TestVitalsSet>(), values};
    const SetSpec clamped{TypeIdOf<TestVitalsSet>(), tooMuch};
    const ObjectHandle first = scene.Make(Span<const SetSpec>(&set, 1));
    const ObjectHandle second = scene.Make(Span<const SetSpec>(&clamped, 1));
    CHECK(scene.Current(first, keys.health) == 150.0f && scene.Base(first, keys.health) == 150.0f);
    CHECK(scene.Current(first, keys.maxHealth) == 200.0f);
    // 적지 않은 수치는 클래스의 값이다.
    CHECK(scene.Current(first, keys.mana) == 50.0f);
    CHECK(scene.Current(second, keys.health) == 80.0f && scene.Base(second, keys.health) == 80.0f);

    // 묶음의 필드도 같은 값이고, 붙인 것은 바뀐 것이 아니다.
    const TestVitalsSet& attached = scene.Attached<TestVitalsSet>(first);
    CHECK(attached.health.currentValue == 150.0f && attached.health.baseValue == 150.0f);
    CHECK(attached.AbilitySystem() == &scene.Abilities(first));
    CHECK(attached.KeyOf(attached.mana) == keys.mana && !attached.KeyOf({}).IsValid());
    CHECK(attached.Is(keys.health, attached.health) && !attached.Is(keys.health, attached.mana));
    CHECK(!attached.Is({}, attached.health));
    CHECK(attached.baseChanges == 0 && attached.currentChanges == 0);
    CHECK(scene.Frame() && attached.currentChanges == 0 && logs.Took(0));
}

TEST(AttributeSet_WrongInitialValuesAreReported) {
    AbilityLogs logs;
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const VitalKeys keys;
    const auto make = [&](const InitialValue(&values)[2]) noexcept {
        const SetSpec set{TypeIdOf<TestVitalsSet>(), values};
        return scene.Make(Span<const SetSpec>(&set, 1));
    };
    const InitialValue misspelled[] = {{"heatlh", 1.0f}, {"mana", 5.0f}};
    CHECK(scene.Current(make(misspelled), keys.mana) == 5.0f);
    CHECK(logs.Took(1, 0, "TestVitalsSet has no attribute heatlh"));
    const InitialValue plain[] = {{"regeneration", 1.0f}, {"mana", 6.0f}};
    CHECK(scene.Current(make(plain), keys.mana) == 6.0f);
    CHECK(logs.Took(1, 0, "has no attribute regeneration"));
    const InitialValue broken[] = {{"health", platform::PlatformMath::QuietNaN<float>()},
                                   {"mana", 7.0f}};
    const ObjectHandle last = make(broken);
    CHECK(scene.Current(last, keys.health) == 100.0f && scene.Current(last, keys.mana) == 7.0f);
    CHECK(logs.Took(1, 0, "rocks::abilities_fixture::TestVitalsSet.health is not a finite number"));
}

// 잘못 적은 묶음은 알리고 나머지를 쓴다.
TEST(AttributeSet_WrongSetsAreReported) {
    AbilityLogs logs;
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const SetSpec sets[] = {{TypeId{}, {}},
                            {UnknownSet, {}},
                            {TypeIdOf<Actor>(), {}},
                            {TypeIdOf<TestVitalsSet>(), {}},
                            {TypeIdOf<TestVitalsSet>(), {}},
                            {TypeIdOf<TestPowerSet>(), {}}};
    const ObjectHandle component = scene.Make(sets);
    CHECK(logs.Took(4, 0, "could not create attribute set"));
    CHECK(!scene.Abilities(component).FindAttributeSet(TypeIdOf<TestVitalsSet>()).IsNull());
    CHECK(!scene.Abilities(component).FindAttributeSet(TypeIdOf<TestPowerSet>()).IsNull());
}

// 편집 World에서는 컴포넌트가 깨어나지 않으므로 묶음이 없다.
TEST(AttributeSet_NotMadeInEditorWorlds) {
    AbilityScene scene(WorldKind::Editor);
    REQUIRE(scene.Ready());
    const ObjectHandle component = scene.MakeWith<TestVitalsSet>();
    CHECK(scene.Abilities(component).AttributeSets().Size() == 1);
    CHECK(scene.Abilities(component).FindAttributeSet(TypeIdOf<TestVitalsSet>()).IsNull());
}

TEST(AttributeSet_AddErrors) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    AbilitySystemComponent& abilities = scene.Abilities(scene.Make());
    CHECK(abilities.AddAttributeSet<AttributeSet>().Error() == ErrorCode::InvalidArgument);
    CHECK(abilities.AddAttributeSet<Actor>().Error() == ErrorCode::InvalidArgument);
    CHECK(abilities.AddAttributeSet(UnknownSet).Error() == ErrorCode::NotFound);
    CHECK(abilities.RemoveAttributeSet(TypeIdOf<TestVitalsSet>()).Error() == ErrorCode::NotFound);

    // 같은 클래스, 기반과 파생, 기반의 수치를 나눠 가진 묶음은 함께 붙지 않는다.
    const auto elite = abilities.AddAttributeSet<TestEliteVitalsSet>();
    REQUIRE(elite);
    CHECK(abilities.AddAttributeSet<TestEliteVitalsSet>().Error() == ErrorCode::AlreadyExists);
    CHECK(abilities.AddAttributeSet<TestVitalsSet>().Error() == ErrorCode::AlreadyExists);
    CHECK(abilities.AddAttributeSet<TestGuardVitalsSet>().Error() == ErrorCode::AlreadyExists);
    CHECK(abilities.AddAttributeSet<TestPowerSet>());

    // 기반 클래스로도 찾고 뗀다.
    CHECK(abilities.FindAttributeSet(TypeIdOf<TestVitalsSet>()) == elite.Value());
    CHECK(abilities.FindAttributeSet(TypeIdOf<TestGuardVitalsSet>()).IsNull());
    CHECK(abilities.RemoveAttributeSet(TypeIdOf<TestGuardVitalsSet>()).Error() ==
          ErrorCode::NotFound);
    CHECK(abilities.RemoveAttributeSet(TypeIdOf<TestVitalsSet>()));
    CHECK(!abilities.Attribute(VitalKeys{}.health).HasValue());
    CHECK(abilities.AddAttributeSet<TestGuardVitalsSet>());
}

// 등록되기 전의 컴포넌트는 모든 것을 거절한다.
TEST(AbilitySystem_NotReadyBeforeRegistration) {
    SystemAllocator allocator;
    AbilitySystemComponent abilities(allocator);
    const AttributeKey health = VitalKeys{}.health;
    CHECK(abilities.AddAttributeSet<TestVitalsSet>().Error() == ErrorCode::NotReady);
    CHECK(abilities.RemoveAttributeSet(TypeIdOf<TestVitalsSet>()).Error() == ErrorCode::NotReady);
    CHECK(abilities.FindAttributeSet(TypeIdOf<TestVitalsSet>()).IsNull());
    CHECK(!abilities.Attribute(health).HasValue());
    CHECK(abilities.SetAttributeBase(health, 1.0f).Error() == ErrorCode::NotReady);
    CHECK(abilities.ApplyToAttribute(health, AttributeOp::Add, 1.0f).Error() ==
          ErrorCode::NotReady);
    CHECK(abilities.WatchAttribute(health, {}).Error() == ErrorCode::NotReady);
    CHECK(abilities.OwnedTags() == nullptr && abilities.TagCount(tags::TagId{1}) == 0);
    CHECK(abilities.AddLooseTag(tags::TagId{1}).Error() == ErrorCode::NotReady);
    CHECK(abilities.RemoveLooseTag(tags::TagId{1}).Error() == ErrorCode::NotReady);
    CHECK(abilities.WatchTag(tags::TagId{1}, TagWatchKind::Count, {}).Error() ==
          ErrorCode::NotReady);
}

// 묶음은 컴포넌트가 쥔다. 떼면 GC가 거둔다.
TEST(AttributeSet_LivesWithTheComponent) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle component = scene.MakeWith<TestVitalsSet>();
    const ObjectHandle set = scene.Abilities(component).FindAttributeSet(TypeIdOf<TestVitalsSet>());
    const auto collect = [&]() noexcept {
        scene.world->RequestFullCollection();
        CHECK(scene.Frame() && scene.Frame());
    };
    collect();
    CHECK(scene.world->Resolve<TestVitalsSet>(set));
    CHECK(scene.Abilities(component).RemoveAttributeSet(TypeIdOf<TestVitalsSet>()));
    CHECK(scene.Get<TestVitalsSet>(set).AbilitySystem() == nullptr);
    collect();
    CHECK(!scene.world->Resolve<TestVitalsSet>(set));

    const ObjectHandle other = scene.MakeWith<TestVitalsSet>();
    const ObjectHandle owned = scene.Abilities(other).FindAttributeSet(TypeIdOf<TestVitalsSet>());
    REQUIRE(scene.world->DestroyComponent(other));
    collect();
    CHECK(!scene.world->Resolve<TestVitalsSet>(owned));
}

// 살아 있는 변경은 묶음을 떼어도 남아, 다시 붙이면 바로 듣는다.
TEST(AttributeSet_ContributionsSurviveReattaching) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle component = scene.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    detail::AttributeTable& table = scene.State(component).Attributes();
    const AttributeKey mana = VitalKeys{}.mana;
    auto node = table.FindOrAdd(mana);
    REQUIRE(node);
    const auto added = table.AddContribution(*node.Value(), {.magnitude = 10.0f});
    REQUIRE(added && table.Settle());
    CHECK(scene.Current(component, mana) == 60.0f && scene.Base(component, mana) == 50.0f);

    REQUIRE(abilities.RemoveAttributeSet(TypeIdOf<TestVitalsSet>()));
    CHECK(!abilities.Attribute(mana).HasValue());
    // 묶음이 없는 동안에도 변경을 붙이고 뗄 수 있다.
    REQUIRE(table.AddContribution(*node.Value(), {.magnitude = 5.0f}) && table.Settle());
    REQUIRE(abilities.AddAttributeSet<TestVitalsSet>());
    CHECK(scene.Current(component, mana) == 65.0f);
    CHECK(scene.Attached<TestVitalsSet>(component).currentChanges == 0);
    table.RemoveContribution(*node.Value(), added.Value());
    CHECK(table.Settle() && scene.Current(component, mana) == 55.0f);
    CHECK(scene.Attached<TestVitalsSet>(component).currentChanges == 1);
}

// 살아 있는 변경이 최대 체력을 올리고 있으면, 다시 붙인 체력은 오른 최대에서 자른다. 필드의 순서와
// 상관없고, 붙이는 것은 알리지 않는다.
TEST(AttributeSet_ReattachingClampsAgainstTheRealMaximum) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const VitalKeys keys;
    const ObjectHandle component = scene.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    detail::AttributeTable& table = scene.State(component).Attributes();
    REQUIRE(abilities.RemoveAttributeSet(TypeIdOf<TestVitalsSet>()));
    auto maximum = table.FindOrAdd(keys.maxHealth);
    auto health = table.FindOrAdd(keys.health);
    REQUIRE(maximum && health);
    REQUIRE(table.AddContribution(*maximum.Value(), {.magnitude = 50.0f}));
    uint32 notices = 0;
    auto function = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.system, [&](const AttributeChange&) noexcept { ++notices; });
    REQUIRE(function);
    const auto watch = abilities.WatchAttribute(keys.health, Move(function.Value()));
    REQUIRE(watch);

    const auto name = scene.names.TryIntern("health");
    REQUIRE(name);
    const AttributeInitial initial{name.Value(), 130.0f};
    REQUIRE(table.AddSet(TypeIdOf<TestVitalsSet>(), Span<const AttributeInitial>(&initial, 1)));
    CHECK(scene.Current(component, keys.maxHealth) == 150.0f);
    CHECK(scene.Base(component, keys.health) == 130.0f);
    CHECK(scene.Current(component, keys.health) == 130.0f);
    CHECK(scene.Attached<TestVitalsSet>(component).health.currentValue == 130.0f);

    // 지금 값만 오른 체력도 처음부터 맞다.
    REQUIRE(abilities.RemoveAttributeSet(TypeIdOf<TestVitalsSet>()));
    REQUIRE(table.AddContribution(*health.Value(), {.magnitude = 30.0f}));
    REQUIRE(abilities.AddAttributeSet<TestVitalsSet>());
    CHECK(scene.Base(component, keys.health) == 100.0f);
    CHECK(scene.Current(component, keys.health) == 130.0f);
    CHECK(notices == 0 && scene.Attached<TestVitalsSet>(component).currentChanges == 0);
}

// 붙일 때 ClampBase가 유한하지 않은 값을 내면 알리고 자르지 않은 값을 쓴다.
TEST(AttributeSet_BrokenClampIsReportedWhenAttaching) {
    AbilityLogs logs;
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const InitialValue broken[] = {{"mana", TestVitalsSet::BrokenMana}};
    const SetSpec set{TypeIdOf<TestVitalsSet>(), broken};
    const ObjectHandle component = scene.Make(Span<const SetSpec>(&set, 1));
    CHECK(scene.Current(component, VitalKeys{}.mana) == TestVitalsSet::BrokenMana);
    CHECK(logs.Took(1, 0, "ClampBase of rocks::abilities_fixture::TestVitalsSet.mana"));
}

// 할당이 어디서 실패해도 묶음은 통째로 붙거나 붙지 않는다.
TEST(AttributeSet_AddSurvivesAllocationFailure) {
    AbilityLogs logs;
    AbilityScene scene;
    REQUIRE(scene.Ready());
    constexpr uint64 MaxAttempts = 256;
    const VitalKeys keys;
    const auto mana = scene.names.TryIntern("mana");
    Array<AttributeInitial> initial(scene.system);
    REQUIRE(mana && initial.TryPushBack(AttributeInitial{mana.Value(), 5.0f}));
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; !finished && attempt < MaxAttempts; ++attempt) {
        const ObjectHandle component = scene.Make();
        AbilitySystemComponent& abilities = scene.Abilities(component);
        detail::AttributeTable& table = scene.State(component).Attributes();
        scene.memory.FailOnAttempt(attempt);
        const auto added = table.AddSet(TypeIdOf<TestVitalsSet>(), initial.View());
        finished = scene.memory.Attempts() < attempt;
        scene.memory.DisableFailure();
        if (!added) {
            ++failures;
            // 다시 센 값을 필드에 적다가 실패한 것은 까닭이 로그에 있다.
            CHECK(added.Error() ==
                  (logs.Took(0) ? ErrorCode::OutOfMemory : ErrorCode::DependencyFailed));
            CHECK(abilities.FindAttributeSet(TypeIdOf<TestVitalsSet>()).IsNull());
            CHECK(!abilities.Attribute(keys.health).HasValue());
            REQUIRE(table.AddSet(TypeIdOf<TestVitalsSet>(), initial.View()));
        }

        CHECK(scene.Current(component, keys.mana) == 5.0f);
        CHECK(scene.Attached<TestVitalsSet>(component).mana.currentValue == 5.0f);
        CHECK(abilities.SetAttributeBase(keys.health, 40.0f));
        CHECK(scene.Current(component, keys.health) == 40.0f);
        CHECK(scene.Attached<TestVitalsSet>(component).health.currentValue == 40.0f);
    }

    CHECK(finished && failures > 0);
}

} // namespace attribute_set_tests_file

} // namespace rocks::test
