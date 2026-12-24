#include "AbilityRuleTestSupport.h"

#include <Abilities/EffectAssetTags.generated.h>
#include <Abilities/EffectAssetTags.h>
#include <Abilities/EffectImmunity.generated.h>
#include <Abilities/EffectImmunity.h>
#include <Abilities/EffectRemoveOther.generated.h>
#include <Abilities/EffectRemoveOther.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>

// 효과가 다른 효과를 막고 지우는 시험이다(Docs/Design/Abilities 5.2절). 고르는 조건은
// AbilityEffectQueryTests가 본다.
namespace rocks::test {
namespace {
namespace ability_effect_interaction_tests_file {

using ability_test::AbilityLogs;
using ability_test::EffectEvents;
using ability_test::RuleScene;
using ability_test::TestEffectRule;
using ability_test::TestRuleCall;
using ability_test::TestRuleProbe;
using ability_test::Took;
using Kind = AbilityEffectEventKind;

// effect가 태그 Team인 효과를 막거나 지운다.
struct InteractionScene : RuleScene {
    // 끝없이 붙는 효과다. own은 효과 자신의 태그다. 빈 이름이면 없다.
    ObjectHandle Lasting(StringView own = {}) noexcept {
        const ObjectHandle data = assets.Effect();
        (void)MakeInfinite(data);
        Own(data, own);
        return data;
    }

    // 체력을 10 깎는 즉시 효과다.
    ObjectHandle Hit(StringView own = {}) noexcept {
        const ObjectHandle data = assets.Effect();
        (void)Change(data, "health", AttributeOp::Add, -10.0f);
        Own(data, own);
        return data;
    }

    AbilityEffectApplied ApplyFrom(ObjectHandle data) noexcept {
        return Apply(SpecOf(data, source));
    }

