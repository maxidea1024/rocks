#include "AbilityRuleTestSupport.h"

#include <Abilities/EffectAssetTags.generated.h>
#include <Abilities/EffectAssetTags.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <AbilitiesTestFixtures/TestSecondEffectRule.generated.h>
#include <AbilitiesTestFixtures/TestSecondEffectRule.h>

// 게임이 만든 효과 규칙이다(Docs/Design/Abilities 5.1절): 부르는 때와 순서, 상태, 억제.
namespace rocks::test {
namespace {
namespace ability_game_rule_tests_file {

using abilities_fixture::TestSecondEffectRule;
using ability_test::EffectEvents;
using ability_test::RuleScene;
using ability_test::TestEffectRule;
using ability_test::TestRuleCall;
using ability_test::TestRuleProbe;
using ability_test::Took;
using Kind = AbilityEffectEventKind;

// --- 부르는 순서 ---

TEST(AbilityGameRule_HearsTheLifeOfAnEffect) {
    RuleScene scene;
    (void)scene.Observe();
    const ObjectHandle poison = scene.assets.Effect();
    (void)scene.Change(poison, "health", AttributeOp::Add, -1.0f);
    scene.MakeTimed(poison, 2.5f).period.value = 1.0f;
    (void)scene.Observe<TestEffectRule>(poison, scene.probe);
    const auto applied = scene.Apply(scene.SpecOf(poison, scene.source));
    const TestRuleProbe& probe = scene.probe;
    CHECK(
        Took(scene.probe, {TestRuleCall::CanApply, TestRuleCall::CreateState,
                           TestRuleCall::Attached, TestRuleCall::Applied, TestRuleCall::Executed}));
    // 붙기 전에는 효과도 상태도 없다.
    CHECK(probe.seen[0].effect.IsNull() && probe.seen[0].order == 0);
    for (uint32 index = 2; index < 5; ++index) {
        CHECK(probe.seen[index].effect == applied.effect && probe.seen[index].order == index - 1);
        CHECK(probe.seen[index].stacks == 1);
    }

    CHECK(probe.liveStates == 1 && scene.Health() == 99.0f);
    scene.Advance(1.25);
    CHECK(Took(scene.probe, {TestRuleCall::Executed}) && probe.seen[0].order == 4);
    scene.Advance(1.5);
    CHECK(Took(scene.probe, {TestRuleCall::Executed, TestRuleCall::Removed}));
    CHECK(probe.seen[1].removal == AbilityEffectRemoval::Expired && probe.seen[1].order == 6);
    CHECK(probe.liveStates == 0 && scene.Health() == 97.0f);
}

TEST(AbilityGameRule_InstantEffectHasNoState) {
    RuleScene scene;
    const ObjectHandle hit = scene.assets.Effect();
    (void)scene.Change(hit, "health", AttributeOp::Add, -10.0f);
    (void)scene.Observe<TestEffectRule>(hit, scene.probe);
    float health = 0.0f;
    scene.Hook(scene.probe, [&](TestRuleCall call, EffectRuleContext& context) noexcept {
        CHECK(context.Effect().IsNull());
        CHECK(context.SetInhibited(true).Error() == ErrorCode::Unsupported);
        if (call == TestRuleCall::Executed) {
            health = scene.Health();
        }
    });
    CHECK(scene.Apply(scene.SpecOf(hit, scene.source)).outcome == AbilityEffectOutcome::Executed);
    CHECK(
        Took(scene.probe, {TestRuleCall::CanApply, TestRuleCall::Executed, TestRuleCall::Applied}));
    CHECK(health == 90.0f && scene.probe.readInstant);
}

TEST(AbilityGameRule_CanRefuse) {
    TestRuleProbe second;
    RuleScene scene;
    (void)scene.Observe();
    (void)scene.Observe<TestSecondEffectRule>(scene.effect, second);
    second.allows = false;
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule);
    CHECK(Took(scene.probe, {TestRuleCall::CanApply}) && Took(second, {TestRuleCall::CanApply}));
    // 하나가 거절하면 뒤의 규칙은 묻지 않는다.
    scene.probe.allows = false;
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule);
    CHECK(Took(scene.probe, {TestRuleCall::CanApply}) && Took(second, {}));
    CHECK(events.Took({}) && scene.Count() == 0);
}

// 규칙은 효과의 태그와 변경을 주기 전에 붙고, 알림보다 먼저 안다.
TEST(AbilityGameRule_AttachesBeforeTheEffectWorks) {
    RuleScene scene;
    (void)scene.Observe();
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(scene.effect).tags, "Team");
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    scene.Hook(scene.probe, [&](TestRuleCall call, EffectRuleContext& context) noexcept {
        CHECK(events.count == 0);
        if (call == TestRuleCall::Attached) {
            CHECK(!scene.Works() && scene.TagCount("Team") == 0);
            CHECK(scene.Target().HasEffect(context.Effect()));
        } else if (call == TestRuleCall::Applied) {
            CHECK(scene.Works() && scene.TagCount("Team") == 1);
        }
    });
    (void)scene.Apply();
    CHECK(events.Took({Kind::Applied}));
    CHECK(Took(scene.probe, {TestRuleCall::CanApply, TestRuleCall::CreateState,
                             TestRuleCall::Attached, TestRuleCall::Applied}));
}

