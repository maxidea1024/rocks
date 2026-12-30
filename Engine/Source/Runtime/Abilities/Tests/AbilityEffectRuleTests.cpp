#include "AbilityRuleTestSupport.h"

#include <Abilities/EffectAssetTags.generated.h>
#include <Abilities/EffectAssetTags.h>
#include <Abilities/EffectChance.generated.h>
#include <Abilities/EffectChance.h>
#include <Abilities/EffectCondition.generated.h>
#include <Abilities/EffectCustomCondition.generated.h>
#include <Abilities/EffectCustomCondition.h>
#include <Abilities/EffectGrantedTags.generated.h>
#include <Abilities/EffectGrantedTags.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <AbilitiesTestFixtures/TestEffectCondition.generated.h>
#include <AbilitiesTestFixtures/TestEffectCondition.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>

// 엔진이 주는 효과 규칙이다(Docs/Design/Abilities 5.2·5.3절): 태그, 태그 조건, 확률, 직접 짠 조건.
namespace rocks::test {
namespace {
namespace ability_effect_rule_tests_file {

using abilities_fixture::TestEffectCondition;
using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::EffectEvents;
using ability_test::EffectScene;
using ability_test::RuleScene;
using ability_test::TestRuleCall;
using ability_test::TestRuleProbe;
using ability_test::TestVitalsSet;
using Kind = AbilityEffectEventKind;

// --- 태그 ---

TEST(AbilityEffectRule_GrantedTagsLastAsLongAsTheEffect) {
    RuleScene scene;
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(scene.effect).tags,
                        "State.Stunned");
    const auto first = scene.Apply();
    CHECK(scene.TagCount("State.Stunned") == 1 && scene.TagCount("State") == 1);
    // 원본에게 주는 것이 아니다.
    CHECK(scene.Source().TagCount(scene.world.Tag("State.Stunned")) == 0);
    // 적용 값에 더한 태그도 함께 준다.
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.AddGrantedTag(scene.world.Tag("Team")));
    const auto second = scene.Apply(spec);
    CHECK(scene.TagCount("State.Stunned") == 2 && scene.TagCount("Team") == 1);
    REQUIRE(scene.Target().RemoveEffect(first.effect));
    CHECK(scene.TagCount("State.Stunned") == 1);
    REQUIRE(scene.Effects().SetInhibited(second.effect.serial, true));
    CHECK(scene.TagCount("State.Stunned") == 0 && scene.TagCount("Team") == 0);
    REQUIRE(scene.Effects().SetInhibited(second.effect.serial, false));
    CHECK(scene.TagCount("State.Stunned") == 1 && scene.TagCount("Team") == 1);
    REQUIRE(scene.Target().RemoveEffect(second.effect));
    CHECK(scene.TagCount("State") == 0 && scene.TagCount("Team") == 0);
}

TEST(AbilityEffectRule_StacksKeepOneGrantedTag) {
    RuleScene scene;
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(scene.effect).tags,
                        "State.Stunned");
    scene.assets.Edit(scene.effect).stacking = EffectStacking::ByTarget;
    const tags::TagId stunned = scene.world.Tag("State.Stunned");
    uint32 presence = 0;
    auto function = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.world.system, [&](const TagCountChange&) noexcept { ++presence; });
    REQUIRE(function);
    const auto watch =
        scene.Target().WatchTag(stunned, TagWatchKind::Presence, Move(function.Value()));
    REQUIRE(watch);
    (void)scene.Apply();
    (void)scene.Apply();
    const auto applied = scene.Apply();
    CHECK(scene.Target().EffectStackCount(applied.effect) == 3);
    CHECK(scene.Target().TagCount(stunned) == 1 && presence == 1);
    REQUIRE(scene.Target().RemoveEffect(applied.effect, 2));
    CHECK(scene.Target().TagCount(stunned) == 1 && presence == 1);
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(scene.Target().TagCount(stunned) == 0 && presence == 2);
}

