#include "AbilityTestSupport.h"

#include <Core/Move.h>

// 수치의 바뀜을 알리는 시험이다(Docs/Design/Abilities 2.3절).
namespace rocks::test {

namespace attribute_watch_tests_file {

namespace {

using namespace ability_test;

// 받은 알림의 기록이다.
struct ChangeLog {
    static constexpr usize Capacity = 16;

    bool Took(const AttributeKey& attribute, float old, float now) noexcept {
        const bool matched = count == 1 && seen[0].attribute == attribute && seen[0].old == old &&
                             seen[0].now == now;
        count = 0;
        return matched;
    }

    AttributeChange seen[Capacity]{};
    usize count = 0;
};

// function을 key에 건다. 실패하면 Fatal이다.
template <class Function>
AbilityWatchHandle Watch(AbilityScene& scene, ObjectHandle component, const AttributeKey& key,
                         Function function) noexcept {
    auto made = AbilitySystemComponent::AttributeWatcher::TryCreate(scene.system, Move(function));
    if (!made) {
        platform::Fatal("Test watcher could not be made");
    }

    auto watch = scene.Abilities(component).WatchAttribute(key, Move(made.Value()));
    if (!watch) {
        platform::Fatal("Test watcher could not be added");
    }

    return Move(watch.Value());
}

AbilityWatchHandle Record(AbilityScene& scene, ObjectHandle component, const AttributeKey& key,
                          ChangeLog& log) noexcept {
    return Watch(scene, component, key, [&log](const AttributeChange& change) noexcept {
        if (log.count < ChangeLog::Capacity) {
            log.seen[log.count++] = change;
        }
    });
}

} // namespace

TEST(AttributeWatch_TellsTheChange) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const VitalKeys keys;
    const ObjectHandle component = scene.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    ChangeLog health;
    ChangeLog mana;
    AbilityWatchHandle watchHealth = Record(scene, component, keys.health, health);
    AbilityWatchHandle watchMana = Record(scene, component, keys.mana, mana);
    CHECK(watchHealth.IsValid() && health.count == 0);
    REQUIRE(abilities.SetAttributeBase(keys.health, 60.0f));
    CHECK(health.Took(keys.health, 100.0f, 60.0f) && mana.count == 0);
    REQUIRE(abilities.SetAttributeBase(keys.health, 60.0f));
    CHECK(health.count == 0);
    REQUIRE(abilities.SetAttributeBase(keys.mana, 1.0f));
    CHECK(mana.Took(keys.mana, 50.0f, 1.0f) && health.count == 0);

    // 놓은 뒤에는 부르지 않는다. 옮긴 handle은 그대로 듣는다.
    AbilityWatchHandle moved = Move(watchHealth);
    CHECK(!watchHealth.IsValid() && moved.IsValid());
    REQUIRE(abilities.SetAttributeBase(keys.health, 50.0f));
    CHECK(health.Took(keys.health, 60.0f, 50.0f));
    moved.Reset();
    CHECK(!moved.IsValid());
    REQUIRE(abilities.SetAttributeBase(keys.health, 40.0f));
    CHECK(health.count == 0);
}

TEST(AttributeWatch_Errors) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    AbilitySystemComponent& abilities = scene.Abilities(scene.Make());
    CHECK(abilities.WatchAttribute(VitalKeys{}.health, {}).Error() == ErrorCode::InvalidArgument);
    auto made = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.system, [](const AttributeChange&) noexcept {});
    REQUIRE(made);
    CHECK(abilities.WatchAttribute({}, Move(made.Value())).Error() == ErrorCode::InvalidArgument);
    CHECK(!AbilityWatchHandle{}.IsValid());
}

// 묶음이 없어도 걸 수 있다. 묶음이 붙고 떨어지는 것은 알리지 않는다.
TEST(AttributeWatch_WithoutTheSet) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const AttributeKey mana = VitalKeys{}.mana;
    const ObjectHandle component = scene.Make();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    ChangeLog log;
    const AbilityWatchHandle watch = Record(scene, component, mana, log);
    REQUIRE(abilities.AddAttributeSet<TestVitalsSet>());
    CHECK(log.count == 0);
    REQUIRE(abilities.SetAttributeBase(mana, 3.0f));
    CHECK(log.Took(mana, 50.0f, 3.0f));
    REQUIRE(abilities.RemoveAttributeSet(TypeIdOf<TestVitalsSet>()));
    REQUIRE(abilities.AddAttributeSet<TestVitalsSet>());
    CHECK(log.count == 0);
    REQUIRE(abilities.SetAttributeBase(mana, 4.0f));
    CHECK(log.Took(mana, 50.0f, 4.0f));
}

