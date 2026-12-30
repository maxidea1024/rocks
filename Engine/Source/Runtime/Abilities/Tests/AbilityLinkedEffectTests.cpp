#include "AbilityRuleTestSupport.h"

#include <Abilities/AbilityEffectQuery.h>
#include <Abilities/EffectAdditional.generated.h>
#include <Abilities/EffectAdditional.h>
#include <Abilities/EffectAssetTags.generated.h>
#include <Abilities/EffectAssetTags.h>
#include <Abilities/EffectChance.generated.h>
#include <Abilities/EffectChance.h>
#include <Abilities/EffectRemoveOther.generated.h>
#include <Abilities/EffectRemoveOther.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Base/InitializerList.h>

// 효과가 이어서 부르는 효과의 시험이다(Docs/Design/Abilities 5.8절).
namespace rocks::test {
namespace {
namespace ability_linked_effect_tests_file {

using ability_test::AbilityLogs;
using ability_test::EffectEvents;
using ability_test::RuleScene;
using ability_test::TestRuleCall;
using ability_test::Took;
using Kind = AbilityEffectEventKind;

// effect(최대 체력 +50)가 다른 효과를 부른다.
struct LinkScene : RuleScene {
    LinkScene() noexcept : rule(assets.AddRule<EffectAdditional>(effect)) {
    }

    // 마나에 amount를 더하는 즉시 효과다.
    ObjectHandle Mark(float amount) noexcept {
        const ObjectHandle data = assets.Effect();
        (void)Change(data, "mana", AttributeOp::Add, amount);
        return data;
    }

    // 마나에 amount를 더하고 끝없이 붙는 효과다.
    ObjectHandle Buff(float amount) noexcept {
        const ObjectHandle data = Mark(amount);
        (void)MakeInfinite(data);
        return data;
    }

    // 쓰는 쪽이 "Amount"로 넣은 만큼 마나에 더하는 즉시 효과다. 넣지 않았으면 1이다. 원본에 tag가
    // 있어야 듣는다.
    ObjectHandle FromCaller(StringView tag) noexcept {
        const ObjectHandle data = assets.Effect();
        const ObjectHandle amount = assets.Sub<CallerMagnitude>(data);
        CallerMagnitude& magnitude = assets.Get<CallerMagnitude>(amount);
        magnitude.name = assets.Text("Amount");
        magnitude.optional = true;
        magnitude.fallback = 1.0f;
        EffectModifier& modifier =
            assets.Get<EffectModifier>(assets.Modifier(data, "mana", AttributeOp::Add, amount));
        if (!tag.IsEmpty()) {
            assets.AddTag(modifier.sourceTags.required, tag);
        }

        return data;
    }

    void Complete(ObjectRefArray<AbilityEffect>& list, ObjectHandle data) noexcept {
        assets.Append<EffectAdditional>(rule.Handle(), list, data);
    }

    // 대상에 붙어 있는 data의 효과들이다.
    Array<AbilityEffectHandle> Attached(ObjectHandle data) noexcept {
        AbilityEffectQuery query(world.dictionary, world.system);
        query.effect = assets.Edit(data).Id();
        Array<AbilityEffectHandle> found(world.system);
        if (!Target().ActiveEffects(query, found)) {
            platform::Fatal("Test effects could not be listed");
        }

        return found;
    }

