#include "../Private/AbilityWorldState.h"
#include "AbilityActiveTestSupport.h"

#include <Abilities/AbilityWorldSubsystem.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

// 붙은 효과의 기간과 주기다(Docs/Design/Abilities 4.4절).
namespace rocks::test {

namespace ability_effect_time_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::ActiveScene;
using ability_test::EffectEvents;
using Kind = AbilityEffectEventKind;

// 5초 동안 period마다 체력을 1 깎는 효과를 걸고 6초를 step씩 흘린 뒤의 체력이다.
float HealthAfterPoison(double step, uint32 steps, float period, bool executeOnApply) noexcept {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -1.0f);
    AbilityEffect& data = scene.MakeTimed(scene.effect, 5.0f);
    data.period.value = period;
    data.executeOnApply = executeOnApply;
    (void)scene.Apply();
    for (uint32 index = 0; index < steps; ++index) {
        scene.Advance(step);
    }

    CHECK(scene.Count() == 0);
    return scene.Health();
}

usize Scheduled(ActiveScene& scene) noexcept {
    return scene.world.world->GetSubsystem<AbilityWorldSubsystem>()->State()->schedule.Count();
}

} // namespace

TEST(AbilityEffectTime_ExpiresAtItsEnd) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 50.0f);
    (void)scene.MakeTimed(scene.effect, 2.0f);
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto applied = scene.Apply();
    REQUIRE(applied.outcome == AbilityEffectOutcome::Attached);
    CHECK(applied.effect.Component() == scene.target && scene.Target().HasEffect(applied.effect));
    CHECK(events.Took({Kind::Applied}));
    CHECK(scene.MaxHealth() == 150.0f);
    CHECK(scene.world.Base(scene.target, scene.keys.maxHealth) == 100.0f);
    CHECK(scene.Target().EffectRemaining(applied.effect).Value() == 2.0f);
    scene.Advance(1.5);
    CHECK(scene.MaxHealth() == 150.0f);
    CHECK(scene.Target().EffectRemaining(applied.effect).Value() == 0.5f);
    scene.Advance(0.5);
    CHECK(scene.MaxHealth() == 100.0f && !scene.Target().HasEffect(applied.effect));
    CHECK(events.Took({Kind::Removed}));
    CHECK(events.seen[0].removal == AbilityEffectRemoval::Expired);
    CHECK(events.seen[0].effect == applied.effect);
    CHECK(!scene.Target().EffectRemaining(applied.effect).HasValue());
    CHECK(!scene.Target().EffectStart(applied.effect).HasValue());
    CHECK(Scheduled(scene) == 0);
}

TEST(AbilityEffectTime_InfiniteNeverEnds) {
    ActiveScene scene;
    (void)scene.MakeInfinite(scene.effect);
    const auto applied = scene.Apply();
    scene.Advance(30.0);
    CHECK(scene.Target().HasEffect(applied.effect));
    CHECK(!scene.Target().EffectRemaining(applied.effect).HasValue());
    CHECK(scene.Target().EffectStart(applied.effect).HasValue());
    CHECK(Scheduled(scene) == 0);
    CHECK(scene.Target().SetEffectDuration(applied.effect, 1.0f).Error() == ErrorCode::Unsupported);
}

TEST(AbilityEffectTime_PeriodsDoNotDependOnTheFrames) {
    // 적용할 때 한 번과 1초부터 5초까지 다섯 번이다. 끝나는 때의 것도 든다.
    CHECK(HealthAfterPoison(6.0, 1, 1.0f, true) == 94.0f);
    CHECK(HealthAfterPoison(0.25, 24, 1.0f, true) == 94.0f);
    CHECK(HealthAfterPoison(0.016, 375, 1.0f, true) == 94.0f);
    CHECK(HealthAfterPoison(6.0, 1, 1.0f, false) == 95.0f);
    // float 0.1을 쉰 번 더하면 5초를 아주 조금 넘는다. 그래도 쉰 번이다.
    CHECK(HealthAfterPoison(6.0, 1, 0.1f, false) == 50.0f);
    CHECK(HealthAfterPoison(0.016, 375, 0.1f, false) == 50.0f);
    // 나눠떨어지지 않으면 끝날 때 더 실행하지 않는다.
    CHECK(HealthAfterPoison(6.0, 1, 2.0f, false) == 98.0f);
}

