#include "AbilityTestSupport.h"

#include <AbilitiesTestFixtures/TestPowerSet.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

// 수치를 바꾸고 자르고 묶음의 hook을 부르는 시험이다(Docs/Design/Abilities 2.1·2.3절).
namespace rocks::test {

namespace attribute_value_tests_file {

namespace {

using namespace ability_test;
using abilities_fixture::TestPowerSet;

// TestVitalsSet 하나가 있는 컴포넌트다.
struct VitalScene : AbilityScene {
    VitalScene() noexcept {
        if (Ready()) {
            component = MakeWith<TestVitalsSet>();
        }
    }

    AbilitySystemComponent& Owner() noexcept {
        return Abilities(component);
    }

    TestVitalsSet& Set() noexcept {
        return Attached<TestVitalsSet>(component);
    }

    detail::AttributeTable& Table() noexcept {
        return State(component).Attributes();
    }

    // key에 살아 있는 변경을 붙이고 다시 센다. 실패하면 0이다.
    uint64 Put(const AttributeKey& key, AttributeOp op, float magnitude) noexcept {
        auto node = Table().FindOrAdd(key);
        if (!node) {
            return 0;
        }

        const auto added =
            Table().AddContribution(*node.Value(), {.op = op, .magnitude = magnitude});
        return added && Table().Settle() ? added.Value() : 0;
    }

    void Take(const AttributeKey& key, uint64 id) noexcept {
        Table().RemoveContribution(*Table().FindOrAdd(key).Value(), id);
        CHECK(Table().Settle());
    }

    float Now(const AttributeKey& key) noexcept {
        return Current(component, key);
    }