    EffectAdditional& rule;
};

// --- 적용할 때 ---

// 순서는 다른 효과 지우기, 게임 규칙, 이어지는 효과, 주기의 첫 실행, 알림이다.
TEST(AbilityLinkedEffect_OrderWhenApplied) {
    LinkScene scene;
    const ObjectHandle poison = scene.assets.Effect();
    (void)scene.MakeInfinite(poison);
    EffectRemoveOther& removes = scene.assets.AddRule<EffectRemoveOther>(scene.effect);
    scene.assets.AddQuery(removes.queries).effect.asset = scene.assets.Edit(poison).Id();
    const ObjectHandle buff = scene.Buff(2.0f);
    (void)scene.assets.AddLink(scene.rule, scene.Mark(1.0f));
    (void)scene.assets.AddLink(scene.rule, buff);
    (void)scene.Observe();
    (void)scene.Apply(scene.SpecOf(poison, scene.source));
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    scene.Hook(scene.probe, [&](TestRuleCall call, EffectRuleContext&) noexcept {
        if (call == TestRuleCall::Applied) {
            CHECK(scene.Works() && scene.Mana() == 50.0f);
            CHECK(events.count == 1 && events.seen[0].kind == Kind::Removed);
        }
    });
    const AbilityEffectHandle applied = scene.Apply().effect;
    CHECK(
        events.Took({Kind::Removed, Kind::Executed, Kind::Applied, Kind::Applied, Kind::Applied}));
    // 즉시 효과는 적용하자마자 실행한다. 적은 순서대로 건다.
    CHECK(events.seen[1].effect.IsNull() && events.seen[2].effect.IsNull());
    CHECK(events.seen[3].effect == scene.Attached(buff)[0]);
    CHECK(events.seen[4].effect == applied && scene.Mana() == 53.0f && scene.Count() == 2);
}

TEST(AbilityLinkedEffect_LinksComeBeforeTheFirstExecution) {
    LinkScene scene;
    const ObjectHandle burning = scene.assets.Effect();
    (void)scene.Change(burning, "health", AttributeOp::Add, -1.0f);
    scene.MakeTimed(burning, 2.5f).period.value = 1.0f;
    (void)scene.assets.AddLink(scene.assets.AddRule<EffectAdditional>(burning), scene.Mark(1.0f));
    float healthWhenLinked = 0.0f;
    uint32 links = 0;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::Executed && event.effect.IsNull()) {
                healthWhenLinked = scene.Health();
                ++links;
            }
        });
    (void)scene.Apply(scene.SpecOf(burning, scene.source));
    CHECK(healthWhenLinked == 100.0f && links == 1 && scene.Health() == 99.0f);
    // 실행할 때마다가 아니라 적용할 때 한 번이다.
    scene.Advance(1.25);
    CHECK(links == 1 && scene.Health() == 98.0f);
}

// 즉시 효과도, 쌓을 때마다도 이어진다.
TEST(AbilityLinkedEffect_EveryApplicationLinks) {
    LinkScene scene;
    AbilityEffect& data = scene.assets.Edit(scene.effect);
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 2;
    data.denyOverflow = true;
    (void)scene.assets.AddLink(scene.rule, scene.Mark(1.0f));
    (void)scene.Apply();
    (void)scene.Apply();
    CHECK(scene.Mana() == 52.0f && scene.Count() == 1);
    // 거절된 적용은 부르지 않는다.
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::StackOverflow && scene.Mana() == 52.0f);

    const ObjectHandle hit = scene.Mark(10.0f);
    (void)scene.assets.AddLink(scene.assets.AddRule<EffectAdditional>(hit), scene.Mark(100.0f));
    (void)scene.Apply(scene.SpecOf(hit, scene.source));
    CHECK(scene.Mana() == 162.0f);
}

// 처음 쏜 때 원본 Actor가 가진 태그만 본다. 효과 자신의 태그는 세지 않는다.
TEST(AbilityLinkedEffect_NeedsTheTagsOfTheSource) {
    LinkScene scene;
    scene.assets.AddTag(scene.assets.AddRule<EffectAssetTags>(scene.effect).tags, "Team");
    EffectLink& link = scene.assets.AddLink(scene.rule, scene.Mark(1.0f));
    scene.assets.AddTag(link.requiredSourceTags, "Team");
    scene.assets.AddTag(link.requiredSourceTags, "State.Stunned");
    (void)scene.Apply();
    REQUIRE(scene.Source().AddLooseTag(scene.world.Tag("Team")));
    (void)scene.Apply();
    CHECK(scene.Mana() == 50.0f);
    REQUIRE(scene.Source().AddLooseTag(scene.world.Tag("State.Stunned.Long")));
    const AbilityEffectSpec spec = scene.Spec();
    REQUIRE(scene.Source().RemoveLooseTag(scene.world.Tag("Team")));
    (void)scene.Apply(spec);
    CHECK(scene.Mana() == 51.0f);
    (void)scene.Apply();
    CHECK(scene.Mana() == 51.0f);
}

