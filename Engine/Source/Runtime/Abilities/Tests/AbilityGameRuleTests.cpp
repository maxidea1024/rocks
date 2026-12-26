#include "AbilityRuleTestSupport.h"

#include <Abilities/EffectAssetTags.generated.h>
#include <Abilities/EffectAssetTags.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <AbilitiesTestFixtures/TestSecondEffectRule.generated.h>
#include <AbilitiesTestFixtures/TestSecondEffectRule.h>
#include <Base/InitializerList.h>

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
    CHECK(Took(scene.probe,
               {TestRuleCall::CanApply, TestRuleCall::CreateState, TestRuleCall::Attached,
                TestRuleCall::InhibitionChanged, TestRuleCall::Applied, TestRuleCall::Executed}));
    // 붙기 전에는 효과도 상태도 없다.
    CHECK(probe.seen[0].effect.IsNull() && probe.seen[0].order == 0);
    CHECK(!probe.seen[3].inhibited);
    for (uint32 index = 2; index < 6; ++index) {
        CHECK(probe.seen[index].effect == applied.effect && probe.seen[index].order == index - 1);
        CHECK(probe.seen[index].stacks == 1);
    }

    CHECK(probe.liveStates == 1 && scene.Health() == 99.0f);
    scene.Advance(1.25);
    CHECK(Took(scene.probe, {TestRuleCall::Executed}) && probe.seen[0].order == 5);
    scene.Advance(1.5);
    CHECK(Took(scene.probe, {TestRuleCall::Executed, TestRuleCall::Removed}));
    CHECK(probe.seen[1].removal == AbilityEffectRemoval::Expired && probe.seen[1].order == 7);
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
        const bool works = call == TestRuleCall::InhibitionChanged || call == TestRuleCall::Applied;
        CHECK(scene.Works() == works && scene.TagCount("Team") == (works ? 1u : 0u));
        CHECK(context.IsInhibited() == (call == TestRuleCall::Attached));
        if (call == TestRuleCall::Attached) {
            CHECK(scene.Target().HasEffect(context.Effect()));
        }
    });
    (void)scene.Apply();
    // 처음 풀리는 것은 알림이 따로 없다.
    CHECK(events.Took({Kind::Applied}));
    CHECK(Took(scene.probe,
               {TestRuleCall::CanApply, TestRuleCall::CreateState, TestRuleCall::Attached,
                TestRuleCall::InhibitionChanged, TestRuleCall::Applied}));
    // 장면이 끝날 때도 부르는데 그때는 events가 없다.
    scene.probe.hook.Reset();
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
    CHECK(scene.probe.seen[1].effect == applied.effect && scene.probe.seen[1].order == 4);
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
        CHECK(!context.IsInhibited());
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
    CHECK(events.Took({Kind::Applied}) && events.seen[0].inhibited && !scene.Works());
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
    CHECK(Took(scene.probe,
               {TestRuleCall::CanApply, TestRuleCall::CreateState, TestRuleCall::Attached,
                TestRuleCall::InhibitionChanged, TestRuleCall::Applied}));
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
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto applied = scene.Apply();
    const uint64 serial = applied.effect.serial;
    CHECK(Took(scene.probe, {TestRuleCall::CanApply, TestRuleCall::CreateState,
                             TestRuleCall::Attached, TestRuleCall::InhibitionChanged,
                             TestRuleCall::Applied, TestRuleCall::InhibitionChanged}));
    CHECK(!scene.probe.seen[3].inhibited && scene.probe.seen[5].inhibited && !scene.Works());
    // Applied가 끝에 정해진 억제를 말한다.
    CHECK(events.Took({Kind::Applied}) && events.seen[0].inhibited);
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

// 앞의 규칙이 되돌리면 뒤의 규칙과 감시자에게는 바뀐 것이 없다.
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
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, true));
    CHECK(Took(scene.probe, {TestRuleCall::InhibitionChanged, TestRuleCall::InhibitionChanged}));
    CHECK(scene.probe.seen[0].inhibited && !scene.probe.seen[1].inhibited);
    CHECK(Took(second, {}) && events.Took({}));
    CHECK(scene.Works());
}

// --- 규칙이 부르는 게임 코드 ---