    VitalKeys keys;
    ObjectHandle component;
};

} // namespace

TEST(AttributeValue_SetBase) {
    VitalScene scene;
    REQUIRE(scene.Ready());
    AbilitySystemComponent& abilities = scene.Owner();
    const TestVitalsSet& set = scene.Set();
    REQUIRE(abilities.SetAttributeBase(scene.keys.health, 30.0f));
    CHECK(scene.Now(scene.keys.health) == 30.0f && set.health.baseValue == 30.0f);
    // hook이 불릴 때 지금 값도 이미 새 값이다.
    CHECK(set.baseChanges == 1 && set.lastOld == 100.0f && set.lastNow == 30.0f);
    CHECK(set.lastSeenCurrent == 30.0f && set.currentChanges == 1);

    // ClampBase가 자른 값이 바탕값이다. 자른 뒤 같은 값이면 아무 일도 없다.
    REQUIRE(abilities.SetAttributeBase(scene.keys.health, 500.0f));
    CHECK(scene.Now(scene.keys.health) == 100.0f && set.lastNow == 100.0f);
    CHECK(set.baseChanges == 2 && set.currentChanges == 2);
    CHECK(abilities.SetAttributeBase(scene.keys.health, 900.0f));
    CHECK(abilities.SetAttributeBase(scene.keys.health, 100.0f));
    CHECK(set.baseChanges == 2 && set.currentChanges == 2);
    REQUIRE(abilities.SetAttributeBase(scene.keys.health, -5.0f));
    CHECK(scene.Now(scene.keys.health) == 0.0f && set.lastNow == 0.0f);
}

TEST(AttributeValue_Apply) {
    VitalScene scene;
    REQUIRE(scene.Ready());
    AbilitySystemComponent& abilities = scene.Owner();
    const AttributeKey mana = scene.keys.mana;
    CHECK(abilities.ApplyToAttribute(mana, AttributeOp::Add, -10.0f) && scene.Now(mana) == 40.0f);
    CHECK(abilities.ApplyToAttribute(mana, AttributeOp::Multiply, 0.5f));
    CHECK(scene.Now(mana) == 20.0f);
    CHECK(abilities.ApplyToAttribute(mana, AttributeOp::Divide, 0.0f) && scene.Now(mana) == 20.0f);
    CHECK(abilities.ApplyToAttribute(mana, AttributeOp::Override, 8.0f) && scene.Now(mana) == 8.0f);

    // 즉시 변경은 지금 값이 아니라 바탕값에 한다.
    REQUIRE(scene.Put(mana, AttributeOp::Add, 100.0f) != 0 && scene.Now(mana) == 108.0f);
    CHECK(abilities.ApplyToAttribute(mana, AttributeOp::Multiply, 2.0f));
    CHECK(scene.Base(scene.component, mana) == 16.0f && scene.Now(mana) == 116.0f);
}

TEST(AttributeValue_Errors) {
    VitalScene scene;
    REQUIRE(scene.Ready());
    AbilitySystemComponent& abilities = scene.Owner();
    const float broken = platform::PlatformMath::QuietNaN<float>();
    const AttributeKey attack = AttributeKey::Of<TestPowerSet>("attack");
    CHECK(attack.IsValid() && !abilities.Attribute(attack).HasValue());
    CHECK(!abilities.Attribute({}).HasValue());
    CHECK(abilities.SetAttributeBase(attack, 1.0f).Error() == ErrorCode::NotFound);
    CHECK(abilities.SetAttributeBase({}, 1.0f).Error() == ErrorCode::NotFound);
    CHECK(abilities.ApplyToAttribute(attack, AttributeOp::Add, 1.0f).Error() ==
          ErrorCode::NotFound);
    CHECK(abilities.SetAttributeBase(scene.keys.mana, broken).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(abilities.ApplyToAttribute(scene.keys.mana, AttributeOp::Override, broken).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.Now(scene.keys.mana) == 50.0f && scene.Set().baseChanges == 0);
}

// 지금 값을 자른 것은 보이는 값일 뿐이다. 다시 셀 때는 자르지 않은 값에서 센다.
TEST(AttributeValue_ClampCurrentKeepsTheRealValue) {
    VitalScene scene;
    REQUIRE(scene.Ready());
    const AttributeKey health = scene.keys.health;
    const uint64 more = scene.Put(health, AttributeOp::Add, 50.0f);
    CHECK(more != 0 && scene.Now(health) == 100.0f);
    const uint64 less = scene.Put(health, AttributeOp::Add, -30.0f);
    CHECK(less != 0 && scene.Now(health) == 100.0f && scene.Set().currentChanges == 0);
    scene.Take(health, more);
    CHECK(scene.Now(health) == 70.0f && scene.Base(scene.component, health) == 100.0f);
    CHECK(scene.Set().currentChanges == 1 && scene.Set().baseChanges == 0);
    scene.Take(health, less);
    CHECK(scene.Now(health) == 100.0f && scene.Set().currentChanges == 2);
}

// 유한하지 않은 값은 어디서 나와도 적지 않는다.
TEST(AttributeValue_NotFiniteResults) {
    AbilityLogs logs;
    VitalScene scene;
    REQUIRE(scene.Ready());
    AbilitySystemComponent& abilities = scene.Owner();
    const AttributeKey mana = scene.keys.mana;
    scene.Set().breaksBase = true;
    CHECK(abilities.SetAttributeBase(mana, 20.0f).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(1, 0, "ClampBase of TestVitalsSet.mana"));
    CHECK(scene.Now(mana) == 50.0f && scene.Base(scene.component, mana) == 50.0f);
    scene.Set().breaksBase = false;

    // 지금 값을 자르지 못하면 앞의 지금 값이 남는다. 바탕값은 바뀐다.
    scene.Set().breaksCurrent = true;
    CHECK(abilities.SetAttributeBase(mana, 20.0f));
    CHECK(logs.Took(1, 0, "The value of TestVitalsSet.mana is not a finite number"));
    CHECK(scene.Now(mana) == 50.0f && scene.Base(scene.component, mana) == 20.0f);
    scene.Set().breaksCurrent = false;
    CHECK(abilities.SetAttributeBase(mana, 30.0f) && scene.Now(mana) == 30.0f);

    // 셈이 넘친 것이다.
    REQUIRE(scene.Put(mana, AttributeOp::Multiply, 1e30f) != 0);
    CHECK(logs.Took(0));
    const uint64 overflow = scene.Put(mana, AttributeOp::MultiplyCompound, 1e30f);
    CHECK(overflow != 0 && logs.Took(1, 0, "not a finite number"));
    scene.Take(mana, overflow);
    CHECK(logs.Took(0));
}

// 0으로 나누는 변경은 생길 때 한 번만 알린다.
TEST(AttributeValue_DivideByZeroWarnsOnce) {
    AbilityLogs logs;
    VitalScene scene;
    REQUIRE(scene.Ready());
    const AttributeKey mana = scene.keys.mana;
    const uint64 zero = scene.Put(mana, AttributeOp::Divide, 0.0f);
    CHECK(scene.Now(mana) == 50.0f && logs.Took(0, 1, "Divide modifiers of TestVitalsSet.mana"));
    CHECK(scene.Owner().SetAttributeBase(mana, 40.0f) && scene.Now(mana) == 40.0f);
    CHECK(logs.Took(0));
    scene.Take(mana, zero);
    CHECK(scene.Put(mana, AttributeOp::Divide, 0.0f) != 0 && logs.Took(0, 1));
}

// 묶음의 StackRule이 고른 규칙으로 센다.
TEST(AttributeValue_StackRule) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle component = scene.MakeWith<TestPowerSet>();
    detail::AttributeTable& table = scene.State(component).Attributes();
    const AttributeKey speed = AttributeKey::Of<TestPowerSet>("moveSpeed");
    const AttributeKey strength = AttributeKey::Of<TestPowerSet>("strength");
    for (const AttributeKey* const key : {&speed, &strength}) {
        auto node = table.FindOrAdd(*key);
        REQUIRE(node);
        for (const float magnitude : {0.75f, 0.5f}) {
            REQUIRE(table.AddContribution(
                *node.Value(), {.op = AttributeOp::MultiplyCompound, .magnitude = magnitude}));
        }
    }

    REQUIRE(table.Settle());
    CHECK(scene.Current(component, speed) == 300.0f);
    CHECK(scene.Current(component, strength) == 3.75f);
}

// hook 안에서 바탕값을 바꿔도 된다. 지금 값의 알림은 바깥 변경까지 끝난 뒤에 간다.
TEST(AttributeValue_HooksMayChangeOthers) {
    AbilityLogs logs;
    VitalScene scene;
    REQUIRE(scene.Ready());
    TestVitalsSet& set = scene.Set();
    set.hookData = &scene;
    set.baseHook = [](TestVitalsSet& self, const AttributeKey& attribute, float, float) {
        VitalScene& owner = *static_cast<VitalScene*>(self.hookData);
        if (self.Is(attribute, self.health)) {
            CHECK(self.currentChanges == 0);
            CHECK(self.AbilitySystem()->SetAttributeBase(owner.keys.mana, 5.0f));
            CHECK(self.mana.currentValue == 5.0f && self.currentChanges == 0);
            // 묶음을 붙이고 떼는 것은 안 된다.
            CHECK(self.AbilitySystem()->AddAttributeSet<TestPowerSet>().Error() == ErrorCode::Busy);
            CHECK(self.AbilitySystem()->RemoveAttributeSet(TypeIdOf<TestVitalsSet>()).Error() ==
                  ErrorCode::Busy);
        }
    };
    REQUIRE(scene.Owner().SetAttributeBase(scene.keys.health, 10.0f));
    CHECK(set.baseChanges == 2 && set.currentChanges == 2);
    CHECK(scene.Now(scene.keys.health) == 10.0f && scene.Now(scene.keys.mana) == 5.0f);
    CHECK(logs.Took(0));
}

// 자르는 hook이 다른 수치로 넘긴 몫은, 자른 값이 그대로여도 바로 알린다.
TEST(AttributeValue_ClampMayMoveTheExcess) {
    VitalScene scene;
    REQUIRE(scene.Ready());
    TestVitalsSet& set = scene.Set();
    set.hookData = &scene;
    set.clampBaseHook = [](const TestVitalsSet& self, const AttributeKey& attribute) {
        VitalScene& owner = *static_cast<VitalScene*>(self.hookData);
        if (self.Is(attribute, self.health)) {
            CHECK(self.AbilitySystem()->SetAttributeBase(owner.keys.mana, 80.0f));
            CHECK(self.AbilitySystem()->AddLooseTag(owner.Tag("Team")));
        }
    };
    uint32 attributeCalls = 0;
    uint32 tagCalls = 0;
    auto onMana = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.system, [&](const AttributeChange& change) noexcept {
            ++attributeCalls;
            CHECK(change.now == 80.0f);
        });
    auto onTeam = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.system, [&](const TagCountChange&) noexcept { ++tagCalls; });
    REQUIRE(onMana && onTeam);
    const auto mana = scene.Owner().WatchAttribute(scene.keys.mana, Move(onMana.Value()));
    const auto team =
        scene.Owner().WatchTag(scene.Tag("Team"), TagWatchKind::Count, Move(onTeam.Value()));
    REQUIRE(mana && team);
    // 체력은 이미 최대라 자른 값이 그대로다.
    REQUIRE(scene.Owner().SetAttributeBase(scene.keys.health, 150.0f));
    CHECK(scene.Now(scene.keys.health) == 100.0f && scene.Now(scene.keys.mana) == 80.0f);
    CHECK(attributeCalls == 1 && tagCalls == 1 && set.currentChanges == 1);
}