// 켜면 넣은 값과 처음 쏜 때의 태그를 잇고, 끄면 원본의 태그를 다시 잡는다.
TEST(AbilityLinkedEffect_CopiesCallerDataWhenAsked) {
    LinkScene scene;
    (void)scene.assets.AddLink(scene.rule, scene.FromCaller({}));
    (void)scene.assets.AddLink(scene.rule, scene.FromCaller("Team"));
    (void)scene.assets.AddLink(scene.rule, scene.FromCaller("State.Rooted"));
    const auto shoot = [&]() noexcept {
        CHECK(scene.Source().AddLooseTag(scene.world.Tag("Team")));
        AbilityEffectSpec spec = scene.Spec();
        CHECK(spec.SetCallerValue(scene.assets.Text("Amount"), 10.0f));
        CHECK(spec.AddAssetTag(scene.world.Tag("State.Rooted")));
        CHECK(scene.Source().RemoveLooseTag(scene.world.Tag("Team")));
        const float before = scene.Mana();
        const AbilityEffectHandle applied = scene.Apply(spec).effect;
        CHECK(scene.Target().RemoveEffect(applied));
        CHECK(scene.Mana() - before == (scene.rule.copyCallerData ? 30.0f : 1.0f));
    };
    shoot();
    scene.rule.copyCallerData = true;
    shoot();
}

// 레벨과 문맥은 늘 잇는다.
TEST(AbilityLinkedEffect_KeepsLevelAndContext) {
    LinkScene scene;
    const ObjectHandle buff = scene.Buff(1.0f);
    (void)scene.assets.AddLink(scene.rule, buff);
    AbilityEffectSpec spec = scene.Spec(3.0f);
    spec.Context().sourceObject = scene.target;
    (void)scene.Apply(spec);
    const Array<AbilityEffectHandle> linked = scene.Attached(buff);
    REQUIRE(linked.Size() == 1);
    CHECK(scene.Target().EffectLevel(linked[0]).Value() == 3.0f);
    CHECK(scene.Target().EffectContext(linked[0])->sourceObject == scene.target);
    CHECK(scene.Target().EffectContext(linked[0])->instigator == scene.Source().OwnerActor());
}

// 이번 적용에만 더한 태그는 손자까지 원본의 태그로 간다. 그 효과 자신의 태그가 되지는 않는다.
TEST(AbilityLinkedEffect_AddedTagsBecomeSourceTags) {
    LinkScene scene;
    scene.rule.copyCallerData = true;
    const ObjectHandle child = scene.Buff(0.0f);
    const ObjectHandle grandchild = scene.Buff(0.0f);
    (void)scene.assets.AddLink(scene.rule, child);
    EffectAdditional& next = scene.assets.AddRule<EffectAdditional>(child);
    next.copyCallerData = true;
    (void)scene.assets.AddLink(next, grandchild);
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.AddAssetTag(scene.world.Tag("State.Rooted")));
    const AbilityEffectHandle applied = scene.Apply(spec).effect;
    AbilityEffectQuery query(scene.world.dictionary, scene.world.system);
    scene.Require(query.sourceTags, "State.Rooted");
    Array<AbilityEffectHandle> found(scene.world.system);
    REQUIRE(scene.Target().ActiveEffects(query, found));
    CHECK(found.Size() == 3);
    scene.Require(query.assetTags, "State.Rooted");
    found.Clear();
    REQUIRE(scene.Target().ActiveEffects(query, found));
    REQUIRE(found.Size() == 1);
    CHECK(found[0] == applied);
}

