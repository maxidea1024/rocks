#include "../Private/AbilityWorldState.h"
#include "AbilityActiveTestSupport.h"

#include <Abilities/AbilityWorldSubsystem.h>
#include <Base/InitializerList.h>

// 같은 효과를 쌓는 방법이다(Docs/Design/Abilities 4.3절).
namespace rocks::test {

namespace ability_effect_stack_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::ActiveScene;
using ability_test::EffectEvents;
using Kind = AbilityEffectEventKind;

// 최대 체력을 10 올리고 대상마다 하나로 쌓이는 효과다.
AbilityEffect& MakeStacking(ActiveScene& scene, float seconds, uint32 limit = 0) noexcept {
    (void)scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 10.0f);
    AbilityEffect& data = scene.MakeTimed(scene.effect, seconds);
    data.stacking = EffectStacking::ByTarget;
    data.stackLimit = limit;
    return data;
}

} // namespace

TEST(AbilityEffectStack_NoStackingAttachesEachTime) {
    ActiveScene scene;
    MakeStacking(scene, 5.0f).stacking = EffectStacking::None;
    const auto first = scene.Apply();
    const auto second = scene.Apply();
    CHECK(!(first.effect == second.effect) && scene.Count() == 2);
    CHECK(scene.MaxHealth() == 120.0f);
    REQUIRE(scene.Target().RemoveEffect(first.effect));
    CHECK(scene.MaxHealth() == 110.0f && scene.Target().HasEffect(second.effect));
}

TEST(AbilityEffectStack_ByTargetSharesOne) {
    ActiveScene scene;
    (void)MakeStacking(scene, 5.0f);
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto first = scene.Apply();
    CHECK(events.Took({Kind::Applied}));
    // 다른 원본의 것도 함께 쌓인다. 한 번에 둘을 쌓는다.
    AbilityEffectSpec other = scene.SpecOf(scene.effect, scene.target);
    REQUIRE(other.SetStackCount(2));
    const auto second = scene.Apply(other);
    CHECK(events.CountOf(Kind::StacksChanged) == 1 && events.CountOf(Kind::TimeChanged) == 1);
    CHECK(events.seen[0].oldStacks == 1 && events.seen[0].stacks == 3);
    CHECK(first.effect == second.effect && scene.Count() == 1);
    CHECK(scene.Target().EffectStackCount(first.effect) == 3);
    CHECK(scene.MaxHealth() == 130.0f);
}

TEST(AbilityEffectStack_BySourceKeepsSourcesApart) {
    ActiveScene scene;
    MakeStacking(scene, 5.0f).stacking = EffectStacking::BySource;
    const auto first = scene.Apply();
    const auto second = scene.Apply(scene.SpecOf(scene.effect, scene.target));
    const auto third = scene.Apply();
    CHECK(first.effect == third.effect && !(first.effect == second.effect));
    CHECK(scene.Target().EffectStackCount(first.effect) == 2);
    CHECK(scene.Target().EffectStackCount(second.effect) == 1);
    CHECK(scene.MaxHealth() == 130.0f);
}

// 원본이 없으면 같은 원본인지 알 수 없다. 저마다 붙는다.
TEST(AbilityEffectStack_BySourceNeedsASource) {
    ActiveScene scene;
    MakeStacking(scene, 5.0f).stacking = EffectStacking::BySource;
    AbilityEffectSpec spec = scene.Spec();
    spec.Context().sourceComponent = {};
    const auto first = scene.Apply(spec);
    const auto second = scene.Apply(spec);
    CHECK(!(first.effect == second.effect) && scene.Count() == 2);
}