TEST(AbilityEffectRule_GrantedTagsNeedADictionary) {
    AbilityScene world(WorldKind::Game, false);
    REQUIRE(world.Ready());
    AbilitySystemComponent& abilities = world.Abilities(world.MakeWith<TestVitalsSet>());
    EffectScene assets(&world.dictionary);
    const ObjectHandle effect = assets.Effect();
    assets.Edit(effect).durationPolicy = EffectDurationPolicy::Infinite;
    assets.AddTag(assets.AddRule<EffectGrantedTags>(effect).tags, "Team");
    const auto spec =
        abilities.MakeEffectSpec(assets.Built(effect), AbilityTemplateSet::Root, 1.0f);
    REQUIRE(spec);
    CHECK(abilities.ApplyEffect(spec.Value()).Error() == ErrorCode::Unsupported);
    Array<AbilityEffectHandle> found(world.system);
    REQUIRE(abilities.ActiveEffects(found));
    CHECK(found.IsEmpty());
    world.End();
}

// 효과 자신의 태그는 대상에게 가지 않고, 변경의 원본 조건에서 원본의 태그로 친다.
TEST(AbilityEffectRule_AssetTagsCountAsSourceTags) {
    RuleScene scene;
    const ObjectHandle effect = scene.assets.Effect();
    EffectModifier& change = scene.Change(effect, "health", AttributeOp::Add, -10.0f);
    scene.assets.AddTag(change.sourceTags.required, "Team");
    (void)scene.Apply(scene.SpecOf(effect, scene.source));
    CHECK(scene.Health() == 100.0f);
    scene.assets.AddTag(scene.assets.AddRule<EffectAssetTags>(effect).tags, "Team");
    (void)scene.Apply(scene.SpecOf(effect, scene.source));
    CHECK(scene.Health() == 90.0f);
    CHECK(scene.TagCount("Team") == 0);
    CHECK(scene.Source().TagCount(scene.world.Tag("Team")) == 0);
}

// --- 태그 조건 ---

TEST(AbilityEffectRule_ApplicationTagsDecideAtTheStart) {
    RuleScene scene;
    EffectTagConditions& conditions = scene.assets.AddRule<EffectTagConditions>(scene.effect);
    scene.assets.AddTag(conditions.application.required, "State.Stunned");
    scene.assets.AddTag(conditions.application.ignored, "State.Rooted");
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto refused = scene.Apply();
    CHECK(refused.outcome == AbilityEffectOutcome::Refused);
    CHECK(refused.refusal == AbilityEffectRefusal::Rule && refused.effect.IsNull());
    CHECK(events.Took({}) && scene.Count() == 0);

    scene.Tag("State.Stunned.Long");
    const auto applied = scene.Apply();
    CHECK(applied.outcome == AbilityEffectOutcome::Attached && scene.Works());
    // 붙은 뒤에는 보지 않는다.
    scene.Tag("State.Rooted");
    scene.Untag("State.Stunned.Long");
    CHECK(scene.Target().HasEffect(applied.effect) && scene.Works());
    scene.Tag("State.Stunned.Long");
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule);
    scene.Untag("State.Rooted");

    // 쌓을 때도 본다.
    scene.assets.Edit(scene.effect).stacking = EffectStacking::ByTarget;
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    const auto stacked = scene.Apply();
    (void)scene.Apply();
    CHECK(scene.Target().EffectStackCount(stacked.effect) == 2);
    scene.Untag("State.Stunned.Long");
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule);
    CHECK(scene.Target().EffectStackCount(stacked.effect) == 2);

    // 즉시 효과도 같다.
    const ObjectHandle hit = scene.assets.Effect();
    (void)scene.Change(hit, "health", AttributeOp::Add, -10.0f);
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(hit).application.required,
                        "Team");
    CHECK(scene.Apply(scene.SpecOf(hit, scene.source)).refusal == AbilityEffectRefusal::Rule);
    CHECK(scene.Health() == 100.0f);
    scene.Tag("Team");
    CHECK(scene.Apply(scene.SpecOf(hit, scene.source)).outcome == AbilityEffectOutcome::Executed);
    CHECK(scene.Health() == 90.0f);
}

TEST(AbilityEffectRule_OngoingTagsTurnTheEffectOnAndOff) {
    RuleScene scene;
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).ongoing.ignored,
                        "State.Rooted");
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(scene.effect).tags, "Team");
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto applied = scene.Apply();
    CHECK(events.Took({Kind::Applied}) && scene.Works() && scene.TagCount("Team") == 1);
    scene.Tag("State.Rooted");
    CHECK(events.Took({Kind::InhibitionChanged}));
    CHECK(!scene.Works() && scene.TagCount("Team") == 0);
    CHECK(scene.Target().HasEffect(applied.effect));
    // 이미 꺼져 있다.
    scene.Tag("State.Rooted");
    CHECK(events.Took({}));
    scene.Untag("State.Rooted");
    CHECK(events.Took({}) && !scene.Works());
    scene.Untag("State.Rooted");
    CHECK(events.Took({Kind::InhibitionChanged}));
    CHECK(scene.Works() && scene.TagCount("Team") == 1);
}