// 이어지는 효과의 거절은 흔한 일이다.
TEST(AbilityLinkedEffect_RefusalIsSilent) {
    LinkScene scene;
    AbilityLogs logs;
    const ObjectHandle unlucky = scene.Buff(1.0f);
    scene.assets.AddRule<EffectChance>(unlucky).chance.value = 0.0f;
    scene.assets.AddLink(scene.rule, unlucky).endWithOwner = true;
    (void)scene.assets.AddLink(scene.rule, scene.Mark(1.0f));
    const auto applied = scene.Apply();
    CHECK(applied.outcome == AbilityEffectOutcome::Attached && scene.Count() == 1);
    CHECK(scene.Mana() == 51.0f && logs.Took(0));
    CHECK(scene.Target().RemoveEffect(applied.effect) && logs.Took(0));
}

TEST(AbilityLinkedEffect_StopsLoops) {
    LinkScene scene;
    AbilityLogs logs;
    const ObjectHandle ping = scene.Mark(1.0f);
    const ObjectHandle pong = scene.Mark(1.0f);
    (void)scene.assets.AddLink(scene.assets.AddRule<EffectAdditional>(ping), pong);
    (void)scene.assets.AddLink(scene.assets.AddRule<EffectAdditional>(pong), ping);
    CHECK(scene.Apply(scene.SpecOf(ping, scene.source)).outcome == AbilityEffectOutcome::Executed);
    CHECK(scene.Mana() == 66.0f && logs.Took(1, 0, "more than 16 levels deep"));
}

// --- 떨어질 때 ---

TEST(AbilityLinkedEffect_CompletionFollowsTheReason) {
    LinkScene scene;
    AbilityEffect& data = scene.MakeTimed(scene.effect, 5.0f);
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 3;
    scene.Complete(scene.rule.onExpired, scene.Mark(1.0f));
    scene.Complete(scene.rule.onRemovedEarly, scene.Mark(10.0f));
    scene.Complete(scene.rule.onCompleteAlways, scene.Mark(100.0f));
    const AbilityEffectHandle first = scene.Apply().effect;
    CHECK(scene.Mana() == 50.0f);
    scene.Advance(5.25);
    CHECK(scene.Count() == 0 && !scene.Target().HasEffect(first) && scene.Mana() == 151.0f);

    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.SetStackCount(3));
    const AbilityEffectHandle second = scene.Apply(spec).effect;
    // 하나씩 줄어드는 것은 떨어진 것이 아니다.
    REQUIRE(scene.Target().RemoveEffect(second, 1));
    CHECK(scene.Mana() == 151.0f);
    REQUIRE(scene.Target().RemoveEffect(second));
    CHECK(scene.Mana() == 261.0f);

    // 기간을 다시 세는 동안에도 부르지 않는다.
    scene.assets.Edit(scene.effect).stackExpiration = EffectStackExpiration::RemoveOneAndRefresh;
    spec = scene.Spec();
    REQUIRE(spec.SetStackCount(2));
    (void)scene.Apply(spec);
    scene.Advance(5.25);
    CHECK(scene.Mana() == 261.0f && scene.Count() == 1);
    scene.Advance(5.25);
    CHECK(scene.Mana() == 362.0f && scene.Count() == 0);
}

// 때에 맞는 것이 먼저이고 늘 거는 것이 다음이다. 떨어진 알림은 그 뒤다.
TEST(AbilityLinkedEffect_OrderWhenRemoved) {
    LinkScene scene;
    const ObjectHandle early = scene.Buff(1.0f);
    const ObjectHandle always = scene.Buff(1.0f);
    scene.Complete(scene.rule.onCompleteAlways, always);
    scene.Complete(scene.rule.onRemovedEarly, early);
    scene.assets.AddLink(scene.rule, scene.Buff(1.0f)).endWithOwner = true;
    (void)scene.Observe();
    const AbilityEffectHandle applied = scene.Apply().effect;
    REQUIRE(scene.Count() == 2);
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    scene.Hook(scene.probe, [&](TestRuleCall call, EffectRuleContext&) noexcept {
        CHECK(call == TestRuleCall::Removed && events.count == 0 && !scene.Works());
    });
    scene.probe.count = 0;
    REQUIRE(scene.Target().RemoveEffect(applied));
    CHECK(Took(scene.probe, {TestRuleCall::Removed}));
    CHECK(events.Took({Kind::Applied, Kind::Applied, Kind::Removed, Kind::Removed}));
    const Array<AbilityEffectHandle> first = scene.Attached(early);
    const Array<AbilityEffectHandle> second = scene.Attached(always);
    REQUIRE(first.Size() == 1 && second.Size() == 1);
    CHECK(events.seen[0].effect == first[0] && events.seen[1].effect == second[0]);
    CHECK(events.seen[3].effect == applied && scene.Count() == 2);
}