TEST(AbilityEffectStack_NewLevelReplacesTheOld) {
    ActiveScene scene;
    const ObjectHandle table = scene.assets.Table("Amount", 1.0f, 3.0f);
    const ObjectHandle magnitude = scene.assets.Leveled(scene.effect, 10.0f);
    LeveledValue& value = scene.assets.Get<LeveledMagnitude>(magnitude).magnitude;
    scene.assets.Link<LeveledMagnitude>(magnitude, value.table, table);
    value.row = scene.assets.Text("Amount");
    (void)scene.assets.Modifier(scene.effect, "maxHealth", AttributeOp::Add, magnitude);
    scene.MakeInfinite(scene.effect).stacking = EffectStacking::ByTarget;
    (void)scene.Apply(1.0f);
    CHECK(scene.MaxHealth() == 110.0f);
    (void)scene.Apply(3.0f);
    // 둘 다 새 레벨로 센다.
    CHECK(scene.MaxHealth() == 160.0f);
}

TEST(AbilityEffectStack_DurationPolicies) {
    struct Expected {
        EffectStackDuration policy;
        float remaining;
        bool changes;
    };
    // 5초짜리에 2초 뒤 한 번 더 쌓는다.
    const Expected cases[] = {{EffectStackDuration::Refresh, 5.0f, true},
                              {EffectStackDuration::Keep, 3.0f, false},
                              {EffectStackDuration::Extend, 8.0f, true}};
    for (const Expected& expected : cases) {
        ActiveScene scene;
        MakeStacking(scene, 5.0f).stackDuration = expected.policy;
        const auto applied = scene.Apply();
        scene.Advance(2.0);
        EffectEvents events;
        const AbilityWatchHandle watch = scene.Record(scene.target, events);
        (void)scene.Apply();
        CHECK(scene.Target().EffectRemaining(applied.effect).Value() == expected.remaining);
        CHECK(events.CountOf(Kind::TimeChanged) == (expected.changes ? 1u : 0u));
        scene.Advance(expected.remaining - 0.5);
        CHECK(scene.Target().HasEffect(applied.effect));
        scene.Advance(0.5);
        CHECK(!scene.Target().HasEffect(applied.effect));
    }
}

TEST(AbilityEffectStack_ExtendingStopsAtTheMaximum) {
    ActiveScene scene;
    AbilityEffect& data = MakeStacking(scene, 5.0f);
    data.stackDuration = EffectStackDuration::Extend;
    data.stackExpiration = EffectStackExpiration::RemoveOneAndRefresh;
    scene.assets.Link<AbilityEffect>(scene.effect, data.maxDuration,
                                     scene.assets.Leveled(scene.effect, 7.0f));
    const auto applied = scene.Apply();
    (void)scene.Apply();
    CHECK(scene.Target().EffectRemaining(applied.effect).Value() == 7.0f);
    scene.Advance(7.0);
    // 하나를 뺀 뒤의 기간은 늘어난 전체가 아니라 효과의 기간이다.
    CHECK(scene.Target().EffectStackCount(applied.effect) == 1);
    CHECK(scene.Target().EffectRemaining(applied.effect).Value() == 5.0f);
}

TEST(AbilityEffectStack_PeriodPolicies) {
    for (const bool restarts : {true, false}) {
        ActiveScene scene;
        (void)scene.Change(scene.effect, "health", AttributeOp::Add, -1.0f);
        AbilityEffect& data = scene.MakeInfinite(scene.effect);
        data.stacking = EffectStacking::ByTarget;
        data.period.value = 1.0f;
        data.stackPeriod = restarts ? EffectStackPeriod::Restart : EffectStackPeriod::Keep;
        (void)scene.Apply();
        CHECK(scene.Health() == 99.0f);
        scene.Advance(0.5);
        (void)scene.Apply();
        // 다시 세면 붙을 때의 실행도 다시 한다. 둘이 쌓여 2씩이다.
        CHECK(scene.Health() == (restarts ? 97.0f : 99.0f));
        scene.Advance(0.5);
        CHECK(scene.Health() == 97.0f);
        scene.Advance(0.5);
        CHECK(scene.Health() == (restarts ? 95.0f : 97.0f));
    }
}