TEST(AbilityEffectRule_CanStartTurnedOff) {
    RuleScene scene;
    (void)scene.MakeTimed(scene.effect, 2.0f);
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).ongoing.required,
                        "Team");
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto applied = scene.Apply();
    CHECK(events.Took({Kind::Applied}) && applied.outcome == AbilityEffectOutcome::Attached);
    CHECK(!scene.Works());
    // 꺼져 있어도 기간은 흐른다.
    scene.Advance(1.5);
    scene.Tag("Team");
    CHECK(events.Took({Kind::InhibitionChanged}) && scene.Works());
    scene.Untag("Team");
    CHECK(events.Took({Kind::InhibitionChanged}) && !scene.Works());
    scene.Advance(1.0);
    CHECK(events.Took({Kind::Removed}));
    CHECK(events.seen[0].removal == AbilityEffectRemoval::Expired);
}

TEST(AbilityEffectRule_RemovalTagsEndTheEffect) {
    RuleScene scene;
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).removal.required,
                        "State.Stunned");
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    (void)scene.Apply();
    (void)scene.Apply();
    scene.Tag("State.Rooted");
    CHECK(events.Took({Kind::Applied, Kind::Applied}) && scene.Count() == 2);
    scene.Tag("State.Stunned");
    CHECK(events.Took({Kind::Removed, Kind::Removed}) && scene.Count() == 0);
    CHECK(events.seen[0].removal == AbilityEffectRemoval::TagConditions);
    CHECK(scene.MaxHealth() == 100.0f);
    // 이미 맞으면 받지 않는다.
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule);
    scene.Untag("State.Stunned");
    CHECK(scene.Apply().outcome == AbilityEffectOutcome::Attached);
}

// 다른 효과가 준 태그도 같다. 태그의 감시자가 부를 때는 이미 정리되어 있다.
TEST(AbilityEffectRule_ConditionsAreReviewedBeforeTheWatchers) {
    RuleScene scene;
    EffectTagConditions& off = scene.assets.AddRule<EffectTagConditions>(scene.effect);
    scene.assets.AddTag(off.ongoing.ignored, "State.Stunned");
    const ObjectHandle doomed = scene.assets.Effect();
    (void)scene.MakeInfinite(doomed);
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(doomed).tags, "Team");
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(doomed).removal.required,
                        "State.Stunned");
    const ObjectHandle stun = scene.assets.Effect();
    (void)scene.MakeInfinite(stun);
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(stun).tags, "State.Stunned");
    (void)scene.Apply();
    const auto dropped = scene.Apply(scene.SpecOf(doomed, scene.source));
    CHECK(scene.Works() && scene.TagCount("Team") == 1);

    uint32 calls = 0;
    auto function = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.world.system, [&](const TagCountChange&) noexcept {
            ++calls;
            CHECK(!scene.Works() && !scene.Target().HasEffect(dropped.effect));
            CHECK(scene.TagCount("Team") == 0);
        });
    REQUIRE(function);
    const auto watch = scene.Target().WatchTag(scene.world.Tag("State.Stunned"),
                                               TagWatchKind::Count, Move(function.Value()));
    REQUIRE(watch);
    (void)scene.Apply(scene.SpecOf(stun, scene.source));
    CHECK(calls == 1 && scene.Count() == 2);
}