TEST(AbilityEffectTime_PeriodicEffectLeavesNoModifier) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -10.0f);
    AbilityEffect& data = scene.MakeInfinite(scene.effect);
    data.period.value = 1.0f;
    data.executeOnApply = false;
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto applied = scene.Apply();
    CHECK(scene.Health() == 100.0f);
    CHECK(events.Took({Kind::Applied}));
    scene.Advance(1.0);
    CHECK(scene.world.Base(scene.target, scene.keys.health) == 90.0f);
    CHECK(events.Took({Kind::Executed}));
    CHECK(events.seen[0].effect == applied.effect);
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(scene.Health() == 90.0f && Scheduled(scene) == 0);
}

// 두 컴포넌트의 일이 시각 순으로 섞인다. 한 번에 흘려도 나눠 흘려도 같다.
TEST(AbilityEffectTime_ComponentsRunInTimeOrder) {
    for (const uint32 steps : {1u, 12u}) {
        ActiveScene scene;
        AbilityEffect& slow = scene.MakeInfinite(scene.effect);
        slow.period.value = 1.0f;
        slow.executeOnApply = false;
        const ObjectHandle other = scene.assets.Effect();
        AbilityEffect& quick = scene.MakeInfinite(other);
        quick.period.value = 1.5f;
        quick.executeOnApply = false;
        EffectEvents events;
        const AbilityWatchHandle first = scene.Record(scene.target, events);
        const AbilityWatchHandle second = scene.Record(scene.source, events);
        (void)scene.Apply();
        REQUIRE(scene.Source().ApplyEffect(scene.SpecOf(other, scene.target)));
        events.count = 0;
        for (uint32 index = 0; index < steps; ++index) {
            scene.Advance(3.0 / steps);
        }

        // 대상은 1, 2, 3초, 원본은 1.5, 3초다. 3초에는 먼저 예정된 원본이 먼저다.
        const ObjectHandle expected[] = {scene.target, scene.source, scene.target, scene.source,
                                         scene.target};
        // 실행마다 효과를 쓴 쪽도 알림을 받는다.
        REQUIRE(events.count == 10);
        for (usize index = 0; index < 10; ++index) {
            CHECK(events.seen[index].kind ==
                  (index % 2 == 0 ? Kind::Executed : Kind::ExecutedOnTarget));
            CHECK(events.seen[index].target == expected[index / 2]);
        }
    }
}

TEST(AbilityEffectTime_LateFrameUsesTheTimeOfTheWork) {
    ActiveScene scene;
    (void)scene.MakeTimed(scene.effect, 1.0f);
    const ObjectHandle next = scene.assets.Effect();
    (void)scene.MakeTimed(next, 3.0f);
    const AbilityEffectSpec following = scene.SpecOf(next, scene.source);
    AbilityEffectApplied chained;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::Removed && chained.effect.IsNull()) {
                // 다른 컴포넌트에 건 것도 이 일의 시각에서 센다.
                CHECK(scene.Source().ApplyEffect(following).IsOk());
                chained = scene.Apply(following);
            }
        });
    const auto applied = scene.Apply();
    const double start = scene.Target().EffectStart(applied.effect).Value();
    scene.Advance(1.25);
    REQUIRE(!chained.effect.IsNull());
    CHECK(scene.Target().EffectStart(chained.effect).Value() == start + 1.0);
    CHECK(scene.Target().EffectRemaining(chained.effect).Value() == 2.75f);
    Array<AbilityEffectHandle> found(scene.world.system);
    REQUIRE(scene.Source().ActiveEffects(found));
    REQUIRE(found.Size() == 1);
    CHECK(scene.Source().EffectRemaining(found[0]).Value() == 2.75f);
    scene.Advance(2.75);
    CHECK(scene.Count() == 0);

    // 한 프레임이 두 효과의 끝을 모두 지나도 이어서 한다.
    chained = {};
    (void)scene.Apply();
    scene.Advance(5.0);
    CHECK(!chained.effect.IsNull() && scene.Count() == 0);
}