TEST(AbilityEffectStack_KeptPeriodTakesANewLengthLater) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -1.0f);
    AbilityEffect& data = scene.MakeInfinite(scene.effect);
    data.stacking = EffectStacking::ByTarget;
    data.scaleByStacks = false;
    data.period.value = 1.0f;
    data.executeOnApply = false;
    data.stackPeriod = EffectStackPeriod::Keep;
    (void)scene.Apply();
    scene.Advance(0.5);
    scene.assets.Edit(scene.effect).period.value = 0.25f;
    (void)scene.Apply();
    scene.Advance(0.25);
    CHECK(scene.Health() == 100.0f);
    // 1초의 것은 앞의 박자 그대로고 그 뒤는 1.25, 1.5초다.
    scene.Advance(0.25);
    CHECK(scene.Health() == 99.0f);
    scene.Advance(0.5);
    CHECK(scene.Health() == 97.0f);
}

TEST(AbilityEffectStack_ExpirationPolicies) {
    ActiveScene scene;
    AbilityEffect& data = MakeStacking(scene, 2.0f);
    data.stackExpiration = EffectStackExpiration::RemoveOneAndRefresh;
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.SetStackCount(2));
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto applied = scene.Apply(spec);
    events.count = 0;
    scene.Advance(2.5);
    CHECK(events.Took({Kind::StacksChanged, Kind::TimeChanged, Kind::DurationEnded}));
    CHECK(scene.MaxHealth() == 110.0f);
    // 새 기간은 끝난 때부터다.
    CHECK(scene.Target().EffectRemaining(applied.effect).Value() == 1.5f);
    scene.Advance(1.5);
    CHECK(events.Took({Kind::Removed}) && scene.Count() == 0);

    data.stackExpiration = EffectStackExpiration::Refresh;
    const auto kept = scene.Apply();
    events.count = 0;
    scene.Advance(6.5);
    CHECK(events.Took({Kind::TimeChanged, Kind::DurationEnded, Kind::TimeChanged,
                       Kind::DurationEnded, Kind::TimeChanged, Kind::DurationEnded}));
    CHECK(scene.Target().EffectStackCount(kept.effect) == 1);
    CHECK(scene.Target().EffectRemaining(kept.effect).Value() == 1.5f);
}

TEST(AbilityEffectStack_OverflowFillsToTheLimit) {
    ActiveScene scene;
    (void)MakeStacking(scene, 5.0f, 3);
    const ObjectHandle burst = scene.assets.Effect();
    (void)scene.Change(burst, "mana", AttributeOp::Add, -5.0f);
    scene.assets.Append<AbilityEffect>(scene.effect,
                                       scene.assets.Edit(scene.effect).overflowEffects, burst);
    AbilityEffectSpec two = scene.Spec();
    REQUIRE(two.SetStackCount(2));
    const auto applied = scene.Apply(two);
    CHECK(scene.Mana() == 50.0f);
    scene.Advance(1.0);
    (void)scene.Apply(two);
    // 넘침 효과는 한 번이고 기간은 새로 센다.
    CHECK(scene.Mana() == 45.0f);
    CHECK(scene.Target().EffectStackCount(applied.effect) == 3);
    CHECK(scene.Target().EffectRemaining(applied.effect).Value() == 5.0f);
    // 이미 한도여도 같다.
    (void)scene.Apply();
    CHECK(scene.Mana() == 40.0f && scene.MaxHealth() == 130.0f);

    // 처음부터 넘겨도 넘침이다.
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    AbilityEffectSpec many = scene.Spec();
    REQUIRE(many.SetStackCount(9));
    const auto full = scene.Apply(many);
    CHECK(scene.Mana() == 35.0f);
    CHECK(scene.Target().EffectStackCount(full.effect) == 3);
}

TEST(AbilityEffectStack_DeniedOverflowChangesNothing) {
    ActiveScene scene;
    MakeStacking(scene, 5.0f, 3).denyOverflow = true;
    AbilityEffectSpec two = scene.Spec();
    REQUIRE(two.SetStackCount(2));
    const auto applied = scene.Apply(two);
    scene.Advance(1.0);
    // 한도 아래에서 넘으면 한도까지는 채운다.
    CHECK(scene.Apply(two).outcome == AbilityEffectOutcome::Attached);
    CHECK(scene.Target().EffectStackCount(applied.effect) == 3);
    scene.Advance(1.0);
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto denied = scene.Apply();
    CHECK(denied.outcome == AbilityEffectOutcome::Refused);
    CHECK(denied.refusal == AbilityEffectRefusal::StackOverflow);
    CHECK(events.count == 0 && scene.MaxHealth() == 130.0f);
    CHECK(scene.Target().EffectRemaining(applied.effect).Value() == 4.0f);
}

