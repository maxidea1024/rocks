#include "../Private/AbilityWorldState.h"
#include "AbilityActiveTestSupport.h"

#include <Platform/PlatformMath.h>

// 붙은 효과의 살아 있는 크기, 조건, 지우기와 알림이다(Docs/Design/Abilities 4.5–4.7절).
namespace rocks::test {

namespace ability_effect_live_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::ActiveScene;
using ability_test::EffectEvents;
using ability_test::TestVitalsSet;
using Kind = AbilityEffectEventKind;

// 원본이나 대상의 마나만큼 최대 체력을 올리는 끝없는 효과다.
void MakeLive(ActiveScene& scene, AttributeCaptureSide side, bool snapshot = false) noexcept {
    (void)scene.assets.Modifier(scene.effect, "maxHealth", AttributeOp::Add,
                                scene.assets.FromAttribute(scene.effect, "mana", side, snapshot));
    (void)scene.MakeInfinite(scene.effect);
}

} // namespace

TEST(AbilityEffectLive_FollowsTheSource) {
    ActiveScene scene;
    MakeLive(scene, AttributeCaptureSide::Source);
    const auto applied = scene.Apply();
    CHECK(scene.MaxHealth() == 150.0f);
    uint32 changes = 0;
    auto function = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.world.system, [&](const AttributeChange&) noexcept { ++changes; });
    REQUIRE(function);
    auto watch = scene.Target().WatchAttribute(scene.keys.maxHealth, Move(function.Value()));
    REQUIRE(watch);
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 20.0f));
    CHECK(scene.MaxHealth() == 120.0f && changes == 1);
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(scene.MaxHealth() == 100.0f && changes == 2);
    // 지운 뒤에는 끈이 없다.
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 30.0f));
    CHECK(scene.MaxHealth() == 100.0f && changes == 2);
}

TEST(AbilityEffectLive_SnapshotDoesNotFollow) {
    ActiveScene scene;
    MakeLive(scene, AttributeCaptureSide::Source, true);
    (void)scene.Apply();
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 20.0f));
    CHECK(scene.MaxHealth() == 150.0f);
}

TEST(AbilityEffectLive_KeepsTheLastValueOfALeavingSource) {
    ActiveScene scene;
    MakeLive(scene, AttributeCaptureSide::Source);
    // 원본의 마나에 버프가 있다. 원본이 떠나도 그 몫이 남는다.
    const ObjectHandle buff = scene.assets.Effect();
    (void)scene.Change(buff, "mana", AttributeOp::Add, 25.0f);
    (void)scene.MakeInfinite(buff);
    REQUIRE(scene.Source().ApplyEffect(scene.SpecOf(buff, scene.source)));
    const auto applied = scene.Apply();
    CHECK(scene.MaxHealth() == 175.0f);
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.source, events);
    REQUIRE(scene.world.world->DestroyComponent(scene.source));
    scene.Advance(0.25);
    CHECK(events.Took({Kind::Removed}));
    CHECK(events.seen[0].removal == AbilityEffectRemoval::ComponentLeft);
    CHECK(scene.MaxHealth() == 175.0f);
    // 다시 셈해도 같다.
    REQUIRE(scene.Target().SetEffectLevel(applied.effect, 2.0f));
    CHECK(scene.MaxHealth() == 175.0f);
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(scene.MaxHealth() == 100.0f);
}

TEST(AbilityEffectLive_LeavingTargetLetsGoOfTheSource) {
    ActiveScene scene;
    MakeLive(scene, AttributeCaptureSide::Source);
    (void)scene.Apply();
    REQUIRE(scene.world.world->DestroyComponent(scene.target));
    scene.Advance(0.25);
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 20.0f));
    CHECK(scene.world.Current(scene.source, scene.keys.mana) == 20.0f);
}