// 떨어질 때의 효과에는 copyCallerData와 상관없이 넣은 값을 잇는다.
TEST(AbilityLinkedEffect_CompletionCopiesCallerData) {
    LinkScene scene;
    scene.Complete(scene.rule.onCompleteAlways, scene.FromCaller("Team"));
    REQUIRE(scene.Source().AddLooseTag(scene.world.Tag("Team")));
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.SetCallerValue(scene.assets.Text("Amount"), 10.0f));
    const AbilityEffectHandle applied = scene.Apply(spec).effect;
    REQUIRE(scene.Source().RemoveLooseTag(scene.world.Tag("Team")));
    // 붙은 뒤에 고친 값이 간다.
    REQUIRE(scene.Target().SetEffectCallerValue(applied, scene.assets.Text("Amount"), 20.0f));
    REQUIRE(scene.Target().RemoveEffect(applied));
    CHECK(scene.Mana() == 70.0f);
}

// 원본이 사라져도 이어진다.
TEST(AbilityLinkedEffect_OutlivesItsSource) {
    LinkScene scene;
    AbilityLogs logs;
    scene.Complete(scene.rule.onCompleteAlways, scene.FromCaller("Team"));
    REQUIRE(scene.Source().AddLooseTag(scene.world.Tag("Team")));
    const AbilityEffectHandle applied = scene.Apply().effect;
    REQUIRE(scene.world.world->DestroyComponent(scene.source));
    scene.Advance(0.25);
    REQUIRE(scene.Target().RemoveEffect(applied));
    CHECK(scene.Mana() == 51.0f && logs.Took(0));
}

// 넘쳐서 지워도, 태그 조건으로 지워도 일찍 떨어진 것이다.
TEST(AbilityLinkedEffect_OverflowAndTagsEndEarly) {
    LinkScene scene;
    AbilityEffect& data = scene.assets.Edit(scene.effect);
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = 1;
    data.denyOverflow = true;
    data.clearOnOverflow = true;
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).removal.required,
                        "State.Stunned");
    scene.Complete(scene.rule.onExpired, scene.Mark(1.0f));
    scene.Complete(scene.rule.onRemovedEarly, scene.Mark(10.0f));
    (void)scene.Apply();
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::StackOverflow);
    CHECK(scene.Count() == 0 && scene.Mana() == 60.0f);
    (void)scene.Apply();
    scene.Tag("State.Stunned");
    CHECK(scene.Count() == 0 && scene.Mana() == 70.0f);
}

// 붙이다 실패한 효과는 붙은 적이 없는 것이라 떨어질 때의 효과를 걸지 않는다.
TEST(AbilityLinkedEffect_FailedAttachAppliesNothing) {
    LinkScene scene;
    AbilityLogs logs;
    (void)scene.Observe();
    scene.Complete(scene.rule.onRemovedEarly, scene.Mark(10.0f));
    scene.Complete(scene.rule.onCompleteAlways, scene.Mark(100.0f));
    const AbilityEffectSpec spec = scene.Spec();
    uint32 undone = 0;
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        const float before = scene.Mana();
        scene.probe.count = 0;
        scene.world.memory.FailOnAttempt(attempt);
        const auto applied = scene.Target().ApplyEffect(spec);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        (void)logs.Took(0);
        CHECK(scene.Mana() == before);
        if (applied) {
            CHECK(scene.Target().RemoveEffect(applied.Value().effect));
            CHECK(scene.Mana() == before + 110.0f);
        } else {
            CHECK(!finished && applied.Error() == ErrorCode::OutOfMemory && !scene.Works());
            for (usize index = 0; index < scene.probe.count; ++index) {
                undone += scene.probe.seen[index].call == TestRuleCall::Removed ? 1u : 0u;
            }
        }

        CHECK(scene.Count() == 0);
    }

    CHECK(undone > 0);
}