TEST(AbilityEffectStack_ClearingOverflowRemovesEverything) {
    ActiveScene scene;
    AbilityEffect& data = MakeStacking(scene, 5.0f, 2);
    data.denyOverflow = true;
    data.clearOnOverflow = true;
    AbilityEffectSpec two = scene.Spec();
    REQUIRE(two.SetStackCount(2));
    (void)scene.Apply(two);
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::StackOverflow);
    CHECK(events.Took({Kind::Removed}));
    CHECK(events.seen[0].removal == AbilityEffectRemoval::Overflow);
    CHECK(scene.Count() == 0 && scene.MaxHealth() == 100.0f);
}

TEST(AbilityEffectStack_OverflowEffectKeepsTheSource) {
    ActiveScene scene;
    (void)MakeStacking(scene, 5.0f, 1);
    const ObjectHandle burst = scene.assets.Effect();
    const ObjectHandle amount = scene.assets.Sub<CallerMagnitude>(burst);
    scene.assets.Get<CallerMagnitude>(amount).name = scene.assets.Text("Damage");
    EffectModifier& modifier = scene.assets.Get<EffectModifier>(
        scene.assets.Modifier(burst, "mana", AttributeOp::Add, amount));
    scene.assets.AddTag(modifier.sourceTags.required, "Team");
    // 쓰는 쪽이 이번만 더한 태그도 넘침 효과에서는 원본의 태그다.
    scene.assets.AddTag(modifier.sourceTags.required, "State.Rooted");
    (void)scene.assets.Modifier(
        burst, "health", AttributeOp::Add,
        scene.assets.FromAttribute(burst, "mana", AttributeCaptureSide::Source, true));
    scene.assets.Append<AbilityEffect>(scene.effect,
                                       scene.assets.Edit(scene.effect).overflowEffects, burst);
    REQUIRE(scene.Source().AddLooseTag(scene.world.Tag("Team")));
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 7.0f));
    REQUIRE(scene.Target().SetAttributeBase(scene.keys.health, 20.0f));
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.SetCallerValue(scene.assets.Text("Damage"), -4.0f));
    REQUIRE(spec.AddAssetTag(scene.world.Tag("State.Rooted")));
    (void)scene.Apply(spec);
    // 원본의 태그는 처음 쏜 때의 것이다.
    REQUIRE(scene.Source().RemoveLooseTag(scene.world.Tag("Team")));
    AbilityLogs logs;
    (void)scene.Apply(spec);
    CHECK(scene.Mana() == 46.0f && scene.Health() == 27.0f);
    CHECK(logs.Took(0));
}

TEST(AbilityEffectStack_TagsFollowTheNewSpec) {
    ActiveScene scene;
    (void)MakeStacking(scene, 5.0f);
    const tags::TagId rooted = scene.world.Tag("State.Rooted");
    const tags::TagId team = scene.world.Tag("Team");
    const tags::TagId stunned = scene.world.Tag("State.Stunned");
    AbilityEffectSpec first = scene.Spec();
    REQUIRE(first.AddGrantedTag(rooted));
    REQUIRE(first.AddGrantedTag(team));
    AbilityEffectSpec second = scene.Spec();
    REQUIRE(second.AddGrantedTag(team));
    REQUIRE(second.AddGrantedTag(stunned));
    const auto applied = scene.Apply(first);
    uint32 teamChanges = 0;
    auto function = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.world.system, [&](const TagCountChange&) noexcept { ++teamChanges; });
    REQUIRE(function);
    auto watch = scene.Target().WatchTag(team, TagWatchKind::Count, Move(function.Value()));
    REQUIRE(watch);
    (void)scene.Apply(second);
    CHECK(scene.Target().TagCount(rooted) == 0 && scene.Target().TagCount(stunned) == 1);
    // 둘 다 준 태그는 사라졌다 생기지 않는다.
    CHECK(scene.Target().TagCount(team) == 1 && teamChanges == 0);
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(scene.Target().OwnedTags()->IsEmpty() && teamChanges == 1);
}