TEST(AbilityEffectLive_CalculationFailureKeepsTheMagnitude) {
    ActiveScene scene;
    AbilityLogs logs;
    (void)scene.assets.Modifier(
        scene.effect, "maxHealth", AttributeOp::MultiplyCompound,
        scene.assets.FromAttribute(scene.effect, "mana", AttributeCaptureSide::Source));
    scene.MakeInfinite(scene.effect).stacking = EffectStacking::ByTarget;
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 2.0f));
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.SetStackCount(3));
    (void)scene.Apply(spec);
    CHECK(scene.MaxHealth() == 800.0f);
    // 세제곱이 실수에 담기지 않는다. 이어지는 동안 한 번만 알린다.
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 1.0e20f));
    CHECK(scene.MaxHealth() == 800.0f && logs.Took(1, 0, "not finite"));
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 2.0e20f));
    CHECK(scene.MaxHealth() == 800.0f && logs.Took(0));
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 3.0f));
    CHECK(scene.MaxHealth() == 2700.0f && logs.Took(0));
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 1.0e20f));
    CHECK(logs.Took(1));
}

TEST(AbilityEffectLive_LevelAndCallerValueCanBeChanged) {
    ActiveScene scene;
    const Name name = scene.assets.Text("Amount");
    const ObjectHandle amount = scene.assets.Sub<CallerMagnitude>(scene.effect);
    CallerMagnitude& caller = scene.assets.Get<CallerMagnitude>(amount);
    caller.name = name;
    caller.optional = true;
    caller.fallback = 5.0f;
    (void)scene.assets.Modifier(scene.effect, "maxHealth", AttributeOp::Multiply, amount);
    (void)scene.MakeInfinite(scene.effect);
    const auto applied = scene.Apply();
    AbilitySystemComponent& target = scene.Target();
    CHECK(scene.MaxHealth() == 500.0f);
    REQUIRE(target.SetEffectCallerValue(applied.effect, name, 2.0f));
    CHECK(scene.MaxHealth() == 200.0f);
    CHECK(target.SetEffectCallerValue(applied.effect, Name{}, 2.0f).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(target.SetEffectCallerValue(applied.effect, tags::TagId{}, 2.0f).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        target.SetEffectCallerValue(applied.effect, name, platform::PlatformMath::QuietNaN<float>())
            .Error() == ErrorCode::InvalidArgument);
    CHECK(
        target.SetEffectLevel(applied.effect, platform::PlatformMath::QuietNaN<float>()).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(scene.MaxHealth() == 200.0f);
    const AbilityEffectHandle missing{scene.target, 99};
    CHECK(target.SetEffectLevel(missing, 1.0f).Error() == ErrorCode::NotFound);
    CHECK(target.SetEffectCallerValue(missing, name, 1.0f).Error() == ErrorCode::NotFound);
}

TEST(AbilityEffectLive_FailedChangeIsUndone) {
    ActiveScene scene;
    AbilityLogs logs;
    const Name name = scene.assets.Text("Amount");
    const ObjectHandle amount = scene.assets.Sub<CallerMagnitude>(scene.effect);
    CallerMagnitude& caller = scene.assets.Get<CallerMagnitude>(amount);
    caller.name = name;
    caller.optional = true;
    caller.fallback = 2.0f;
    (void)scene.assets.Modifier(scene.effect, "maxHealth", AttributeOp::MultiplyCompound, amount);
    scene.MakeInfinite(scene.effect).stacking = EffectStacking::ByTarget;
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.SetStackCount(3));
    const auto applied = scene.Apply(spec);
    CHECK(scene.MaxHealth() == 800.0f);
    CHECK(scene.Target().SetEffectCallerValue(applied.effect, name, 1.0e20f).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Took(1));
    CHECK(scene.MaxHealth() == 800.0f);
    // 넣지 않았던 것으로 돌아갔다.
    REQUIRE(scene.Target().RemoveEffect(applied.effect, 1));
    CHECK(scene.MaxHealth() == 400.0f && logs.Took(0));
}

TEST(AbilityEffectLive_HearsAttributesThatAppearLater) {
    ActiveScene scene;
    AbilityLogs logs;
    (void)scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 50.0f);
    MakeLive(scene, AttributeCaptureSide::Target);
    const ObjectHandle late = scene.world.Make();
    AbilitySystemComponent& abilities = scene.world.Abilities(late);
    const auto applied = abilities.ApplyEffect(scene.Spec());
    REQUIRE(applied);
    CHECK(applied.Value().outcome == AbilityEffectOutcome::Attached);
    CHECK(applied.Value().skippedModifiers == 2);
    REQUIRE(abilities.AddAttributeSet<TestVitalsSet>());
    // 100 + 50 + 대상의 마나 50
    CHECK(scene.world.Current(late, scene.keys.maxHealth) == 200.0f);
    REQUIRE(abilities.SetAttributeBase(scene.keys.mana, 10.0f));
    CHECK(scene.world.Current(late, scene.keys.maxHealth) == 160.0f);
    // 떼었다 다시 붙여도 듣는다.
    REQUIRE(abilities.RemoveAttributeSet(TypeIdOf<TestVitalsSet>()));
    REQUIRE(abilities.AddAttributeSet<TestVitalsSet>());
    CHECK(scene.world.Current(late, scene.keys.maxHealth) == 200.0f);
    REQUIRE(abilities.RemoveEffect(applied.Value().effect));
    CHECK(scene.world.Current(late, scene.keys.maxHealth) == 100.0f);
    CHECK(logs.Took(0));
}