    // data의 규칙 Rule이 자신의 태그가 tag인 효과를 고르게 한다.
    template <class Rule>
    Rule& Selecting(ObjectHandle data, StringView tag) noexcept {
        Rule& rule = assets.AddRule<Rule>(data);
        assets.AddTag(assets.AddQuery(rule.queries).assetTags.required, tag);
        return rule;
    }

private:
    void Own(ObjectHandle data, StringView tag) noexcept {
        if (!tag.IsEmpty()) {
            assets.AddTag(assets.AddRule<EffectAssetTags>(data).tags, tag);
        }
    }
};

// --- 면역 ---

TEST(AbilityImmunity_BlocksWhatAnyQuerySelects) {
    InteractionScene scene;
    EffectImmunity& immunity = scene.Selecting<EffectImmunity>(scene.effect, "Team");
    scene.assets.AddQuery(immunity.queries).attribute = scene.assets.Vital("health");
    const AbilityEffectHandle before = scene.ApplyFrom(scene.Lasting("Team")).effect;
    const AbilityEffectHandle shield = scene.Apply().effect;
    // 이미 붙은 것은 그대로다.
    CHECK(scene.Target().HasEffect(before));
    TestRuleProbe asked;
    const ObjectHandle blocked = scene.Lasting("Team");
    (void)scene.Observe<TestEffectRule>(blocked, asked);
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const AbilityEffectApplied refused = scene.ApplyFrom(blocked);
    CHECK(refused.outcome == AbilityEffectOutcome::Refused);
    CHECK(refused.refusal == AbilityEffectRefusal::Immune && refused.effect.IsNull());
    CHECK(scene.ApplyFrom(scene.Hit()).refusal == AbilityEffectRefusal::Immune);
    CHECK(events.Took({Kind::Blocked, Kind::Blocked}));
    CHECK(events.seen[0].effect == shield && events.seen[1].effect == shield);
    // 규칙에는 묻지 않는다.
    CHECK(Took(asked, {}) && scene.Health() == 100.0f && scene.Count() == 2);
    CHECK(scene.ApplyFrom(scene.Lasting("State.Rooted")).outcome == AbilityEffectOutcome::Attached);

    REQUIRE(scene.Target().RemoveEffect(shield));
    CHECK(scene.ApplyFrom(blocked).outcome == AbilityEffectOutcome::Attached);
    CHECK(scene.Target().RemoveEffects(
        AbilityEffectQuery::All(scene.world.dictionary, scene.world.system)));
}

// 막힌 적용의 값은 막은 쪽만 듣는다.
TEST(AbilityImmunity_TellsTheTargetWhatWasBlocked) {
    InteractionScene scene;
    (void)scene.Selecting<EffectImmunity>(scene.effect, "Team");
    const AbilityEffectHandle shield = scene.Apply().effect;
    const ObjectHandle blocked = scene.Lasting("Team");
    EffectEvents sent;
    const AbilityWatchHandle source = scene.Record(scene.source, sent);
    EffectEvents ofShield;
    const auto one = scene.Target().WatchEffect(
        shield,
        scene.Watcher([&](const AbilityEffectEvent& event) noexcept { ofShield.Add(event); }));
    REQUIRE(one);
    uint32 heard = 0;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            ++heard;
            CHECK(event.kind == Kind::Blocked && event.effect == shield);
            CHECK(event.target == scene.target);
            CHECK(event.data.asset == scene.assets.Edit(blocked).Id());
            CHECK(event.context.instigator == scene.Source().OwnerActor());
            CHECK(event.level == 3.0f && event.stacks == 2);
        });
    AbilityEffectSpec spec = scene.SpecOf(blocked, scene.source, 3.0f);
    REQUIRE(spec.SetStackCount(2));
    CHECK(scene.Apply(spec).refusal == AbilityEffectRefusal::Immune);
    CHECK(heard == 1 && sent.Took({}));
    // 막힌 적용의 값이라 막은 효과만 보는 쪽은 듣지 않는다.
    CHECK(ofShield.Took({}));
}

TEST(AbilityImmunity_InhibitedEffectsDoNotBlock) {
    InteractionScene scene;
    (void)scene.Selecting<EffectImmunity>(scene.effect, "Team");
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).ongoing.ignored,
                        "State.Stunned");
    (void)scene.Apply();
    const ObjectHandle other = scene.Lasting("Team");
    CHECK(scene.ApplyFrom(other).refusal == AbilityEffectRefusal::Immune);
    scene.Tag("State.Stunned");
    const AbilityEffectHandle attached = scene.ApplyFrom(other).effect;
    CHECK(scene.Target().HasEffect(attached));
    scene.Untag("State.Stunned");
    CHECK(scene.ApplyFrom(other).refusal == AbilityEffectRefusal::Immune);
    CHECK(scene.Target().HasEffect(attached));
}

// 자기도 고르는 면역은 처음 하나만 붙는다. 쌓이지도 않는다.
TEST(AbilityImmunity_MayBlockItself) {
    InteractionScene scene;
    AbilityEffect& data = scene.assets.Edit(scene.effect);
    data.stacking = EffectStacking::ByTarget;
    scene.assets.AddTag(scene.assets.AddRule<EffectAssetTags>(scene.effect).tags, "Team");
    (void)scene.Selecting<EffectImmunity>(scene.effect, "Team");
    const AbilityEffectHandle first = scene.Apply().effect;
    CHECK(scene.Target().HasEffect(first));
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::Immune);
    CHECK(scene.Target().EffectStackCount(first) == 1 && scene.Count() == 1);
}

// 막은 알림을 받은 쪽이 면역을 지워도 이번 적용은 막힌 것이다.
TEST(AbilityImmunity_MayEndWhileItTells) {
    InteractionScene scene;
    (void)scene.Selecting<EffectImmunity>(scene.effect, "Team");
    const AbilityEffectHandle shield = scene.Apply().effect;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::Blocked) {
                CHECK(scene.Target().RemoveEffect(shield));
            }
        });
    const ObjectHandle other = scene.Lasting("Team");
    CHECK(scene.ApplyFrom(other).refusal == AbilityEffectRefusal::Immune);
    CHECK(scene.Count() == 0);
    CHECK(scene.ApplyFrom(other).outcome == AbilityEffectOutcome::Attached);
}