// 이어지는 효과의 알림을 받은 쪽이 컴포넌트를 World에서 빼면 나머지는 걸지 않는다.
TEST(AbilityLinkedEffect_ComponentMayLeaveWhileLinking) {
    for (const bool completes : {false, true}) {
        LinkScene scene;
        AbilityLogs logs;
        const ObjectHandle first = scene.Mark(1.0f);
        const ObjectHandle second = scene.Mark(1.0f);
        for (const ObjectHandle data : {first, second}) {
            if (completes) {
                scene.Complete(scene.rule.onCompleteAlways, data);
            } else {
                (void)scene.assets.AddLink(scene.rule, data);
            }
        }

        scene.assets.AddLink(scene.rule, scene.Buff(1.0f)).endWithOwner = true;
        EffectEvents events;
        const AbilityWatchHandle watch =
            scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
                events.Add(event);
                if (event.kind == Kind::Executed) {
                    scene.LeaveNow();
                }
            });
        AbilitySystemComponent& target = scene.Target();
        const auto applied = target.ApplyEffect(scene.Spec());
        CHECK(applied.IsOk() || !completes);
        if (completes) {
            (void)target.RemoveEffect(applied.Value().effect);
        }

        CHECK(events.CountOf(Kind::Executed) == 1 && logs.Took(0));
    }
}

// 컴포넌트가 떠날 때는 아무것도 걸지 않는다.
TEST(AbilityLinkedEffect_NothingFollowsALeavingComponent) {
    LinkScene scene;
    AbilityLogs logs;
    for (ObjectRefArray<AbilityEffect>* const list :
         {&scene.rule.onExpired, &scene.rule.onRemovedEarly, &scene.rule.onCompleteAlways}) {
        scene.Complete(*list, scene.Mark(1.0f));
    }

    scene.assets.AddLink(scene.rule, scene.Buff(1.0f)).endWithOwner = true;
    (void)scene.Apply();
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    REQUIRE(scene.world.world->DestroyComponent(scene.target));
    scene.Advance(0.25);
    CHECK(events.Took({Kind::Removed, Kind::Removed}) && logs.Took(0));
    CHECK(events.seen[0].removal == AbilityEffectRemoval::ComponentLeft);
    CHECK(events.seen[1].removal == AbilityEffectRemoval::ComponentLeft);
}

// --- 함께 떨어지기 ---

TEST(AbilityLinkedEffect_EndsWithItsOwner) {
    LinkScene scene;
    const ObjectHandle slow = scene.Buff(1.0f);
    const ObjectHandle mark = scene.Buff(1.0f);
    scene.assets.AddLink(scene.rule, slow).endWithOwner = true;
    (void)scene.assets.AddLink(scene.rule, mark);
    // 다른 곳에서 건 같은 효과는 남는다.
    const AbilityEffectHandle apart = scene.Apply(scene.SpecOf(slow, scene.source)).effect;
    const AbilityEffectHandle first = scene.Apply().effect;
    const AbilityEffectHandle second = scene.Apply().effect;
    CHECK(scene.Attached(slow).Size() == 3);
    REQUIRE(scene.Target().RemoveEffect(first));
    CHECK(scene.Attached(slow).Size() == 2 && scene.Attached(mark).Size() == 2);
    // 먼저 떨어진 것은 다시 빼지 않는다.
    REQUIRE(scene.Target().RemoveEffect(scene.Attached(slow)[1]));
    REQUIRE(scene.Target().RemoveEffect(second));
    CHECK(scene.Attached(slow).Size() == 1 && scene.Target().HasEffect(apart));
    CHECK(scene.Attached(mark).Size() == 2);
}