TEST(AbilityGameRule_StackingAsksAndTellsAgain) {
    RuleScene scene;
    (void)scene.Observe();
    AbilityEffect& data = scene.assets.Edit(scene.effect);
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 2;
    data.denyOverflow = true;
    const AbilityEffectSpec spec = scene.Spec();
    const auto applied = scene.Apply(spec);
    scene.probe.count = 0;
    (void)scene.Apply(spec);
    CHECK(Took(scene.probe, {TestRuleCall::CanApply, TestRuleCall::Applied}));
    // 물을 때는 이번에 더할 수이고, 끝난 뒤에는 쌓인 수다.
    CHECK(scene.probe.seen[0].stacks == 1 && scene.probe.seen[1].stacks == 2);
    CHECK(scene.probe.seen[1].effect == applied.effect && scene.probe.seen[1].order == 3);
    // 규칙이 받아도 한도가 거절할 수 있다.
    CHECK(scene.Apply(spec).refusal == AbilityEffectRefusal::StackOverflow);
    CHECK(Took(scene.probe, {TestRuleCall::CanApply}));
    scene.probe.allows = false;
    CHECK(scene.Apply(spec).refusal == AbilityEffectRefusal::Rule);
}

// --- 떨어진 까닭 ---

TEST(AbilityGameRule_KnowsWhyTheEffectEnded) {
    RuleScene scene;
    (void)scene.Observe();
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).removal.required,
                        "State.Stunned");
    AbilityEffect& data = scene.assets.Edit(scene.effect);
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 1;
    data.denyOverflow = true;
    data.clearOnOverflow = true;
    const AbilityEffectSpec spec = scene.Spec();
    const auto ended = [&](AbilityEffectRemoval reason) noexcept {
        const usize last = scene.probe.count - 1;
        const bool matched = scene.probe.seen[last].call == TestRuleCall::Removed &&
                             scene.probe.seen[last].removal == reason &&
                             scene.probe.liveStates == 0;
        scene.probe.count = 0;
        return matched;
    };
    REQUIRE(scene.Target().RemoveEffect(scene.Apply(spec).effect));
    CHECK(ended(AbilityEffectRemoval::Removed));
    (void)scene.Apply(spec);
    (void)scene.Apply(spec);
    CHECK(ended(AbilityEffectRemoval::Overflow));
    (void)scene.Apply(spec);
    scene.Tag("State.Stunned");
    CHECK(ended(AbilityEffectRemoval::TagConditions));
    scene.Untag("State.Stunned");
    (void)scene.Apply(spec);
    REQUIRE(scene.world.world->DestroyComponent(scene.target));
    scene.Advance(0.25);
    CHECK(ended(AbilityEffectRemoval::ComponentLeft));
}

// 규칙이 부를 때 효과의 태그와 변경은 이미 거두었고, 알림은 그 뒤다.
TEST(AbilityGameRule_RemovedComesBeforeTheEvent) {
    RuleScene scene;
    (void)scene.Observe();
    const auto applied = scene.Apply();
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    bool called = false;
    scene.Hook(scene.probe, [&](TestRuleCall call, EffectRuleContext& context) noexcept {
        called = true;
        CHECK(call == TestRuleCall::Removed && context.Effect() == applied.effect);
        CHECK(!scene.Works() && !scene.Target().HasEffect(applied.effect) && events.count == 0);
        CHECK(context.SetInhibited(false).Error() == ErrorCode::NotFound);
    });
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(called && events.Took({Kind::Removed}));
}

// --- 억제 ---

TEST(AbilityGameRule_CanStartInhibited) {
    TestRuleProbe second;
    RuleScene scene;
    (void)scene.Observe();
    (void)scene.Observe<TestSecondEffectRule>(scene.effect, second);
    // 뒤의 규칙이 좋다고 해도 억제된 채다.
    scene.probe.attaches = false;
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto applied = scene.Apply();
    CHECK(Took(second, {TestRuleCall::CanApply, TestRuleCall::CreateState, TestRuleCall::Attached,
                        TestRuleCall::Applied}));
    CHECK(events.Took({Kind::Applied}) && !scene.Works());
    REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, false));
    CHECK(events.Took({Kind::InhibitionChanged}) && scene.Works());
    CHECK(Took(second, {TestRuleCall::InhibitionChanged}) && !second.seen[0].inhibited);
}