TEST(AbilityGameRule_MayRemoveItsOwnEffect) {
    for (const TestRuleCall when : {TestRuleCall::Attached, TestRuleCall::InhibitionChanged,
                                    TestRuleCall::Applied, TestRuleCall::Executed}) {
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
        // 뒤의 규칙도 붙었으면 끝을 한 번 듣는다. 그 뒤로는 아무것도 듣지 않는다.
        REQUIRE(second.count != 0);
        CHECK(second.liveStates == 0);
        usize removed = 0;
        for (usize index = 0; index < second.count; ++index) {
            removed += second.seen[index].call == TestRuleCall::Removed ? 1u : 0u;
        }

        CHECK(removed == (when == TestRuleCall::Attached ? 0u : 1u));
        CHECK(scene.Health() == (when == TestRuleCall::Executed ? 99.0f : 100.0f));
        CHECK(second.count == (when == TestRuleCall::Attached            ? 2u
                               : when == TestRuleCall::InhibitionChanged ? 4u
                               : when == TestRuleCall::Applied           ? 5u
                                                                         : 6u));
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
    CHECK(scene.probe.count == 5);
    // 장면이 끝날 때도 부르는데 그때는 spec이 없다.
    scene.probe.hook.Reset();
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
    CHECK(scene.probe.seen[1].order == 5 && scene.probe.seen[2].order == 4);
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

// 에셋을 고쳐 다시 읽은 효과가 쌓여도 붙을 때의 규칙이 끝까지 듣는다. 새 사본에는 받을지만 묻는다.
TEST(AbilityGameRule_ReloadedEffectKeepsItsRules) {
    TestRuleProbe later;
    RuleScene scene;
    TestEffectRule& rule = scene.Observe();
    scene.assets.Edit(scene.effect).stacking = EffectStacking::ByTarget;
    const auto applied = scene.Apply();
    scene.probe.count = 0;
    rule.probe = &later;
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).ongoing.ignored,
                        "State.Rooted");
    // 새 조건은 쌓을 때 이미 맞지 않아도 듣는다.
    scene.Tag("State.Rooted");
    CHECK(scene.Works());
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto again = scene.Apply();
    CHECK(again.effect == applied.effect && scene.MaxHealth() == 100.0f);
    CHECK(events.CountOf(Kind::Removed) == 0 && events.CountOf(Kind::InhibitionChanged) == 1);
    CHECK(Took(later, {TestRuleCall::CanApply}) && later.liveStates == 0);
    CHECK(Took(scene.probe, {TestRuleCall::InhibitionChanged, TestRuleCall::Applied}));
    CHECK(scene.probe.seen[1].stacks == 2 && scene.probe.liveStates == 1);
    scene.Untag("State.Rooted");
    CHECK(Took(scene.probe, {TestRuleCall::InhibitionChanged}) && scene.MaxHealth() == 200.0f);
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(Took(scene.probe, {TestRuleCall::Removed}) && Took(later, {}));
}

// 같은 에셋을 다른 효과의 넘침으로 받아도 쌓인다. 그때는 사본의 묶음이 다르다.
TEST(AbilityGameRule_SharesItsStateAcrossTemplates) {
    RuleScene scene;
    (void)scene.Observe();
    scene.assets.Edit(scene.effect).stacking = EffectStacking::ByTarget;
    const ObjectHandle gauge = scene.assets.Effect();
    AbilityEffect& data = scene.MakeInfinite(gauge);
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 1;
    scene.assets.Append<AbilityEffect>(gauge, data.overflowEffects, scene.effect);
    const auto applied = scene.Apply();
    (void)scene.Apply(scene.SpecOf(gauge, scene.source));
    scene.probe.count = 0;
    (void)scene.Apply(scene.SpecOf(gauge, scene.source));
    CHECK(scene.Target().EffectStackCount(applied.effect) == 2 && scene.Count() == 2);
    CHECK(Took(scene.probe, {TestRuleCall::CanApply, TestRuleCall::Applied}));
    CHECK(scene.probe.seen[1].order == 4 && scene.probe.liveStates == 1);
}

// --- 규칙이 바꾸는 태그 ---

TEST(AbilityGameRule_MayChangeTheTargetTags) {
    RuleScene scene;
    (void)scene.Observe();
    EffectTagConditions& conditions = scene.assets.AddRule<EffectTagConditions>(scene.effect);
    scene.assets.AddTag(conditions.removal.required, "State.Stunned");
    scene.assets.AddTag(conditions.ongoing.ignored, "State.Rooted");
    // 묻는 가운데 지우는 조건이 맞으면 받지 않는다.
    scene.Hook(scene.probe, [&](TestRuleCall call, EffectRuleContext&) noexcept {
        if (call == TestRuleCall::CanApply) {
            scene.Tag("State.Stunned");
        }
    });
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule);
    CHECK(Took(scene.probe, {TestRuleCall::CanApply}) && scene.Count() == 0);
    scene.Untag("State.Stunned");

    // 붙는 가운데 켜 둘 조건이 깨지면 억제된 채 시작한다.
    scene.Hook(scene.probe, [&](TestRuleCall call, EffectRuleContext&) noexcept {
        if (call == TestRuleCall::Attached) {
            scene.Tag("State.Rooted");
        }
    });
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    (void)scene.Apply();
    CHECK(Took(scene.probe, {TestRuleCall::CanApply, TestRuleCall::CreateState,
                             TestRuleCall::Attached, TestRuleCall::Applied}));
    CHECK(events.Took({Kind::Applied}) && events.seen[0].inhibited && !scene.Works());
    scene.Untag("State.Rooted");
    CHECK(events.Took({Kind::InhibitionChanged}) && scene.Works());
}