// 지운 효과의 태그가 다른 효과를 끄고, 그 효과의 태그가 또 다른 효과를 끈다.
TEST(AbilityEffectRule_ConditionsFollowEachOther) {
    RuleScene scene;
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).ongoing.required,
                        "State.Rooted");
    const ObjectHandle middle = scene.assets.Effect();
    (void)scene.MakeInfinite(middle);
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(middle).ongoing.required, "Team");
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(middle).tags, "State.Rooted");
    const ObjectHandle first = scene.assets.Effect();
    (void)scene.MakeInfinite(first);
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(first).tags, "Team");
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(first).removal.required,
                        "State.Stunned");
    // 앞의 것이 뒤의 것에 달려 있어도 한 번에 끝난다.
    (void)scene.Apply();
    (void)scene.Apply(scene.SpecOf(middle, scene.source));
    CHECK(!scene.Works() && scene.TagCount("State.Rooted") == 0);
    (void)scene.Apply(scene.SpecOf(first, scene.source));
    CHECK(scene.Works() && scene.TagCount("State.Rooted") == 1);
    scene.Tag("State.Stunned");
    CHECK(!scene.Works() && scene.TagCount("Team") == 0 && scene.TagCount("State.Rooted") == 0);
    CHECK(scene.Count() == 2);
}

// 서로 끄고 켜는 두 효과다. 정한 횟수에서 끊고, 끊긴 효과는 꺼진 채 남는다.
TEST(AbilityEffectRule_StopsConditionsThatNeverSettle) {
    RuleScene scene;
    AbilityLogs logs;
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(scene.effect).tags, "Team");
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).ongoing.ignored,
                        "State.Rooted");
    const ObjectHandle answer = scene.assets.Effect();
    (void)scene.MakeInfinite(answer);
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(answer).tags, "State.Rooted");
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(answer).ongoing.required, "Team");
    const auto first = scene.Apply();
    CHECK(logs.Took(0) && scene.Works());
    const auto second = scene.Apply(scene.SpecOf(answer, scene.source));
    CHECK(logs.Took(1, 0, "its tag conditions changed more than 16 times in a row"));
    CHECK(scene.Target().HasEffect(first.effect) && scene.Target().HasEffect(second.effect));
    CHECK(!scene.Works() && scene.TagCount("Team") == 0 && scene.TagCount("State.Rooted") == 0);
    // 고리가 풀리면 다시 켜진다.
    REQUIRE(scene.Target().RemoveEffect(second.effect));
    scene.Tag("State.Stunned");
    CHECK(logs.Took(0) && scene.Works());
}

// 넘침 효과가 게이지를 지우는 태그를 준다. 넘치게 한 적용이 게이지를 되살리지 않는다.
TEST(AbilityEffectRule_OverflowMayEndTheGauge) {
    RuleScene scene;
    AbilityEffect& gauge = scene.assets.Edit(scene.effect);
    gauge.stacking = EffectStacking::ByTarget;
    gauge.stackLimit = 1;
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).removal.required,
                        "State.Stunned");
    const ObjectHandle freeze = scene.assets.Effect();
    (void)scene.MakeInfinite(freeze);
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(freeze).tags, "State.Stunned");
    scene.assets.Append<AbilityEffect>(scene.effect, gauge.overflowEffects, freeze);
    const AbilityEffectSpec spec = scene.Spec();
    const auto applied = scene.Apply(spec);
    CHECK(scene.Apply(spec).refusal == AbilityEffectRefusal::Rule);
    CHECK(!scene.Target().HasEffect(applied.effect) && scene.Count() == 1);
    CHECK(scene.TagCount("State.Stunned") == 1 && !scene.Works());
}

// --- 확률 ---

TEST(AbilityEffectRule_ChanceDecides) {
    RuleScene scene;
    LeveledValue& chance = scene.assets.AddRule<EffectChance>(scene.effect).chance;
    constexpr uint32 Tries = 200;
    const auto count = [&](float level) noexcept {
        const AbilityEffectSpec spec = scene.Spec(level);
        uint32 applied = 0;
        for (uint32 attempt = 0; attempt < Tries; ++attempt) {
            const auto result = scene.Apply(spec);
            applied += result.outcome == AbilityEffectOutcome::Attached ? 1u : 0u;
            CHECK((result.outcome == AbilityEffectOutcome::Attached ||
                   result.refusal == AbilityEffectRefusal::Rule));
            if (!result.effect.IsNull()) {
                CHECK(scene.Target().RemoveEffect(result.effect));
            }
        }

        return applied;
    };
    CHECK(count(1.0f) == Tries);
    chance.value = 0.0f;
    CHECK(count(1.0f) == 0);
    chance.value = -1.0f;
    CHECK(count(1.0f) == 0);
    chance.value = 0.5f;
    const uint32 half = count(1.0f);
    CHECK(half > Tries / 4 && half < Tries * 3 / 4);
    // 레벨을 따른다: 레벨 1에서 0, 레벨 3에서 1이다.
    const ObjectHandle table = scene.assets.Table("Chance", 0.0f, 1.0f);
    const ObjectHandle rule = scene.assets.Edit(scene.effect).rules.View()[0];
    chance.value = 1.0f;
    scene.assets.Link<EffectChance>(rule, chance.table, table);
    chance.row = scene.assets.Text("Chance");
    CHECK(count(1.0f) == 0 && count(3.0f) == Tries);
}