TEST(AbilityEffectTime_DurationCanBeChanged) {
    ActiveScene scene;
    (void)scene.MakeTimed(scene.effect, 4.0f);
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto applied = scene.Apply();
    AbilitySystemComponent& target = scene.Target();
    events.count = 0;
    scene.Advance(1.0);
    // 시작부터 센다.
    REQUIRE(target.SetEffectDuration(applied.effect, 6.0f));
    CHECK(target.EffectRemaining(applied.effect).Value() == 5.0f);
    CHECK(events.Took({Kind::TimeChanged}));
    REQUIRE(target.AddEffectDuration(applied.effect, -2.0f));
    CHECK(target.EffectRemaining(applied.effect).Value() == 3.0f);
    CHECK(events.Took({Kind::TimeChanged}));
    const float bad = platform::PlatformMath::QuietNaN<float>();
    CHECK(target.SetEffectDuration(applied.effect, bad).Error() == ErrorCode::InvalidArgument);
    CHECK(target.SetEffectDuration(applied.effect, 0.0f).Error() == ErrorCode::InvalidArgument);
    CHECK(target.AddEffectDuration(applied.effect, bad).Error() == ErrorCode::InvalidArgument);
    CHECK(target.EffectRemaining(applied.effect).Value() == 3.0f && events.count == 0);

    // 남은 것보다 많이 줄이면 다음 처리에서 끝난다.
    REQUIRE(target.AddEffectDuration(applied.effect, -100.0f));
    CHECK(target.HasEffect(applied.effect));
    CHECK(target.EffectRemaining(applied.effect).Value() == 0.0f);
    scene.Advance(1.0 / 64.0);
    CHECK(!target.HasEffect(applied.effect));
    CHECK(target.SetEffectDuration(applied.effect, 1.0f).Error() == ErrorCode::NotFound);
    CHECK(target.AddEffectDuration(applied.effect, 1.0f).Error() == ErrorCode::NotFound);
}

// 알림에서 기간을 고쳐도 값이 그대로면 더 알리지 않는다.
TEST(AbilityEffectTime_WatcherMayCapTheDuration) {
    ActiveScene scene;
    AbilityLogs logs;
    (void)scene.MakeTimed(scene.effect, 5.0f);
    uint32 changes = 0;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::TimeChanged) {
                ++changes;
                CHECK(scene.Target().SetEffectDuration(event.effect, 10.0f).IsOk());
            }
        });
    const auto applied = scene.Apply();
    REQUIRE(scene.Target().SetEffectDuration(applied.effect, 20.0f));
    CHECK(changes == 2 && logs.Took(0));
    CHECK(scene.Target().EffectRemaining(applied.effect).Value() == 10.0f);
}

TEST(AbilityEffectTime_WatcherThatNeverSettlesIsStopped) {
    ActiveScene scene;
    AbilityLogs logs;
    (void)scene.MakeTimed(scene.effect, 5.0f);
    uint32 refused = 0;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::TimeChanged) {
                const auto added = scene.Target().AddEffectDuration(event.effect, 1.0f);
                refused += !added && added.Error() == ErrorCode::CapacityExceeded ? 1u : 0u;
            }
        });
    const auto applied = scene.Apply();
    REQUIRE(scene.Target().AddEffectDuration(applied.effect, 1.0f));
    CHECK(refused == 1 && logs.Took(1, 0, "levels deep"));
    const float changes = static_cast<float>(detail::AbilityWorldState::MaxDepth);
    CHECK(scene.Target().EffectRemaining(applied.effect).Value() == 5.0f + changes);
    // 깊이는 되돌아왔다.
    REQUIRE(scene.Target().SetEffectLevel(applied.effect, 2.0f));
    CHECK(logs.Took(0));
}

// 기간이 끝날 때마다 바로 끝나게 고쳐도 시간은 앞으로 간다.
TEST(AbilityEffectTime_ShorteningAtTheEndMovesTheTime) {
    ActiveScene scene;
    AbilityEffect& data = scene.MakeTimed(scene.effect, 1.0f);
    data.stacking = EffectStacking::ByTarget;
    data.stackExpiration = EffectStackExpiration::Refresh;
    uint32 ended = 0;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::DurationEnded) {
                ++ended;
                CHECK(scene.Target().AddEffectDuration(event.effect, -100.0f).IsOk());
            }
        });
    const auto applied = scene.Apply();
    scene.Advance(1.0 + 1.0 / 64.0);
    // 1초부터 1ms마다다.
    CHECK(ended >= 15 && ended <= 17);
    CHECK(scene.Target().HasEffect(applied.effect));
}