// 묶음이 생겼을 때 셈하지 못한 변경도 셈할 수 있게 되면 붙는다.
TEST(AbilityEffectLive_GivesAChangeOnceItsCallerValueIsSet) {
    ActiveScene scene;
    AbilityLogs logs;
    const Name name = scene.assets.Text("Amount");
    const ObjectHandle amount = scene.assets.Sub<CallerMagnitude>(scene.effect);
    scene.assets.Get<CallerMagnitude>(amount).name = name;
    (void)scene.assets.Modifier(scene.effect, "maxHealth", AttributeOp::Add, amount);
    (void)scene.MakeInfinite(scene.effect);
    const ObjectHandle late = scene.world.Make();
    AbilitySystemComponent& abilities = scene.world.Abilities(late);
    const auto applied = abilities.ApplyEffect(scene.Spec());
    REQUIRE(applied);
    CHECK(applied.Value().skippedModifiers == 1 && logs.Took(0));
    REQUIRE(abilities.AddAttributeSet<TestVitalsSet>());
    CHECK(scene.world.Current(late, scene.keys.maxHealth) == 100.0f && logs.Took(1));
    REQUIRE(abilities.SetEffectCallerValue(applied.Value().effect, name, 5.0f));
    CHECK(scene.world.Current(late, scene.keys.maxHealth) == 105.0f && logs.Took(0));
    REQUIRE(abilities.RemoveEffect(applied.Value().effect));
    CHECK(scene.world.Current(late, scene.keys.maxHealth) == 100.0f);
}

TEST(AbilityEffectLive_GivesAChangeOnceItsSourceAllows) {
    ActiveScene scene;
    AbilityLogs logs;
    (void)scene.assets.Modifier(
        scene.effect, "maxHealth", AttributeOp::MultiplyCompound,
        scene.assets.FromAttribute(scene.effect, "mana", AttributeCaptureSide::Source));
    scene.MakeInfinite(scene.effect).stacking = EffectStacking::ByTarget;
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 1.0e20f));
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.SetStackCount(3));
    const ObjectHandle late = scene.world.Make();
    AbilitySystemComponent& abilities = scene.world.Abilities(late);
    REQUIRE(abilities.ApplyEffect(spec));
    (void)logs.Took(0);
    REQUIRE(abilities.AddAttributeSet<TestVitalsSet>());
    CHECK(scene.world.Current(late, scene.keys.maxHealth) == 100.0f);
    CHECK(logs.Took(1, 0, "not finite"));
    // 원본이 바뀌어 다시 세는 가운데 셈할 수 있게 된다.
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 2.0f));
    CHECK(scene.world.Current(late, scene.keys.maxHealth) == 800.0f && logs.Took(0));
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 1.0f));
    CHECK(scene.world.Current(late, scene.keys.maxHealth) == 100.0f);
}