// 한 번에 바뀐 것은 다 센 뒤에 한 번씩 알린다. 원래 값으로 돌아왔으면 알리지 않는다.
TEST(AttributeWatch_ChangesTogether) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const VitalKeys keys;
    const ObjectHandle component = scene.MakeWith<TestVitalsSet>();
    detail::AttributeTable& table = scene.State(component).Attributes();
    ChangeLog health;
    bool sawMana = false;
    const AbilityWatchHandle first = Record(scene, component, keys.health, health);
    const AbilityWatchHandle second =
        Watch(scene, component, keys.health, [&](const AttributeChange&) noexcept {
            sawMana = scene.Current(component, keys.mana) == 60.0f;
        });
    auto healthNode = table.FindOrAdd(keys.health);
    auto manaNode = table.FindOrAdd(keys.mana);
    REQUIRE(healthNode && manaNode);
    const auto hurt = table.AddContribution(*healthNode.Value(), {.magnitude = -40.0f});
    const auto more = table.AddContribution(*healthNode.Value(), {.magnitude = 10.0f});
    const auto fill = table.AddContribution(*manaNode.Value(), {.magnitude = 10.0f});
    REQUIRE(hurt && more && fill);
    CHECK(health.count == 0);
    REQUIRE(table.Settle());
    CHECK(health.Took(keys.health, 100.0f, 70.0f) && sawMana);

    // 붙였다 바로 뗀 것은 바뀐 것이 아니다.
    const auto brief = table.AddContribution(*healthNode.Value(), {.magnitude = -5.0f});
    REQUIRE(brief);
    table.RemoveContribution(*healthNode.Value(), brief.Value());
    CHECK(table.Settle() && health.count == 0);
}

// 알림 안에서 바꾼 것은 지금 알림이 끝난 뒤에 알린다. 묶음의 hook이 감시자보다 먼저다.
TEST(AttributeWatch_ChangeInsideAWatcher) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const VitalKeys keys;
    const ObjectHandle component = scene.MakeWith<TestVitalsSet>();
    ChangeLog order;
    bool inside = false;
    const auto note = [&order](const AttributeChange& change) noexcept {
        if (order.count < ChangeLog::Capacity) {
            order.seen[order.count++] = change;
        }
    };
    const AbilityWatchHandle first =
        Watch(scene, component, keys.health, [&](const AttributeChange& change) noexcept {
            CHECK(!inside && scene.Attached<TestVitalsSet>(component).currentChanges > 0);
            inside = true;
            note(change);
            if (change.now > 10.0f) {
                CHECK(scene.Abilities(component).SetAttributeBase(keys.mana, change.now));
                CHECK(scene.Abilities(component).SetAttributeBase(keys.health, 10.0f));
                CHECK(scene.Current(component, keys.health) == 10.0f);
            }

            inside = false;
        });
    const AbilityWatchHandle second = Watch(scene, component, keys.health, note);
    const AbilityWatchHandle third = Watch(scene, component, keys.mana, note);
    REQUIRE(scene.Abilities(component).SetAttributeBase(keys.health, 90.0f));
    REQUIRE(order.count == 5);
    // 두 감시자가 첫 바뀜을 함께 받고, 그다음에 안에서 바꾼 마나와 체력이 온다.
    CHECK(order.seen[0].now == 90.0f && order.seen[1].now == 90.0f && order.seen[1].old == 100.0f);
    CHECK(order.seen[2].attribute == keys.mana && order.seen[2].now == 90.0f);
    CHECK(order.seen[3].old == 90.0f && order.seen[3].now == 10.0f && order.seen[4].now == 10.0f);
}

// 알리는 동안 등록을 풀거나 더한다. 이번에 더한 함수는 다음부터 듣는다.
TEST(AttributeWatch_ListChangesWhileNotifying) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const AttributeKey mana = VitalKeys{}.mana;
    const ObjectHandle component = scene.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    constexpr usize LateCount = 32;
    AbilityWatchHandle late[LateCount];
    AbilityWatchHandle self;
    AbilityWatchHandle next;
    uint32 selfCalls = 0;
    uint32 nextCalls = 0;
    uint32 lateCalls = 0;
    self = Watch(scene, component, mana, [&](const AttributeChange&) noexcept {
        ++selfCalls;
        self.Reset();
        next.Reset();
        // 목록이 자라며 옮겨져도 이 함수는 끝까지 돈다.
        for (AbilityWatchHandle& handle : late) {
            handle = Watch(scene, component, mana,
                           [&](const AttributeChange&) noexcept { ++lateCalls; });
        }

        ++selfCalls;
    });
    next = Watch(scene, component, mana, [&](const AttributeChange&) noexcept { ++nextCalls; });
    REQUIRE(abilities.SetAttributeBase(mana, 1.0f));
    CHECK(selfCalls == 2 && nextCalls == 0 && lateCalls == 0);
    REQUIRE(abilities.SetAttributeBase(mana, 2.0f));
    CHECK(selfCalls == 2 && nextCalls == 0 && lateCalls == LateCount);
}