// 같은 때 끝날 효과를 앞의 것의 알림이 지운다.
TEST(AbilityEffectTime_ExpiryMayRemoveTheNextOne) {
    ActiveScene scene;
    (void)scene.MakeTimed(scene.effect, 1.0f);
    const auto first = scene.Apply();
    const auto second = scene.Apply();
    EffectEvents events;
    const AbilityWatchHandle record = scene.Record(scene.target, events);
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::Removed && event.effect == first.effect) {
                CHECK(scene.Target().RemoveEffect(second.effect).IsOk());
            }
        });
    scene.Advance(2.0);
    CHECK(events.Took({Kind::Removed, Kind::Removed}));
    CHECK(events.seen[0].removal == AbilityEffectRemoval::Expired);
    CHECK(events.seen[1].removal == AbilityEffectRemoval::Removed);
    CHECK(scene.Count() == 0 && Scheduled(scene) == 0);
}

TEST(AbilityEffectTime_LastExecutionCanProlongTheEffect) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -1.0f);
    AbilityEffect& data = scene.MakeTimed(scene.effect, 5.0f);
    data.period.value = 0.1f;
    data.executeOnApply = false;
    AbilityEffectHandle effect;
    uint32 executions = 0;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::Executed && ++executions == 50) {
                CHECK(scene.Target().AddEffectDuration(effect, 1.0f));
            }
        });
    effect = scene.Apply().effect;
    scene.Advance(5.0);
    CHECK(executions == 50 && scene.Target().HasEffect(effect));
    CHECK(scene.Target().EffectRemaining(effect).Value() == 1.0f);
    // 5초의 실행을 다시 하지 않는다. 5.1초부터 6초까지 열 번이다.
    scene.Advance(2.0);
    CHECK(!scene.Target().HasEffect(effect) && executions == 60);
}

TEST(AbilityEffectTime_ExecutionThatRemovesItselfStops) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -1.0f);
    AbilityEffect& data = scene.MakeInfinite(scene.effect);
    data.period.value = 1.0f;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::Executed) {
                CHECK(scene.Target().RemoveEffect(event.effect));
            }
        });
    EffectEvents events;
    const AbilityWatchHandle record = scene.Record(scene.target, events);
    const auto applied = scene.Apply();
    // 처음 실행이 지웠으므로 Applied를 알리지 않는다.
    CHECK(applied.outcome == AbilityEffectOutcome::Attached);
    CHECK(!scene.Target().HasEffect(applied.effect));
    CHECK(events.CountOf(Kind::Removed) == 1 && events.CountOf(Kind::Applied) == 0);
    scene.Advance(3.0);
    CHECK(scene.Health() == 99.0f && Scheduled(scene) == 0);
}

// --- 억제 ---

TEST(AbilityEffectTime_InhibitedEffectTakesBackWhatItGave) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 50.0f);
    (void)scene.MakeTimed(scene.effect, 4.0f);
    const tags::TagId rooted = scene.world.Tag("State.Rooted");
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.AddGrantedTag(rooted));
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto applied = scene.Apply(spec);
    CHECK(scene.MaxHealth() == 150.0f && scene.Target().TagCount(rooted) == 1);
    events.count = 0;
    REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, true));
    REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, true));
    CHECK(events.Took({Kind::InhibitionChanged}));
    CHECK(scene.MaxHealth() == 100.0f && scene.Target().TagCount(rooted) == 0);
    CHECK(scene.Target().HasEffect(applied.effect));
    // 기간은 흐른다.
    scene.Advance(1.0);
    CHECK(scene.Target().EffectRemaining(applied.effect).Value() == 3.0f);
    REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, false));
    CHECK(events.Took({Kind::InhibitionChanged}));
    CHECK(scene.MaxHealth() == 150.0f && scene.Target().TagCount(rooted) == 1);
    REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, true));
    scene.Advance(3.0);
    CHECK(!scene.Target().HasEffect(applied.effect));
    CHECK(scene.MaxHealth() == 100.0f && scene.Target().TagCount(rooted) == 0);
    CHECK(scene.Effects().SetInhibited(applied.effect.serial, false).Error() ==
          ErrorCode::NotFound);
}