TEST(AbilityGameRule_ReturnValueDecidesTheStart) {
    RuleScene scene;
    (void)scene.Observe();
    scene.Hook(scene.probe, [](TestRuleCall call, EffectRuleContext& context) noexcept {
        if (call == TestRuleCall::Attached) {
            CHECK(context.SetInhibited(true));
        }
    });
    (void)scene.Apply();
    CHECK(Took(scene.probe, {TestRuleCall::CanApply, TestRuleCall::CreateState,
                             TestRuleCall::Attached, TestRuleCall::Applied}));
    CHECK(scene.Works());
}

TEST(AbilityGameRule_InhibitsAndReleases) {
    RuleScene scene;
    (void)scene.Observe();
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).ongoing.ignored,
                        "State.Stunned");
    // 적용이 끝날 때 스스로 끈다.
    scene.Hook(scene.probe, [](TestRuleCall call, EffectRuleContext& context) noexcept {
        if (call == TestRuleCall::Applied) {
            CHECK(context.SetInhibited(true));
            CHECK(context.SetInhibited(true));
        }
    });
    const auto applied = scene.Apply();
    const uint64 serial = applied.effect.serial;
    CHECK(Took(scene.probe,
               {TestRuleCall::CanApply, TestRuleCall::CreateState, TestRuleCall::Attached,
                TestRuleCall::Applied, TestRuleCall::InhibitionChanged}));
    CHECK(scene.probe.seen[4].inhibited && !scene.Works());
    // 억제의 까닭은 둘이고, 하나라도 있으면 억제다.
    scene.Tag("State.Stunned");
    REQUIRE(scene.Effects().SetInhibited(serial, false));
    CHECK(Took(scene.probe, {}) && !scene.Works());
    scene.Untag("State.Stunned");
    CHECK(Took(scene.probe, {TestRuleCall::InhibitionChanged}));
    CHECK(!scene.probe.seen[0].inhibited && scene.Works());
    scene.Tag("State.Stunned");
    REQUIRE(scene.Effects().SetInhibited(serial, true));
    scene.Untag("State.Stunned");
    CHECK(Took(scene.probe, {TestRuleCall::InhibitionChanged}) && !scene.Works());
}

// 앞의 규칙이 되돌리면 뒤의 규칙은 마지막 것만 듣는다.
TEST(AbilityGameRule_OnlyTheLastChangeIsTold) {
    TestRuleProbe second;
    RuleScene scene;
    (void)scene.Observe();
    (void)scene.Observe<TestSecondEffectRule>(scene.effect, second);
    const auto applied = scene.Apply();
    scene.probe.count = 0;
    second.count = 0;
    scene.Hook(scene.probe, [&](TestRuleCall, EffectRuleContext& context) noexcept {
        if (scene.probe.seen[scene.probe.count - 1].inhibited) {
            CHECK(context.SetInhibited(false));
        }
    });
    REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, true));
    CHECK(Took(scene.probe, {TestRuleCall::InhibitionChanged, TestRuleCall::InhibitionChanged}));
    CHECK(scene.probe.seen[0].inhibited && !scene.probe.seen[1].inhibited);
    CHECK(Took(second, {TestRuleCall::InhibitionChanged}) && !second.seen[0].inhibited);
    CHECK(scene.Works());
}

// --- 규칙이 부르는 게임 코드 ---