// 지금 값이 바뀐 hook에서 다른 수치를 바꿔도 그 알림까지 모두 간다.
TEST(AttributeValue_CurrentHookMayChangeOthers) {
    VitalScene scene;
    REQUIRE(scene.Ready());
    TestVitalsSet& set = scene.Set();
    set.hookData = &scene;
    set.currentHook = [](TestVitalsSet& self, const AttributeKey& attribute, float, float now) {
        VitalScene& owner = *static_cast<VitalScene*>(self.hookData);
        if (self.Is(attribute, self.health)) {
            CHECK(self.AbilitySystem()->SetAttributeBase(owner.keys.mana, now + 1.0f));
        }
    };
    REQUIRE(scene.Owner().SetAttributeBase(scene.keys.health, 10.0f));
    CHECK(scene.Now(scene.keys.mana) == 11.0f && set.currentChanges == 2);
}

// 끝없이 서로를 부르는 hook은 정한 깊이에서 멈춘다.
TEST(AttributeValue_HookDepthIsLimited) {
    AbilityLogs logs;
    VitalScene scene;
    REQUIRE(scene.Ready());
    TestVitalsSet& set = scene.Set();
    ErrorCode refused = ErrorCode::None;
    set.hookData = &refused;
    set.baseHook = [](TestVitalsSet& self, const AttributeKey& attribute, float, float now) {
        const auto changed = self.AbilitySystem()->SetAttributeBase(attribute, now + 1.0f);
        if (!changed) {
            *static_cast<ErrorCode*>(self.hookData) = changed.Error();
        }
    };
    CHECK(scene.Owner().SetAttributeBase(scene.keys.mana, 1.0f));
    constexpr uint32 Depth = detail::AttributeTable::MaxHookDepth;
    CHECK(refused == ErrorCode::CapacityExceeded && logs.Took(1, 0, "levels deep"));
    CHECK(set.baseChanges == Depth && scene.Now(scene.keys.mana) == static_cast<float>(Depth));
    CHECK(set.currentChanges == 1);
}