TEST(AbilityEffectTime_ReleasedPeriodFollowsItsPolicy) {
    struct Expected {
        EffectPeriodInhibition policy;
        // 풀린 바로 뒤, 2초, 2.25초의 체력이다.
        float released;
        float atTwo;
        float later;
    };
    // 0.5초에 억제하고 1.25초에 푼다. 1초의 실행은 없다.
    const Expected cases[] = {
        {EffectPeriodInhibition::Continue, 100.0f, 90.0f, 90.0f},
        {EffectPeriodInhibition::Restart, 100.0f, 100.0f, 90.0f},
        {EffectPeriodInhibition::ExecuteAndRestart, 90.0f, 90.0f, 80.0f},
    };
    for (const Expected& expected : cases) {
        ActiveScene scene;
        (void)scene.Change(scene.effect, "health", AttributeOp::Add, -10.0f);
        AbilityEffect& data = scene.MakeInfinite(scene.effect);
        data.period.value = 1.0f;
        data.executeOnApply = false;
        data.periodInhibition = expected.policy;
        const auto applied = scene.Apply();
        scene.Advance(0.5);
        REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, true));
        scene.Advance(0.75);
        CHECK(scene.Health() == 100.0f);
        REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, false));
        CHECK(scene.Health() == expected.released);
        scene.Advance(0.75);
        CHECK(scene.Health() == expected.atTwo);
        scene.Advance(0.25);
        CHECK(scene.Health() == expected.later);
    }
}

// 억제된 동안 쌓여 미룬 실행이 있어도 주기는 방침대로 다시 센다.
TEST(AbilityEffectTime_StackedWhileInhibitedFollowsThePolicy) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -10.0f);
    AbilityEffect& data = scene.MakeInfinite(scene.effect);
    data.period.value = 1.0f;
    data.periodInhibition = EffectPeriodInhibition::Restart;
    data.stacking = EffectStacking::ByTarget;
    const auto applied = scene.Apply();
    CHECK(scene.Health() == 90.0f);
    scene.Advance(0.5);
    REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, true));
    scene.Advance(0.25);
    (void)scene.Apply();
    CHECK(scene.Health() == 90.0f);
    scene.Advance(0.25);
    // 둘이 쌓인 크기로 미룬 실행을 한 번 한다.
    REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, false));
    CHECK(scene.Health() == 70.0f);
    // 쌓은 때부터가 아니라 풀린 때부터 1초다.
    scene.Advance(0.75);
    CHECK(scene.Health() == 70.0f);
    scene.Advance(0.25);
    CHECK(scene.Health() == 50.0f);
}

TEST(AbilityEffectTime_FailedReleaseStaysInhibited) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 50.0f);
    (void)scene.MakeInfinite(scene.effect);
    const tags::TagId rooted = scene.world.Tag("State.Rooted");
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.AddGrantedTag(rooted));
    const auto applied = scene.Apply(spec);
    REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, true));
    for (usize attempt = 1;; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto released = scene.Effects().SetInhibited(applied.effect.serial, false);
        scene.world.memory.DisableFailure();
        if (released) {
            break;
        }

        CHECK(released.Error() == ErrorCode::OutOfMemory);
        REQUIRE(scene.world.State(scene.target).Settle());
        CHECK(scene.MaxHealth() == 100.0f && scene.Target().TagCount(rooted) == 0);
    }

    REQUIRE(scene.world.State(scene.target).Settle());
    CHECK(scene.MaxHealth() == 150.0f && scene.Target().TagCount(rooted) == 1);
}

TEST(AbilityEffectTime_PauseStopsTheClock) {
    ActiveScene scene;
    (void)scene.MakeTimed(scene.effect, 1.0f);
    const auto applied = scene.Apply();
    scene.world.world->Clock().SetPaused(true);
    scene.Advance(5.0);
    CHECK(scene.Target().HasEffect(applied.effect));
    scene.world.world->Clock().SetPaused(false);
    scene.Advance(1.0);
    CHECK(!scene.Target().HasEffect(applied.effect));
}

} // namespace ability_effect_time_tests_file

} // namespace rocks::test