// 실행 가운데 그 효과를 지워도 이번 실행은 끝까지 한다.
TEST(AbilityEffectLive_HookMayRemoveTheRunningEffect) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -1.0f);
    (void)scene.Change(scene.effect, "mana", AttributeOp::Add, -1.0f);
    AbilityEffect& data = scene.MakeInfinite(scene.effect);
    data.period.value = 1.0f;
    data.executeOnApply = false;
    TestVitalsSet& vitals = scene.world.Attached<TestVitalsSet>(scene.target);
    vitals.hookData = &scene;
    vitals.allowHook = [](TestVitalsSet& set, AttributeExecution& execution) {
        ActiveScene& owner = *static_cast<ActiveScene*>(set.hookData);
        (void)owner.Target().RemoveEffect(execution.effect);
        return true;
    };
    (void)scene.Apply();
    scene.Advance(3.0);
    CHECK(scene.Health() == 99.0f && scene.Mana() == 49.0f && scene.Count() == 0);
}

// 태그의 수가 넘치면 붙은 것이 없다.
TEST(AbilityEffectLive_TagOverflowChangesNothing) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 10.0f);
    (void)scene.MakeInfinite(scene.effect);
    const tags::TagId rooted = scene.world.Tag("State.Rooted");
    const uint32 most = NumericLimits<uint32>::Max();
    REQUIRE(scene.Target().AddLooseTag(rooted, most));
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.AddGrantedTag(rooted));
    CHECK(scene.Target().ApplyEffect(spec).Error() == ErrorCode::Overflow);
    CHECK(scene.Count() == 0 && scene.Target().TagCount(rooted) == most);
    CHECK(scene.MaxHealth() == 100.0f);
}

TEST(AbilityEffectLive_ConditionsFollowTheTags) {
    ActiveScene scene;
    scene.assets.AddTag(
        scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 50.0f).targetTags.required,
        "State.Rooted");
    (void)scene.MakeInfinite(scene.effect);
    const auto applied = scene.Apply();
    const tags::TagId rooted = scene.world.Tag("State.Rooted");
    CHECK(scene.MaxHealth() == 100.0f);
    float seen = 0.0f;
    auto function = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.world.system, [&](const TagCountChange&) noexcept { seen = scene.MaxHealth(); });
    REQUIRE(function);
    auto watch = scene.Target().WatchTag(rooted, TagWatchKind::Presence, Move(function.Value()));
    REQUIRE(watch);
    REQUIRE(scene.Target().AddLooseTag(rooted));
    // 태그를 알릴 때 수치는 이미 새 값이다.
    CHECK(scene.MaxHealth() == 150.0f && seen == 150.0f);
    REQUIRE(scene.Target().RemoveLooseTag(rooted));
    CHECK(scene.MaxHealth() == 100.0f && seen == 100.0f);

    // 효과가 주는 태그도 같다.
    const ObjectHandle root = scene.assets.Effect();
    (void)scene.MakeInfinite(root);
    AbilityEffectSpec granting = scene.SpecOf(root, scene.source);
    REQUIRE(granting.AddGrantedTag(rooted));
    const auto rooting = scene.Apply(granting);
    CHECK(scene.MaxHealth() == 150.0f);
    REQUIRE(scene.Target().RemoveEffect(rooting.effect));
    CHECK(scene.MaxHealth() == 100.0f);
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
}