// 지금 값을 세는 가운데에는 바탕값을 바꿀 수 없다.
TEST(AttributeValue_BusyWhileSolving) {
    VitalScene scene;
    REQUIRE(scene.Ready());
    TestVitalsSet& set = scene.Set();
    ErrorCode refused = ErrorCode::None;
    set.hookData = &refused;
    set.clampHook = [](const TestVitalsSet& self, const AttributeKey& attribute) {
        const auto changed = self.AbilitySystem()->SetAttributeBase(attribute, 1.0f);
        *static_cast<ErrorCode*>(self.hookData) = changed ? ErrorCode::None : changed.Error();
    };
    CHECK(scene.Owner().SetAttributeBase(scene.keys.mana, 20.0f));
    CHECK(refused == ErrorCode::Busy && scene.Now(scene.keys.mana) == 20.0f);
}

// 세는 순서가 여러 컴포넌트에 걸치므로 다른 컴포넌트의 수치도 바꿀 수 없다. 다른 컴포넌트에 건
// 태그는 다 센 뒤에 알린다.
TEST(AttributeValue_OthersAreBusyWhileSolving) {
    struct Probe {
        VitalScene* scene = nullptr;
        ObjectHandle other;
        ErrorCode refused = ErrorCode::None;
        uint32 tagCalls = 0;
    };

    VitalScene scene;
    REQUIRE(scene.Ready());
    Probe probe{&scene, scene.MakeWith<TestVitalsSet>()};
    const AttributeKey mana = scene.keys.mana;
    auto function = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.system, [&](const TagCountChange&) noexcept {
            ++probe.tagCalls;
            CHECK(scene.Now(mana) == 20.0f);
            CHECK(scene.Abilities(probe.other).SetAttributeBase(mana, 3.0f));
        });
    REQUIRE(function);
    const auto watch =
        scene.Abilities(probe.other)
            .WatchTag(scene.Tag("Team"), TagWatchKind::Presence, Move(function.Value()));
    REQUIRE(watch);
    TestVitalsSet& set = scene.Set();
    set.hookData = &probe;
    set.clampHook = [](const TestVitalsSet& self, const AttributeKey& attribute) {
        Probe& seen = *static_cast<Probe*>(self.hookData);
        AbilitySystemComponent& other = seen.scene->Abilities(seen.other);
        const auto changed = other.SetAttributeBase(attribute, 1.0f);
        seen.refused = changed ? ErrorCode::None : changed.Error();
        CHECK(other.AddLooseTag(seen.scene->Tag("Team")) && seen.tagCalls == 0);
    };
    REQUIRE(scene.Owner().SetAttributeBase(mana, 20.0f));
    CHECK(probe.refused == ErrorCode::Busy && probe.tagCalls == 1);
    CHECK(scene.Now(mana) == 20.0f && scene.Current(probe.other, mana) == 3.0f);
}

// 할당이 실패하면 바탕값도 지금 값도 그대로다.
TEST(AttributeValue_SetSurvivesAllocationFailure) {
    VitalScene scene;
    REQUIRE(scene.Ready());
    constexpr uint64 MaxAttempts = 64;
    bool finished = false;
    uint32 failures = 0;
    float expected = 50.0f;
    for (uint64 attempt = 1; !finished && attempt < MaxAttempts; ++attempt) {
        const float next = expected - 1.0f;
        scene.memory.FailOnAttempt(attempt);
        const auto changed = scene.Owner().SetAttributeBase(scene.keys.mana, next);
        finished = scene.memory.Attempts() < attempt;
        scene.memory.DisableFailure();
        failures += changed ? 0u : 1u;
        expected = changed ? next : expected;
        CHECK(scene.Now(scene.keys.mana) == expected);
        CHECK(scene.Base(scene.component, scene.keys.mana) == expected);
        CHECK(scene.Set().mana.baseValue == expected);
    }

    CHECK(finished && failures > 0);
}

} // namespace attribute_value_tests_file

} // namespace rocks::test