// World의 seed가 같으면 같은 순서로 나온다. 컴포넌트마다 흐름이 다르다.
TEST(AbilityEffectRule_ChanceRepeatsWithTheSeed) {
    const auto roll = [](bool onTarget) noexcept {
        RuleScene scene;
        scene.assets.AddRule<EffectChance>(scene.effect).chance.value = 0.5f;
        const AbilityEffectSpec spec = scene.Spec();
        uint64 pattern = 0;
        for (uint32 attempt = 0; attempt < 64; ++attempt) {
            const auto result =
                onTarget ? scene.Target().ApplyEffect(spec) : scene.Source().ApplyEffect(spec);
            const bool applied = result && result.Value().outcome == AbilityEffectOutcome::Attached;
            pattern = pattern << 1 | (applied ? 1u : 0u);
        }

        return pattern;
    };
    const uint64 first = roll(true);
    CHECK(first == roll(true));
    CHECK(first != roll(false));
}

// --- 직접 짠 조건 ---

TEST(AbilityEffectRule_EveryCustomConditionMustHold) {
    RuleScene scene;
    TestRuleProbe one;
    TestRuleProbe two;
    const ObjectHandle rule = scene.assets.Sub<EffectCustomCondition>(scene.effect);
    scene.assets.Append<AbilityEffect>(scene.effect, scene.assets.Edit(scene.effect).rules, rule);
    for (TestRuleProbe* const probe : {&one, &two}) {
        const ObjectHandle condition = scene.assets.Sub<TestEffectCondition>(rule);
        scene.assets.Get<TestEffectCondition>(condition).probe = probe;
        scene.assets.Append<EffectCustomCondition>(
            rule, scene.assets.Get<EffectCustomCondition>(rule).conditions, condition);
    }

    float level = 0.0f;
    scene.Hook(one, [&](TestRuleCall, EffectRuleContext& context) noexcept {
        level = context.Level();
        CHECK(&context.Target() == &scene.Target());
        CHECK(context.SetInhibited(true).Error() == ErrorCode::Unsupported);
    });
    CHECK(scene.Apply(2.0f).outcome == AbilityEffectOutcome::Attached);
    CHECK(level == 2.0f && one.count == 1 && two.count == 1);
    CHECK(one.seen[0].effect.IsNull());
    two.allows = false;
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule);
    CHECK(one.count == 2 && two.count == 2);
    // 하나가 아니라고 하면 뒤의 것은 묻지 않는다.
    one.allows = false;
    two.allows = true;
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule);
    CHECK(one.count == 3 && two.count == 2 && scene.Count() == 1);
}

// 태그 조건과 확률이 먼저다. 게임 코드는 그것을 지난 효과만 본다.
TEST(AbilityEffectRule_GameCodeIsAskedLast) {
    RuleScene scene;
    (void)scene.Observe();
    const ObjectHandle custom = scene.assets.Sub<EffectCustomCondition>(scene.effect);
    scene.assets.Append<AbilityEffect>(scene.effect, scene.assets.Edit(scene.effect).rules, custom);
    TestRuleProbe condition;
    const ObjectHandle made = scene.assets.Sub<TestEffectCondition>(custom);
    scene.assets.Get<TestEffectCondition>(made).probe = &condition;
    scene.assets.Append<EffectCustomCondition>(
        custom, scene.assets.Get<EffectCustomCondition>(custom).conditions, made);
    LeveledValue& chance = scene.assets.AddRule<EffectChance>(scene.effect).chance;
    scene.assets.AddTag(
        scene.assets.AddRule<EffectTagConditions>(scene.effect).application.required, "Team");
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule);
    scene.Tag("Team");
    chance.value = 0.0f;
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule);
    CHECK(condition.count == 0 && scene.probe.count == 0);
    chance.value = 1.0f;
    condition.allows = false;
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::Rule);
    CHECK(condition.count == 1 && scene.probe.count == 0);
    condition.allows = true;
    CHECK(scene.Apply().outcome == AbilityEffectOutcome::Attached && scene.probe.count != 0);
}