TEST(AbilityGameRule_MayRemoveItsOwnEffect) {
    for (const TestRuleCall when :
         {TestRuleCall::Attached, TestRuleCall::Applied, TestRuleCall::Executed}) {
        TestRuleProbe second;
        RuleScene scene;
        const ObjectHandle poison = scene.assets.Effect();
        (void)scene.Change(poison, "health", AttributeOp::Add, -1.0f);
        scene.MakeInfinite(poison).period.value = 1.0f;
        (void)scene.Observe<TestEffectRule>(poison, scene.probe);
        (void)scene.Observe<TestSecondEffectRule>(poison, second);
        scene.Hook(scene.probe, [&](TestRuleCall call, EffectRuleContext& context) noexcept {
            if (call == when) {
                CHECK(context.Target().RemoveEffect(context.Effect()));
            }
        });
        EffectEvents events;
        const AbilityWatchHandle watch = scene.Record(scene.target, events);
        const auto applied = scene.Apply(scene.SpecOf(poison, scene.source));
        CHECK(!scene.Target().HasEffect(applied.effect) && scene.Count() == 0);
        CHECK(events.CountOf(Kind::Removed) == 1 && events.CountOf(Kind::Applied) == 0);
        // 뒤의 규칙도 끝을 한 번 듣는다. 그 뒤로는 아무것도 듣지 않는다.
        REQUIRE(second.count != 0);
        CHECK(second.liveStates == 0);
        usize removed = 0;
        for (usize index = 0; index < second.count; ++index) {
            removed += second.seen[index].call == TestRuleCall::Removed ? 1u : 0u;
        }

        CHECK(removed == 1);
        CHECK(scene.Health() == (when == TestRuleCall::Executed ? 99.0f : 100.0f));
        CHECK(second.count == (when == TestRuleCall::Attached  ? 3u
                               : when == TestRuleCall::Applied ? 4u
                                                               : 5u));
        scene.Advance(3.0);
        CHECK(scene.Health() == (when == TestRuleCall::Executed ? 99.0f : 100.0f));
    }
}

TEST(AbilityGameRule_MayApplyOtherEffects) {
    RuleScene scene;
    const ObjectHandle burn = scene.assets.Effect();
    (void)scene.Change(burn, "health", AttributeOp::Add, -5.0f);
    (void)scene.Observe();
    const AbilityEffectSpec next = scene.SpecOf(burn, scene.source);
    scene.Hook(scene.probe, [&](TestRuleCall call, EffectRuleContext& context) noexcept {
        if (call == TestRuleCall::Applied) {
            CHECK(context.Target().ApplyEffect(next));
        }
    });
    (void)scene.Apply();
    CHECK(scene.Health() == 95.0f && scene.Works() && scene.Count() == 1);
}

TEST(AbilityGameRule_ReadsTheApplication) {
    RuleScene scene;
    (void)scene.Observe();
    scene.assets.AddTag(scene.assets.AddRule<EffectAssetTags>(scene.effect).tags, "State.Rooted");
    REQUIRE(scene.Source().AddLooseTag(scene.world.Tag("Team")));
    AbilityEffectSpec spec = scene.Spec(3.0f);
    REQUIRE(spec.SetCallerValue(scene.world.Tag("State"), 7.0f));
    REQUIRE(spec.SetCallerValue(scene.assets.Text("Damage"), 9.0f));
    REQUIRE(spec.AddAssetTag(scene.world.Tag("State.Stunned")));
    scene.Hook(scene.probe, [&](TestRuleCall, EffectRuleContext& context) noexcept {
        CHECK(&context.Target() == &scene.Target() && context.Level() == 3.0f);
        CHECK(&context.Data() == &spec.Effect());
        CHECK(context.Context().sourceComponent == scene.source);
        CHECK(context.CallerValue(scene.world.Tag("State")).ValueOr(0.0f) == 7.0f);
        CHECK(context.CallerValue(scene.assets.Text("Damage")).ValueOr(0.0f) == 9.0f);
        CHECK(!context.CallerValue(scene.world.Tag("Team")).HasValue());
        // 원본의 태그, 효과의 태그, 이번에 더한 태그를 합친 것이다.
        for (const StringView tag :
             {StringView("Team"), StringView("State.Rooted"), StringView("State.Stunned")}) {
            CHECK(context.SourceTags().HasExact(scene.world.Tag(tag)));
        }

        CHECK(context.TargetTags().IsEmpty());
        for (uint32 draw = 0; draw < 16; ++draw) {
            const float random = context.RandomFloat();
            CHECK(random >= 0.0f && random < 1.0f);
        }
    });
    (void)scene.Apply(spec);
    CHECK(scene.probe.count == 4);
}

// --- 실행 객체와 상태 ---

TEST(AbilityGameRule_ReadsItsAssetValues) {
    RuleScene scene;
    TestEffectRule& rule = scene.Observe();
    scene.assets.AddTag(rule.tags, "Team");
    scene.assets.AddTag(rule.tags, "State");
    scene.assets.AddTag(rule.requirements.required, "State.Stunned");
    rule.amount.value = 2.5f;
    rule.attribute = scene.assets.Vital("mana");
    const auto built = scene.assets.Built(scene.effect);
    CHECK(built->Effect(AbilityTemplateSet::Root).rules.Size() == 1);
    CHECK(scene.probe.readTags == 2 && scene.probe.readRequirements);
    CHECK(scene.probe.readAmount == 2.5f && !scene.probe.readInstant);
    CHECK(scene.probe.readAttribute == scene.keys.mana);
}