TEST(AbilityEffectStack_KeepsItsPlaceAmongOverrides) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "maxHealth", AttributeOp::Override, 200.0f);
    AbilityEffect& data = scene.MakeInfinite(scene.effect);
    data.stacking = EffectStacking::ByTarget;
    const ObjectHandle other = scene.assets.Effect();
    (void)scene.Change(other, "maxHealth", AttributeOp::Override, 300.0f);
    (void)scene.MakeInfinite(other);
    const auto first = scene.Apply();
    (void)scene.Apply(scene.SpecOf(other, scene.source));
    CHECK(scene.MaxHealth() == 200.0f);
    // 먼저 붙은 것이 이긴다. 쌓아도 자리를 잃지 않는다.
    (void)scene.Apply();
    CHECK(scene.MaxHealth() == 200.0f);
    REQUIRE(scene.Target().RemoveEffect(first.effect));
    CHECK(scene.MaxHealth() == 300.0f);
}

// 수치의 알림에서 또 쌓으면 안쪽 적용이 먼저 알린다. 알림의 수는 뒤로 가지 않는다.
TEST(AbilityEffectStack_NestedStackingReportsTheLatestCount) {
    ActiveScene scene;
    (void)MakeStacking(scene, 5.0f);
    const auto applied = scene.Apply();
    EffectEvents events;
    const AbilityWatchHandle record = scene.Record(scene.target, events);
    bool nested = false;
    auto function = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.world.system, [&](const AttributeChange&) noexcept {
            if (!nested) {
                nested = true;
                (void)scene.Apply(2.0f);
            }
        });
    REQUIRE(function);
    auto watch = scene.Target().WatchAttribute(scene.keys.maxHealth, Move(function.Value()));
    REQUIRE(watch);
    (void)scene.Apply();
    CHECK(events.Took(
        {Kind::StacksChanged, Kind::TimeChanged, Kind::Applied, Kind::TimeChanged, Kind::Applied}));
    CHECK(events.seen[0].oldStacks == 1 && events.seen[0].stacks == 3);
    CHECK(events.seen[2].stacks == 3 && events.seen[4].stacks == 3);
    CHECK(scene.Target().EffectStackCount(applied.effect) == 3 && scene.MaxHealth() == 130.0f);
}

// 에셋을 고쳐 다시 만든 사본이 쌓이면 기간과 주기가 생기거나 없어진다.
TEST(AbilityEffectStack_ChangedAssetChangesTheTimers) {
    ActiveScene scene;
    AbilityEffect& data = MakeStacking(scene, 5.0f);
    const auto state = scene.world.world->GetSubsystem<AbilityWorldSubsystem>()->State();
    const auto applied = scene.Apply();
    CHECK(scene.Target().EffectRemaining(applied.effect).Value() == 5.0f);
    CHECK(state->schedule.SlotCount() == 1 && scene.MaxHealth() == 110.0f);

    data.durationPolicy = EffectDurationPolicy::Infinite;
    data.period.value = 1.0f;
    data.executeOnApply = false;
    CHECK(scene.Apply().effect == applied.effect);
    CHECK(!scene.Target().EffectRemaining(applied.effect).HasValue());
    // 주기 효과가 되어 살아 있는 변경이 없다.
    CHECK(state->schedule.SlotCount() == 1 && scene.MaxHealth() == 100.0f);
    scene.Advance(1.0);
    CHECK(scene.MaxHealth() == 120.0f);

    data.durationPolicy = EffectDurationPolicy::Timed;
    data.period.value = 0.0f;
    CHECK(scene.Apply().effect == applied.effect);
    CHECK(scene.Target().EffectRemaining(applied.effect).Value() == 5.0f);
    CHECK(state->schedule.SlotCount() == 1 && scene.MaxHealth() == 150.0f);
    scene.Advance(5.0);
    CHECK(scene.Count() == 0 && state->schedule.SlotCount() == 0);
    CHECK(scene.MaxHealth() == 120.0f);
}