// 막거나 지운 알림을 받은 쪽이 컴포넌트를 World에서 빼도 된다.
TEST(AbilityImmunity_ComponentMayLeaveWhileItTells) {
    InteractionScene scene;
    AbilityLogs logs;
    (void)scene.Selecting<EffectImmunity>(scene.effect, "Team");
    (void)scene.Apply();
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::Blocked) {
                scene.LeaveNow();
            }
        });
    const AbilityEffectSpec spec = scene.SpecOf(scene.Lasting("Team"), scene.source);
    CHECK(scene.Target().ApplyEffect(spec).Error() == ErrorCode::NotReady && logs.Took(0));
}

TEST(AbilityRemoveOther_ComponentMayLeaveWhileItTells) {
    InteractionScene scene;
    AbilityLogs logs;
    (void)scene.Selecting<EffectRemoveOther>(scene.effect, "Team");
    (void)scene.Observe();
    (void)scene.ApplyFrom(scene.Lasting("Team"));
    (void)scene.ApplyFrom(scene.Lasting("Team"));
    EffectEvents events;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            events.Add(event);
            if (events.count == 1) {
                scene.LeaveNow();
            }
        });
    const AbilityEffectSpec spec = scene.Spec();
    (void)scene.Target().ApplyEffect(spec);
    CHECK(events.CountOf(Kind::Removed) >= 1 && events.CountOf(Kind::Applied) == 0);
    CHECK(events.seen[0].removal == AbilityEffectRemoval::Removed && logs.Took(0));
    for (usize index = 0; index < scene.probe.count; ++index) {
        CHECK(scene.probe.seen[index].call != TestRuleCall::Applied);
    }
}

// 면역인지 모르면 적용하지 않는다.
TEST(AbilityImmunity_FailedCheckIsAnError) {
    InteractionScene scene;
    (void)scene.Selecting<EffectImmunity>(scene.effect, "Team");
    (void)scene.Apply();
    AbilityEffectSpec spec = scene.SpecOf(scene.Lasting("State.Rooted"), scene.source);
    REQUIRE(spec.AddAssetTag(scene.world.Tag("Team")));
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto applied = scene.Target().ApplyEffect(spec);
        scene.world.memory.DisableFailure();
        finished = applied.IsOk();
        CHECK(finished ? applied.Value().refusal == AbilityEffectRefusal::Immune
                       : applied.Error() == ErrorCode::OutOfMemory);
        CHECK(scene.Count() == 1);
    }
}

// --- 다른 효과 지우기 ---

TEST(AbilityRemoveOther_InstantEffectRemoves) {
    InteractionScene scene;
    const ObjectHandle antidote = scene.Hit("Team");
    EffectRemoveOther& rule = scene.Selecting<EffectRemoveOther>(antidote, "Team");
    scene.assets.AddQuery(rule.queries).attribute = scene.assets.Vital("maxHealth");
    const ObjectHandle poison = scene.Lasting("Team");
    AbilityEffect& data = scene.assets.Edit(poison);
    data.stacking = EffectStacking::ByTarget;
    AbilityEffectSpec stacked = scene.SpecOf(poison, scene.source);
    REQUIRE(stacked.SetStackCount(3));
    const AbilityEffectHandle first = scene.Apply(stacked).effect;
    const AbilityEffectHandle second = scene.Apply().effect;
    const AbilityEffectHandle kept = scene.ApplyFrom(scene.Lasting("State.Rooted")).effect;
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    CHECK(scene.ApplyFrom(antidote).outcome == AbilityEffectOutcome::Executed);
    CHECK(events.Took({Kind::Executed, Kind::Removed, Kind::Removed, Kind::Applied}));
    CHECK(events.seen[1].effect == first && events.seen[2].effect == second);
    CHECK(events.seen[1].removal == AbilityEffectRemoval::Removed);
    CHECK(scene.Count() == 1 && scene.Target().HasEffect(kept) && scene.MaxHealth() == 100.0f);
}