TEST(AbilityGameRule_StateBelongsToOneEffect) {
    RuleScene scene;
    (void)scene.Observe();
    const AbilityEffectSpec spec = scene.Spec();
    const auto first = scene.Apply(spec);
    const auto second = scene.Apply(spec);
    REQUIRE(scene.Source().ApplyEffect(spec));
    CHECK(scene.probe.liveStates == 3);
    scene.probe.count = 0;
    REQUIRE(scene.Effects().SetInhibited(first.effect.serial, true));
    REQUIRE(scene.Effects().SetInhibited(first.effect.serial, false));
    REQUIRE(scene.Effects().SetInhibited(second.effect.serial, true));
    CHECK(scene.probe.count == 3);
    CHECK(scene.probe.seen[1].order == 4 && scene.probe.seen[2].order == 3);
    REQUIRE(scene.Target().RemoveEffect(first.effect));
    CHECK(scene.probe.liveStates == 2);

    // 상태가 없어도 된다.
    scene.probe.makesState = false;
    scene.probe.count = 0;
    REQUIRE(scene.Target().RemoveEffect(scene.Apply(spec).effect));
    CHECK(scene.probe.seen[scene.probe.count - 1].order == 0 && scene.probe.liveStates == 2);
}

TEST(AbilityGameRule_FailedStateStopsTheEffect) {
    TestRuleProbe second;
    RuleScene scene;
    (void)scene.Observe();
    (void)scene.Observe<TestSecondEffectRule>(scene.effect, second);
    second.stateError = ErrorCode::NotReady;
    const AbilityEffectSpec spec = scene.Spec();
    CHECK(scene.Target().ApplyEffect(spec).Error() == ErrorCode::NotReady);
    CHECK(scene.Count() == 0 && scene.probe.liveStates == 0 && !scene.Works());
    CHECK(Took(scene.probe, {TestRuleCall::CanApply, TestRuleCall::CreateState}));
}

// 에셋을 고쳐 다시 읽은 효과가 쌓이면 앞 사본의 규칙을 끝내고 새 사본의 규칙을 시작한다.
TEST(AbilityGameRule_ReloadedEffectRestartsItsRules) {
    TestRuleProbe later;
    RuleScene scene;
    TestEffectRule& rule = scene.Observe();
    scene.assets.Edit(scene.effect).stacking = EffectStacking::ByTarget;
    const auto applied = scene.Apply();
    scene.probe.count = 0;
    rule.probe = &later;
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).ongoing.ignored,
                        "State.Rooted");
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto again = scene.Apply();
    CHECK(again.effect == applied.effect && events.CountOf(Kind::Removed) == 0);
    CHECK(Took(scene.probe, {TestRuleCall::Removed}));
    CHECK(scene.probe.seen[0].removal == AbilityEffectRemoval::Reloaded);
    CHECK(scene.probe.seen[0].stacks == 1 && scene.probe.liveStates == 0);
    CHECK(Took(later, {TestRuleCall::CanApply, TestRuleCall::CreateState, TestRuleCall::Attached,
                       TestRuleCall::Applied}));
    CHECK(later.liveStates == 1 && later.seen[2].stacks == 2);
    // 새 조건이 듣는다.
    CHECK(scene.MaxHealth() == 200.0f);
    scene.Tag("State.Rooted");
    CHECK(scene.MaxHealth() == 100.0f);

    // 새 사본의 조건은 이미 맞지 않으면 바로 끈다. 새 규칙이 억제하면 억제된다.
    scene.Untag("State.Rooted");
    CHECK(scene.MaxHealth() == 200.0f);
    later.attaches = false;
    (void)scene.Apply();
    CHECK(scene.MaxHealth() == 100.0f && scene.Target().HasEffect(applied.effect));
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(later.liveStates == 0);
}

TEST(AbilityGameRule_CallsAreLimitedInDepth) {
    RuleScene scene;
    ability_test::AbilityLogs logs;
    (void)scene.Observe();
    const AbilityEffectSpec spec = scene.Spec();
    uint32 refused = 0;
    scene.Hook(scene.probe, [&](TestRuleCall call, EffectRuleContext& context) noexcept {
        if (call == TestRuleCall::Applied) {
            const auto applied = context.Target().ApplyEffect(spec);
            CHECK(applied);
            refused += applied && applied.Value().refusal == AbilityEffectRefusal::TooDeep;
        }
    });
    (void)scene.Apply(spec);
    CHECK(refused == 1 && logs.Took(1, 0, "effects apply each other more than"));
}

} // namespace ability_game_rule_tests_file
} // namespace
} // namespace rocks::test