// 끝없이 서로를 부르는 감시자는 알리고 멈춘다. 그 뒤에는 다시 듣는다.
TEST(AttributeWatch_EndlessChangesStop) {
    AbilityLogs logs;
    AbilityScene scene;
    REQUIRE(scene.Ready());
    const AttributeKey mana = VitalKeys{}.mana;
    const ObjectHandle component = scene.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    uint32 calls = 0;
    bool endless = true;
    const AbilityWatchHandle watch =
        Watch(scene, component, mana, [&](const AttributeChange& change) noexcept {
            ++calls;
            if (endless) {
                CHECK(abilities.SetAttributeBase(mana, change.now + 1.0f));
            }
        });
    REQUIRE(abilities.SetAttributeBase(mana, 0.0f));
    constexpr uint32 Limit = detail::AbilitySystemState::MaxNotifications;
    CHECK(calls == Limit && logs.Took(1, 0, "remaining notifications are dropped"));
    CHECK(scene.Current(component, mana) == static_cast<float>(Limit));
    endless = false;
    REQUIRE(abilities.SetAttributeBase(mana, 0.0f));
    CHECK(calls == Limit + 1 && logs.Took(0));
}

// 한도만큼만 바꾸고 멈추면 버린 것이 없으므로 알리지 않는다.
TEST(AttributeWatch_ExactLimitIsFine) {
    AbilityLogs logs;
    AbilityScene scene;
    REQUIRE(scene.Ready());
    constexpr uint32 Limit = detail::AbilitySystemState::MaxNotifications;
    const AttributeKey mana = VitalKeys{}.mana;
    const ObjectHandle component = scene.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    uint32 calls = 0;
    const AbilityWatchHandle watch =
        Watch(scene, component, mana, [&](const AttributeChange& change) noexcept {
            ++calls;
            if (calls < Limit) {
                CHECK(abilities.SetAttributeBase(mana, change.now + 1.0f));
            }
        });
    REQUIRE(abilities.SetAttributeBase(mana, 0.0f));
    CHECK(calls == Limit && logs.Took(0));
}

// 컴포넌트가 사라지면 등록도 끝난다. handle은 그보다 오래 살아도 된다.
TEST(AttributeWatch_EndsWithTheComponent) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    AbilityWatchHandle watch;
    AbilityWatchHandle destroyedInside;
    {
        const AttributeKey mana = VitalKeys{}.mana;
        const ObjectHandle component = scene.MakeWith<TestVitalsSet>();
        ChangeLog log;
        watch = Record(scene, component, mana, log);
        REQUIRE(scene.world->DestroyComponent(component));
        CHECK(scene.Frame() && !watch.IsValid());

        // 감시자가 자기 컴포넌트를 없애 달라고 해도 된다.
        const ObjectHandle other = scene.MakeWith<TestVitalsSet>();
        uint32 calls = 0;
        destroyedInside = Watch(scene, other, mana, [&](const AttributeChange&) noexcept {
            ++calls;
            CHECK(scene.world->DestroyComponent(other));
        });
        REQUIRE(scene.Abilities(other).SetAttributeBase(mana, 1.0f));
        CHECK(calls == 1 && scene.Frame() && !destroyedInside.IsValid());

        // World가 끝날 때까지 산 등록이다.
        const ObjectHandle last = scene.MakeWith<TestVitalsSet>();
        watch = Record(scene, last, mana, log);
        CHECK(watch.IsValid());
        scene.End();
    }

    CHECK(!watch.IsValid());
    watch.Reset();
}

TEST(AttributeWatch_AddSurvivesAllocationFailure) {
    AbilityScene scene;
    REQUIRE(scene.Ready());
    constexpr uint64 MaxAttempts = 16;
    const AttributeKey mana = VitalKeys{}.mana;
    const ObjectHandle component = scene.MakeWith<TestVitalsSet>();
    AbilitySystemComponent& abilities = scene.Abilities(component);
    uint32 calls = 0;
    AbilityWatchHandle watch;
    uint32 failures = 0;
    for (uint64 attempt = 1; !watch.IsValid() && attempt < MaxAttempts; ++attempt) {
        auto made = AbilitySystemComponent::AttributeWatcher::TryCreate(
            scene.system, [&](const AttributeChange&) noexcept { ++calls; });
        REQUIRE(made);
        scene.memory.FailOnAttempt(attempt);
        auto added = abilities.WatchAttribute(mana, Move(made.Value()));
        scene.memory.DisableFailure();
        if (added) {
            watch = Move(added.Value());
        } else {
            ++failures;
            CHECK(added.Error() == ErrorCode::OutOfMemory);
        }
    }

    // 실패한 등록은 남지 않는다.
    REQUIRE(abilities.SetAttributeBase(mana, 1.0f));
    CHECK(failures > 0 && watch.IsValid() && calls == 1);
}

} // namespace attribute_watch_tests_file

} // namespace rocks::test