TEST(AbilityLinkedEffect_TakesOnlyItsStacks) {
    LinkScene scene;
    AbilityEffect& data = scene.assets.Edit(scene.effect);
    data.stacking = EffectStacking::ByTarget;
    const ObjectHandle slow = scene.Buff(1.0f);
    scene.assets.Edit(slow).stacking = EffectStacking::ByTarget;
    EffectLink& link = scene.assets.AddLink(scene.rule, slow);
    link.endWithOwner = true;
    link.stacksToRemove = 2;
    (void)scene.Apply(scene.SpecOf(slow, scene.source));
    (void)scene.Apply();
    (void)scene.Apply();
    const AbilityEffectHandle applied = scene.Apply().effect;
    const Array<AbilityEffectHandle> stacked = scene.Attached(slow);
    REQUIRE(stacked.Size() == 1);
    CHECK(scene.Target().EffectStackCount(stacked[0]) == 4);
    // 세 번 걸었어도 한 번만 뺀다.
    REQUIRE(scene.Target().RemoveEffect(applied));
    CHECK(scene.Target().EffectStackCount(stacked[0]) == 2);

    // 적힌 수보다 적게 남았으면 떨어진다.
    REQUIRE(scene.Target().RemoveEffect(stacked[0]));
    REQUIRE(scene.Target().RemoveEffect(scene.Apply().effect));
    CHECK(scene.Count() == 0);
}

// 같은 효과를 거는 항목이 둘이면 저마다 적힌 수를 뺀다.
TEST(AbilityLinkedEffect_EachLinkTakesItsStacks) {
    LinkScene scene;
    const ObjectHandle slow = scene.Buff(1.0f);
    scene.assets.Edit(slow).stacking = EffectStacking::ByTarget;
    EffectLink& first = scene.assets.AddLink(scene.rule, slow);
    EffectLink& second = scene.assets.AddLink(scene.rule, slow);
    first.endWithOwner = second.endWithOwner = true;
    first.stacksToRemove = 1;
    second.stacksToRemove = 2;
    AbilityEffectSpec before = scene.SpecOf(slow, scene.source);
    REQUIRE(before.SetStackCount(5));
    const AbilityEffectHandle stacked = scene.Apply(before).effect;
    AbilityEffectHandle applied = scene.Apply().effect;
    CHECK(scene.Target().EffectStackCount(stacked) == 7);
    REQUIRE(scene.Target().RemoveEffect(applied));
    CHECK(scene.Target().EffectStackCount(stacked) == 4);
    // 하나라도 모두 빼라고 하면 남지 않는다.
    second.stacksToRemove = 0;
    applied = scene.Apply().effect;
    REQUIRE(scene.Target().RemoveEffect(applied));
    CHECK(scene.Count() == 0);
}

// 다시 쌓는 동안 부른 효과가 떨어져도 한 번만 뺀다.
TEST(AbilityLinkedEffect_OwnerMayEndWhileStackingItsLink) {
    LinkScene scene;
    scene.assets.Edit(scene.effect).stacking = EffectStacking::ByTarget;
    const ObjectHandle slow = scene.Buff(1.0f);
    scene.assets.Edit(slow).stacking = EffectStacking::ByTarget;
    EffectLink& link = scene.assets.AddLink(scene.rule, slow);
    link.endWithOwner = true;
    link.stacksToRemove = 1;
    AbilityEffectSpec before = scene.SpecOf(slow, scene.source);
    REQUIRE(before.SetStackCount(5));
    const AbilityEffectHandle stacked = scene.Apply(before).effect;
    const AbilityEffectHandle owner = scene.Apply().effect;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::StacksChanged && event.effect == stacked && event.stacks == 7) {
                CHECK(scene.Target().RemoveEffect(owner));
            }
        });
    (void)scene.Apply();
    CHECK(!scene.Target().HasEffect(owner) && scene.Target().EffectStackCount(stacked) == 6);
}