// 같은 에셋의 효과는 남고, 쌓을 때마다 다시 지운다.
TEST(AbilityRemoveOther_KeepsItsOwnAsset) {
    InteractionScene scene;
    scene.assets.AddTag(scene.assets.AddRule<EffectAssetTags>(scene.effect).tags, "Team");
    (void)scene.Selecting<EffectRemoveOther>(scene.effect, "Team");
    (void)scene.Observe();
    const ObjectHandle other = scene.Lasting("Team");
    AbilityEffectHandle attached = scene.ApplyFrom(other).effect;
    scene.Hook(scene.probe, [&](TestRuleCall call, EffectRuleContext&) noexcept {
        // 게임 규칙은 지운 뒤에 듣는다.
        CHECK(call != TestRuleCall::Applied || !scene.Target().HasEffect(attached));
    });
    const AbilityEffectHandle first = scene.Apply().effect;
    CHECK(scene.Count() == 1);
    // 쌓지 않는 효과는 따로 붙는다.
    const AbilityEffectHandle second = scene.Apply().effect;
    CHECK(scene.Count() == 2 && scene.Target().HasEffect(first) &&
          scene.Target().HasEffect(second));
    CHECK(scene.Target().RemoveEffect(first) && scene.Target().RemoveEffect(second));

    scene.assets.Edit(scene.effect).stacking = EffectStacking::ByTarget;
    const AbilityEffectHandle stacked = scene.Apply().effect;
    attached = scene.ApplyFrom(other).effect;
    CHECK(scene.Count() == 2);
    (void)scene.Apply();
    CHECK(scene.Count() == 1 && scene.Target().EffectStackCount(stacked) == 2);
}

// 지운 알림을 받은 쪽이 지금 붙는 효과를 지우면 나머지 일을 하지 않는다.
TEST(AbilityRemoveOther_MayLoseItself) {
    InteractionScene scene;
    (void)scene.Selecting<EffectRemoveOther>(scene.effect, "Team");
    (void)scene.Observe();
    (void)scene.ApplyFrom(scene.Lasting("Team"));
    EffectEvents events;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            events.Add(event);
            if (events.count == 1) {
                AbilityEffectQuery all =
                    AbilityEffectQuery::All(scene.world.dictionary, scene.world.system);
                CHECK(scene.Target().RemoveEffects(all).Value() == 1);
            }
        });
    (void)scene.Apply();
    CHECK(events.CountOf(Kind::Applied) == 0 && events.CountOf(Kind::Removed) >= 1);
    CHECK(scene.Count() == 0 && !scene.Works());
    for (usize index = 0; index < scene.probe.count; ++index) {
        CHECK(scene.probe.seen[index].call != TestRuleCall::Applied);
    }
}

// 고르지 못하면 Error를 남기고 이 효과는 그대로 붙는다.
TEST(AbilityRemoveOther_FailureKeepsTheEffect) {
    InteractionScene scene;
    AbilityLogs logs;
    (void)scene.Selecting<EffectRemoveOther>(scene.effect, "Team");
    AbilityEffectSpec poison = scene.SpecOf(scene.Lasting(), scene.source);
    REQUIRE(poison.AddAssetTag(scene.world.Tag("Team")));
    const AbilityEffectSpec spec = scene.Spec();
    uint32 failures = 0;
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        const AbilityEffectHandle other = scene.Apply(poison).effect;
        scene.world.memory.FailOnAttempt(attempt);
        const auto applied = scene.Target().ApplyEffect(spec);
        const usize attempts = scene.world.memory.Attempts();
        scene.world.memory.DisableFailure();
        finished = attempts < attempt;
        const bool reported = !logs.Took(0);
        if (applied) {
            // 지우지 못했으면 알렸다.
            const bool removed = !scene.Target().HasEffect(other);
            CHECK(removed || reported);
            failures += removed ? 0u : 1u;
            CHECK(scene.Target().RemoveEffect(applied.Value().effect));
        } else {
            CHECK(applied.Error() == ErrorCode::OutOfMemory && scene.Target().HasEffect(other));
        }

        CHECK(!finished || (applied.IsOk() && !scene.Target().HasEffect(other)));
        (void)scene.Target().RemoveEffect(other);
        CHECK(scene.Count() == 0);
    }

    CHECK(failures > 0);
}

} // namespace ability_effect_interaction_tests_file
} // namespace
} // namespace rocks::test