// 감시자들이 끝없이 부르면 남은 알림은 버리지만 조건은 맞아 있다.
TEST(AbilityEffectLive_DroppedNotificationsKeepConditionsRight) {
    ActiveScene scene;
    AbilityLogs logs;
    scene.assets.AddTag(
        scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 50.0f).targetTags.required,
        "State.Rooted");
    (void)scene.MakeInfinite(scene.effect);
    (void)scene.Apply();
    const tags::TagId rooted = scene.world.Tag("State.Rooted");
    auto function = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.world.system, [&](const TagCountChange& change) noexcept {
            CHECK((change.now != 0 ? scene.Target().RemoveLooseTag(rooted)
                                   : scene.Target().AddLooseTag(rooted)));
        });
    REQUIRE(function);
    auto watch = scene.Target().WatchTag(rooted, TagWatchKind::Presence, Move(function.Value()));
    REQUIRE(watch);
    REQUIRE(scene.Target().AddLooseTag(rooted));
    CHECK(logs.Took(1, 0, "the remaining notifications are dropped"));
    CHECK(scene.MaxHealth() == (scene.Target().TagCount(rooted) != 0 ? 150.0f : 100.0f));
}

TEST(AbilityEffectLive_WatcherMayRemoveOtherEffects) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 10.0f);
    (void)scene.MakeInfinite(scene.effect);
    const auto first = scene.Apply();
    const auto second = scene.Apply();
    const auto third = scene.Apply();
    usize seen = 0;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::Removed && event.effect == second.effect) {
                CHECK(!scene.Target().HasEffect(second.effect));
                CHECK(scene.Target().RemoveEffect(first.effect));
                CHECK(scene.Target().RemoveEffect(second.effect).Error() == ErrorCode::NotFound);
                seen = scene.Count();
            }
        });
    REQUIRE(scene.Target().RemoveEffect(second.effect));
    CHECK(seen == 1 && scene.Count() == 1);
    CHECK(scene.Target().HasEffect(third.effect) && scene.MaxHealth() == 110.0f);
}

TEST(AbilityEffectLive_WatchesOneEffect) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 10.0f);
    (void)scene.MakeInfinite(scene.effect);
    const auto first = scene.Apply();
    const auto second = scene.Apply();
    EffectEvents events;
    const auto record = [&events](const AbilityEffectEvent& event) noexcept { events.Add(event); };
    auto watch = scene.Target().WatchEffect(first.effect, scene.Watcher(record));
    REQUIRE(watch);
    REQUIRE(scene.Target().RemoveEffect(second.effect));
    CHECK(events.count == 0);
    REQUIRE(scene.Target().RemoveEffect(first.effect));
    CHECK(events.Took({Kind::Removed}));
    // 마지막 알림 뒤에 스스로 풀렸다.
    CHECK(!watch.Value().IsValid());
    CHECK(scene.Target().WatchEffect(first.effect, scene.Watcher(record)).Error() ==
          ErrorCode::NotFound);
    CHECK(scene.Target().WatchEffects({}).Error() == ErrorCode::InvalidArgument);

    // 다른 컴포넌트에서는 같은 번호라도 그 효과가 아니다.
    const auto third = scene.Apply();
    REQUIRE(scene.Source().ApplyEffect(scene.Spec()));
    CHECK(!scene.Source().HasEffect(third.effect));
    CHECK(scene.Source().RemoveEffect(third.effect).Error() == ErrorCode::NotFound);
}

TEST(AbilityEffectLive_CycleKeepsTheMagnitude) {
    ActiveScene scene;
    AbilityLogs logs;
    // 자기 최대 체력만큼 자기 최대 체력을 올린다.
    (void)scene.assets.Modifier(
        scene.effect, "maxHealth", AttributeOp::Add,
        scene.assets.FromAttribute(scene.effect, "maxHealth", AttributeCaptureSide::Target));
    (void)scene.MakeInfinite(scene.effect);
    (void)scene.Apply();
    CHECK(scene.MaxHealth() == 200.0f);
    CHECK(logs.Took(1, 0, "in a cycle"));
}

} // namespace ability_effect_live_tests_file

} // namespace rocks::test