// 지운 효과의 규칙이 같은 효과를 다시 부르는 고리다. 한도에서 끊고 한 번 알린다.
TEST(AbilityGameRule_StopsReplacingItselfForever) {
    RuleScene scene;
    ability_test::AbilityLogs logs;
    (void)scene.Observe();
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(scene.effect).tags, "State.Rooted");
    EffectTagConditions& conditions = scene.assets.AddRule<EffectTagConditions>(scene.effect);
    scene.assets.AddTag(conditions.removal.required, "State.Rooted");
    scene.assets.AddTag(conditions.removal.required, "State.Stunned");
    scene.Tag("State.Stunned");
    const AbilityEffectSpec spec = scene.Spec();
    scene.Hook(scene.probe, [&](TestRuleCall call, EffectRuleContext& context) noexcept {
        if (call == TestRuleCall::Removed) {
            CHECK(context.Target().ApplyEffect(spec));
        }
    });
    (void)scene.Apply(spec);
    CHECK(logs.Took(1, 0, "removed and applied each other more than"));
    CHECK(scene.Count() == 1 && scene.probe.liveStates == 1);
    scene.probe.hook.Reset();
}

// --- 규칙과 주기 ---

TEST(AbilityGameRule_ExecutesWhenItLetsTheEffectGo) {
    RuleScene scene;
    const ObjectHandle poison = scene.assets.Effect();
    (void)scene.Change(poison, "health", AttributeOp::Add, -1.0f);
    scene.MakeInfinite(poison).period.value = 1.0f;
    (void)scene.Observe<TestEffectRule>(poison, scene.probe);
    scene.probe.attaches = false;
    const auto applied = scene.Apply(scene.SpecOf(poison, scene.source));
    CHECK(Took(scene.probe, {TestRuleCall::CanApply, TestRuleCall::CreateState,
                             TestRuleCall::Attached, TestRuleCall::Applied}));
    CHECK(scene.Health() == 100.0f);
    scene.Advance(1.25);
    CHECK(Took(scene.probe, {}) && scene.Health() == 100.0f);
    REQUIRE(scene.Effects().SetInhibited(applied.effect.serial, false));
    CHECK(Took(scene.probe, {TestRuleCall::InhibitionChanged, TestRuleCall::Executed}));
    CHECK(scene.Health() == 99.0f);
    // 박자는 붙은 때부터 그대로다.
    scene.Advance(1.0);
    CHECK(Took(scene.probe, {TestRuleCall::Executed}) && scene.Health() == 98.0f);
}

// 붙는 가운데 쌓은 것의 실행은 붙이기의 실행 하나로 합친다.
TEST(AbilityGameRule_StackingWhileAttachingExecutesOnce) {
    RuleScene scene;
    const ObjectHandle poison = scene.assets.Effect();
    (void)scene.Change(poison, "health", AttributeOp::Add, -1.0f);
    AbilityEffect& data = scene.MakeInfinite(poison);
    data.period.value = 1.0f;
    data.stacking = EffectStacking::ByTarget;
    (void)scene.Observe<TestEffectRule>(poison, scene.probe);
    const AbilityEffectSpec spec = scene.SpecOf(poison, scene.source);
    scene.Hook(scene.probe, [&](TestRuleCall call, EffectRuleContext& context) noexcept {
        if (call == TestRuleCall::Attached) {
            CHECK(context.Target().ApplyEffect(spec));
        }
    });
    const auto applied = scene.Apply(spec);
    CHECK(scene.Target().EffectStackCount(applied.effect) == 2 && scene.Health() == 98.0f);
    CHECK(Took(scene.probe,
               {TestRuleCall::CanApply, TestRuleCall::CreateState, TestRuleCall::Attached,
                TestRuleCall::CanApply, TestRuleCall::Applied, TestRuleCall::InhibitionChanged,
                TestRuleCall::Applied, TestRuleCall::Executed}));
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