// 거는 동안 또 쌓이면 안쪽과 바깥에서 붙은 것이 모두 함께 떨어진다.
TEST(AbilityLinkedEffect_OwnerMayStackWhileLinking) {
    LinkScene scene;
    scene.assets.Edit(scene.effect).stacking = EffectStacking::ByTarget;
    const ObjectHandle slow = scene.Buff(1.0f);
    scene.assets.AddLink(scene.rule, slow).endWithOwner = true;
    bool stacked = false;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (!stacked && event.kind == Kind::Applied &&
                event.data.asset == scene.assets.Edit(slow).Id()) {
                stacked = true;
                (void)scene.Apply();
            }
        });
    const AbilityEffectHandle owner = scene.Apply().effect;
    CHECK(scene.Target().EffectStackCount(owner) == 2 && scene.Attached(slow).Size() == 2);
    REQUIRE(scene.Target().RemoveEffect(owner));
    CHECK(scene.Count() == 0);
}

// 오래 쌓는 효과는 이미 떨어진 것을 기억하지 않는다.
TEST(AbilityLinkedEffect_ForgetsWhatAlreadyEnded) {
    LinkScene scene;
    scene.assets.Edit(scene.effect).stacking = EffectStacking::ByTarget;
    const ObjectHandle brief = scene.Buff(1.0f);
    (void)scene.MakeTimed(brief, 1.0f);
    scene.assets.AddLink(scene.rule, brief).endWithOwner = true;
    AbilityEffectHandle owner;
    for (uint32 round = 0; round < 8; ++round) {
        owner = scene.Apply().effect;
        const detail::ActiveEffect* const effect = scene.Effects().Find(owner.serial);
        REQUIRE(effect != nullptr);
        CHECK(effect->linked.Size() == 1 && scene.Attached(brief).Size() == 1);
        scene.Advance(1.25);
    }

    REQUIRE(scene.Target().RemoveEffect(owner));
    CHECK(scene.Count() == 0);
}

// 이어지는 효과를 거는 동안 부른 효과가 떨어지면 그것도 남지 않는다.
TEST(AbilityLinkedEffect_OwnerMayEndWhileLinking) {
    LinkScene scene;
    const ObjectHandle slow = scene.Buff(1.0f);
    scene.assets.AddLink(scene.rule, slow).endWithOwner = true;
    (void)scene.assets.AddLink(scene.rule, scene.Mark(100.0f));
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::Applied && event.data.asset == scene.assets.Edit(slow).Id()) {
                const Array<AbilityEffectHandle> owner = scene.Attached(scene.effect);
                CHECK(owner.Size() == 1 && scene.Target().RemoveEffect(owner[0]));
            }
        });
    (void)scene.Apply();
    // 뒤의 효과는 걸지 않는다.
    CHECK(scene.Count() == 0 && scene.Mana() == 50.0f && scene.MaxHealth() == 100.0f);
}

// 메모리가 모자라 이어지는 효과를 걸지 못하면 알리고, 건 것은 늘 함께 떨어진다.
TEST(AbilityLinkedEffect_AllocationFailuresLeaveNothingBehind) {
    LinkScene scene;
    AbilityLogs logs;
    scene.rule.copyCallerData = true;
    const ObjectHandle slow = scene.Buff(1.0f);
    scene.assets.AddLink(scene.rule, slow).endWithOwner = true;
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.SetCallerValue(scene.assets.Text("Amount"), 1.0f));
    REQUIRE(spec.AddAssetTag(scene.world.Tag("Team")));
    uint32 unlinked = 0;
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto applied = scene.Target().ApplyEffect(spec);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        const bool reported = !logs.Took(0);
        if (applied) {
            const bool linked = scene.Attached(slow).Size() == 1;
            CHECK(linked || reported);
            unlinked += linked ? 0u : 1u;
            CHECK(!finished || linked);
            CHECK(scene.Target().RemoveEffect(applied.Value().effect));
        } else {
            CHECK(!finished && applied.Error() == ErrorCode::OutOfMemory);
        }

        CHECK(scene.Count() == 0);
    }

    CHECK(unlinked > 0);
}

} // namespace ability_linked_effect_tests_file
} // namespace
} // namespace rocks::test