// --- 실패 ---

TEST(AbilityEffectRule_AllocationFailureChangesNothing) {
    RuleScene scene;
    (void)scene.Observe();
    scene.assets.AddTag(scene.assets.AddRule<EffectGrantedTags>(scene.effect).tags, "Team");
    scene.assets.AddTag(scene.assets.AddRule<EffectAssetTags>(scene.effect).tags, "State.Rooted");
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).ongoing.ignored,
                        "State.Stunned");
    const AbilityEffectSpec spec = scene.Spec();
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        scene.probe.count = 0;
        scene.world.memory.FailOnAttempt(attempt);
        const auto applied = scene.Target().ApplyEffect(spec);
        scene.world.memory.DisableFailure();
        finished = applied.IsOk();
        if (!finished) {
            CHECK(applied.Error() == ErrorCode::OutOfMemory);
            CHECK(scene.Count() == 0 && scene.probe.liveStates == 0);
            CHECK(scene.TagCount("Team") == 0 && scene.MaxHealth() == 100.0f);
        }
    }

    // 붙인 뒤에 다시 세는 일이 실패했으면 다음에 센다.
    REQUIRE(scene.world.State(scene.target).Settle());
    CHECK(scene.Works() && scene.TagCount("Team") == 1 && scene.probe.liveStates == 1);
}

// 붙을 때부터 억제된 효과다. 처음 풀 때 변경과 태그의 자리를 잡으므로 실패할 수 있다.
struct InhibitedScene : RuleScene {
    InhibitedScene() noexcept {
        assets.AddTag(assets.AddRule<EffectGrantedTags>(effect).tags, "Team");
        assets.AddTag(assets.AddRule<EffectTagConditions>(effect).ongoing.ignored, "State.Stunned");
        Tag("State.Stunned");
        serial = Apply().effect.serial;
    }

    bool IsInhibited() noexcept {
        return Effects().Find(serial)->IsInhibited();
    }

    uint64 serial = 0;
};

// 코드가 풀다가 실패하면 그 오류를 주고 억제된 채다.
TEST(AbilityEffectRule_FailedReleaseStaysInhibited) {
    InhibitedScene scene;
    REQUIRE(scene.Effects().SetInhibited(scene.serial, true));
    scene.Untag("State.Stunned");
    uint32 failures = 0;
    for (usize attempt = 1; scene.IsInhibited(); ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto released = scene.Effects().SetInhibited(scene.serial, false);
        scene.world.memory.DisableFailure();
        CHECK(released.IsOk() != scene.IsInhibited());
        if (!released) {
            ++failures;
            CHECK(released.Error() == ErrorCode::OutOfMemory && scene.TagCount("Team") == 0);
            REQUIRE(scene.world.State(scene.target).Settle());
            CHECK(!scene.Works());
        }
    }

    CHECK(failures != 0);
    REQUIRE(scene.world.State(scene.target).Settle());
    CHECK(scene.Works() && scene.TagCount("Team") == 1);
}

// 태그 조건이 풀다가 실패하면 알리고, 태그가 다음에 바뀔 때 다시 한다.
TEST(AbilityEffectRule_FailedReleaseIsTriedAgain) {
    uint32 failures = 0;
    bool reached = true;
    for (usize attempt = 1; reached; ++attempt) {
        InhibitedScene scene;
        AbilityLogs logs;
        CHECK(scene.IsInhibited());
        scene.world.memory.FailOnAttempt(attempt);
        const auto removed = scene.Target().RemoveLooseTag(scene.world.Tag("State.Stunned"));
        reached = scene.world.memory.Attempts() >= attempt;
        scene.world.memory.DisableFailure();
        REQUIRE(removed);
        if (scene.IsInhibited()) {
            ++failures;
            CHECK(logs.Took(1, 0, "stays inhibited"));
            scene.Tag("State.Rooted");
        }

        REQUIRE(scene.world.State(scene.target).Settle());
        CHECK(!scene.IsInhibited() && scene.Works() && scene.TagCount("Team") == 1);
    }

    CHECK(failures != 0);
}

} // namespace ability_effect_rule_tests_file
} // namespace
} // namespace rocks::test