TEST(AbilityEffectStack_PartialRemovalKeepsTheTime) {
    ActiveScene scene;
    (void)MakeStacking(scene, 5.0f);
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.SetStackCount(3));
    const auto applied = scene.Apply(spec);
    scene.Advance(1.0);
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    AbilitySystemComponent& target = scene.Target();
    CHECK(target.RemoveEffect(applied.effect, 0).Error() == ErrorCode::InvalidArgument);
    REQUIRE(target.RemoveEffect(applied.effect, 2));
    CHECK(events.Took({Kind::StacksChanged}));
    CHECK(events.seen[0].oldStacks == 3 && events.seen[0].stacks == 1);
    CHECK(scene.MaxHealth() == 110.0f);
    CHECK(target.EffectRemaining(applied.effect).Value() == 4.0f);
    REQUIRE(target.RemoveEffect(applied.effect, 5));
    CHECK(events.Took({Kind::Removed}));
    CHECK(events.seen[0].removal == AbilityEffectRemoval::Removed);
    CHECK(target.RemoveEffect(applied.effect).Error() == ErrorCode::NotFound);
    CHECK(target.EffectStackCount(applied.effect) == 0);
}

// 할당에 실패하면 앞의 것이 그대로다.
TEST(AbilityEffectStack_AllocationFailureChangesNothing) {
    ActiveScene scene;
    // 다시 세기를 미뤘다는 로그가 화면에 나오지 않게 받아 둔다.
    AbilityLogs logs;
    (void)MakeStacking(scene, 5.0f);
    AbilityEffect& data = scene.assets.Edit(scene.effect);
    data.period.value = 0.0f;
    (void)scene.assets.Modifier(
        scene.effect, "mana", AttributeOp::Add,
        scene.assets.FromAttribute(scene.effect, "health", AttributeCaptureSide::Source));
    const tags::TagId rooted = scene.world.Tag("State.Rooted");
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.AddGrantedTag(rooted));
    const auto state = scene.world.world->GetSubsystem<AbilityWorldSubsystem>()->State();
    AbilityEffectHandle handle;
    // 처음 붙이기와 쌓기다.
    for (const uint32 stacks : {1u, 2u}) {
        const float maxHealth = scene.MaxHealth();
        const float mana = scene.Mana();
        usize attempt = 1;
        for (bool finished = false; !finished; ++attempt) {
            scene.world.memory.FailOnAttempt(attempt);
            const auto applied = scene.Target().ApplyEffect(spec);
            scene.world.memory.DisableFailure();
            finished = applied.IsOk();
            if (finished) {
                handle = applied.Value().effect;
                break;
            }

            CHECK(applied.Error() == ErrorCode::OutOfMemory);
            CHECK(scene.Count() == stacks - 1);
            CHECK(scene.Target().TagCount(rooted) == stacks - 1);
            CHECK(state->schedule.SlotCount() == stacks - 1);
            REQUIRE(scene.world.State(scene.target).Settle());
            CHECK(scene.MaxHealth() == maxHealth && scene.Mana() == mana);
        }

        CHECK(attempt > 5);
        // 붙인 뒤에 다시 세는 일이 실패했으면 다음에 센다.
        REQUIRE(scene.world.State(scene.target).Settle());
        CHECK(scene.Target().EffectStackCount(handle) == stacks);
        CHECK(scene.MaxHealth() == 100.0f + 10.0f * static_cast<float>(stacks));
        CHECK(scene.Mana() == 50.0f + 100.0f * static_cast<float>(stacks));
    }

    REQUIRE(scene.Target().RemoveEffect(handle));
    CHECK(scene.MaxHealth() == 100.0f && scene.Mana() == 50.0f);
    CHECK(state->schedule.SlotCount() == 0);
}

} // namespace ability_effect_stack_tests_file

} // namespace rocks::test
