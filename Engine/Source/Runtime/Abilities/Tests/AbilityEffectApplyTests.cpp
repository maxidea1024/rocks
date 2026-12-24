#include "AbilityActiveTestSupport.h"

#include <Abilities/AttributeCause.h>
#include <Abilities/AttributeExecution.h>
#include <Platform/PlatformMath.h>

// 효과의 적용과 실행이다(Docs/Design/Abilities 4.1·4.2절).
namespace rocks::test {

namespace ability_effect_apply_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::ActiveScene;
using ability_test::EffectEvents;
using ability_test::TestVitalsSet;
using Kind = AbilityEffectEventKind;

} // namespace

TEST(AbilityEffectApply_InstantChangesTheBase) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -25.0f);
    (void)scene.Change(scene.effect, "mana", AttributeOp::Multiply, 0.5f);
    EffectEvents target;
    EffectEvents source;
    const AbilityWatchHandle watchTarget = scene.Record(scene.target, target);
    const AbilityWatchHandle watchSource = scene.Record(scene.source, source);
    const auto applied = scene.Source().ApplyEffectTo(scene.target, scene.Spec());
    REQUIRE(applied);
    CHECK(applied.Value().outcome == AbilityEffectOutcome::Executed);
    CHECK(applied.Value().effect.IsNull() && applied.Value().skippedModifiers == 0);
    CHECK(scene.world.Base(scene.target, scene.keys.health) == 75.0f && scene.Health() == 75.0f);
    CHECK(scene.Mana() == 25.0f);
    // 원본은 그대로다.
    CHECK(scene.world.Current(scene.source, scene.keys.health) == 100.0f);
    CHECK(target.Took({Kind::Executed, Kind::Applied}));
    CHECK(source.Took({Kind::AppliedToTarget}));
    CHECK(source.seen[0].target == scene.target);
    CHECK(scene.Count() == 0);
}

TEST(AbilityEffectApply_ToItselfTellsBothSides) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -10.0f);
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.source, events);
    REQUIRE(scene.Source().ApplyEffect(scene.Spec()));
    CHECK(events.Took({Kind::Executed, Kind::Applied, Kind::AppliedToTarget}));
}

TEST(AbilityEffectApply_OneSpecServesManyTargets) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -10.0f);
    const AbilityEffectSpec spec = scene.Spec();
    (void)scene.Apply(spec);
    (void)scene.Apply(spec);
    REQUIRE(scene.Source().ApplyEffect(spec));
    CHECK(scene.Health() == 80.0f);
    CHECK(scene.world.Current(scene.source, scene.keys.health) == 90.0f);
}

TEST(AbilityEffectApply_ChangeNamesTheEffectThatCausedIt) {
    ActiveScene scene;
    const ObjectHandle owner = scene.world.Spawn();
    REQUIRE(scene.Source().SetActors(owner, {}));
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -10.0f);
    Optional<AttributeCause> cause;
    uint32 changes = 0;
    auto function = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.world.system, [&](const AttributeChange& change) noexcept {
            cause = change.cause;
            ++changes;
        });
    REQUIRE(function);
    auto watch = scene.Target().WatchAttribute(scene.keys.health, Move(function.Value()));
    REQUIRE(watch);
    const AbilityEffectSpec spec = scene.Spec();
    (void)scene.Apply(spec);
    REQUIRE(changes == 1 && cause.HasValue());
    CHECK(cause.Value().asset == spec.Effect().asset);
    CHECK(cause.Value().effect.IsNull());
    CHECK(cause.Value().instigator == owner);
    CHECK(cause.Value().sourceComponent == scene.source);

    // 코드가 바꾼 것에는 없다.
    REQUIRE(scene.Target().SetAttributeBase(scene.keys.health, 50.0f));
    CHECK(changes == 2 && !cause.HasValue());

    // 살아 있는 변경도 바탕값을 바꾸지 않으므로 없다.
    const ObjectHandle buff = scene.assets.Effect();
    (void)scene.MakeInfinite(buff);
    (void)scene.Change(buff, "health", AttributeOp::Add, 5.0f);
    const auto applied = scene.Apply(scene.SpecOf(buff, scene.source));
    CHECK(changes == 3 && !cause.HasValue());

    // 주기 효과는 자기 handle을 넣는다.
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    scene.assets.Edit(buff).period.value = 1.0f;
    const auto periodic = scene.Apply(scene.SpecOf(buff, scene.source));
    REQUIRE(cause.HasValue());
    CHECK(cause.Value().effect == periodic.effect && !periodic.effect.IsNull());
}

TEST(AbilityEffectApply_HooksSeeTheExecution) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -150.0f);
    (void)scene.Change(scene.effect, "mana", AttributeOp::Add, -10.0f);
    TestVitalsSet& set = scene.world.Attached<TestVitalsSet>(scene.target);
    struct Seen {
        float magnitude = 0.0f;
        float old = 0.0f;
        float now = 0.0f;
        float level = 0.0f;
    } seen;
    set.hookData = &seen;
    // 마나는 막고 체력의 크기는 줄인다.
    set.allowHook = [](TestVitalsSet& vitals, AttributeExecution& execution) noexcept {
        execution.magnitude -= 1.0f;
        return vitals.Is(execution.attribute, vitals.health);
    };
    set.executedHook = [](TestVitalsSet& vitals, const AttributeExecution& execution) noexcept {
        *static_cast<Seen*>(vitals.hookData) =
            Seen{execution.magnitude, execution.old, execution.now, execution.level};
    };
    (void)scene.Apply(3.0f);
    CHECK(set.executions == 1);
    CHECK(seen.magnitude == -151.0f && seen.old == 100.0f && seen.now == 0.0f);
    CHECK(seen.level == 3.0f);
    CHECK(scene.Health() == 0.0f && scene.Mana() == 50.0f);

    AbilityLogs logs;
    set.allowHook = [](TestVitalsSet&, AttributeExecution& execution) noexcept {
        execution.magnitude = platform::PlatformMath::QuietNaN<float>();
        return true;
    };
    (void)scene.Apply();
    CHECK(set.executions == 1 && scene.Mana() == 50.0f);
    CHECK(logs.Took(2, 0, "not finite"));
}

// 받은 피해를 체력으로 옮기는 묶음의 일이다. 알림은 모든 변경이 끝난 뒤에 간다.
TEST(AbilityEffectApply_HookCanMoveTheChange) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "mana", AttributeOp::Add, 30.0f);
    (void)scene.Change(scene.effect, "maxHealth", AttributeOp::Add, 100.0f);
    TestVitalsSet& set = scene.world.Attached<TestVitalsSet>(scene.target);
    set.executedHook = [](TestVitalsSet& vitals, const AttributeExecution& execution) noexcept {
        if (vitals.Is(execution.attribute, vitals.mana)) {
            AbilitySystemComponent& abilities = *vitals.AbilitySystem();
            CHECK(abilities.SetAttributeBase(vitals.KeyOf(vitals.mana), execution.old));
            CHECK(abilities.ApplyToAttribute(vitals.KeyOf(vitals.health), AttributeOp::Add,
                                             execution.old - execution.now));
        }
    };
    float seenMax = 0.0f;
    auto function = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.world.system, [&](const AttributeChange&) noexcept { seenMax = scene.MaxHealth(); });
    REQUIRE(function);
    auto watch = scene.Target().WatchAttribute(scene.keys.health, Move(function.Value()));
    REQUIRE(watch);
    (void)scene.Apply();
    CHECK(scene.Mana() == 50.0f && scene.Health() == 70.0f);
    CHECK(seenMax == 200.0f);
}

TEST(AbilityEffectApply_SkipsMissingAttributes) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -10.0f);
    const ObjectHandle empty = scene.world.Make();
    const auto applied = scene.world.Abilities(empty).ApplyEffect(scene.Spec());
    REQUIRE(applied);
    CHECK(applied.Value().outcome == AbilityEffectOutcome::Executed);
    CHECK(applied.Value().skippedModifiers == 1);
}

TEST(AbilityEffectApply_ConditionsDecideEachModifier) {
    ActiveScene scene;
    scene.assets.AddTag(
        scene.Change(scene.effect, "health", AttributeOp::Add, -10.0f).targetTags.required,
        "State.Rooted");
    scene.assets.AddTag(
        scene.Change(scene.effect, "mana", AttributeOp::Add, -10.0f).sourceTags.required, "Team");
    (void)scene.Apply();
    CHECK(scene.Health() == 100.0f && scene.Mana() == 50.0f);
    REQUIRE(scene.Target().AddLooseTag(scene.world.Tag("State.Rooted")));
    (void)scene.Apply();
    CHECK(scene.Health() == 90.0f && scene.Mana() == 50.0f);
    REQUIRE(scene.Source().AddLooseTag(scene.world.Tag("Team")));
    (void)scene.Apply();
    CHECK(scene.Health() == 80.0f && scene.Mana() == 40.0f);
}

TEST(AbilityEffectApply_RefusesWhatItCannotCalculate) {
    ActiveScene scene;
    AbilityLogs logs;
    const ObjectHandle magnitude = scene.assets.Sub<CallerMagnitude>(scene.effect);
    scene.assets.Get<CallerMagnitude>(magnitude).name = scene.assets.Text("Damage");
    (void)scene.Change(scene.effect, "mana", AttributeOp::Add, -10.0f);
    (void)scene.assets.Modifier(scene.effect, "health", AttributeOp::Add, magnitude);
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    const auto instant = scene.Apply();
    CHECK(instant.outcome == AbilityEffectOutcome::Refused);
    CHECK(instant.refusal == AbilityEffectRefusal::InvalidMagnitude);
    CHECK(logs.Took(1, 0, "the caller did not set its value"));

    // 대상의 마나만큼 붙어 있는 효과다.
    const ObjectHandle timed = scene.assets.Effect();
    AbilityEffect& data = scene.MakeInfinite(timed);
    data.durationPolicy = EffectDurationPolicy::Timed;
    scene.assets.Link<AbilityEffect>(
        timed, data.duration,
        scene.assets.FromAttribute(timed, "mana", AttributeCaptureSide::Target));
    REQUIRE(scene.Target().SetAttributeBase(scene.keys.mana, 0.0f));
    const auto refused = scene.Apply(scene.SpecOf(timed, scene.source));
    CHECK(refused.outcome == AbilityEffectOutcome::Refused);
    CHECK(refused.refusal == AbilityEffectRefusal::InvalidDuration);
    CHECK(logs.Took(1, 0, "at least one millisecond"));
    CHECK(events.count == 0 && scene.Count() == 0 && scene.Health() == 100.0f);

    REQUIRE(scene.Target().SetAttributeBase(scene.keys.mana, 4.0f));
    const auto accepted = scene.Apply(scene.SpecOf(timed, scene.source));
    CHECK(accepted.outcome == AbilityEffectOutcome::Attached);
    CHECK(scene.Target().EffectRemaining(accepted.effect).Value() == 4.0f);
}

TEST(AbilityEffectApply_MisuseIsAnError) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -10.0f);
    const AbilityEffectSpec spec = scene.Spec();
    {
        AbilityScene editor(WorldKind::Editor);
        REQUIRE(editor.Ready());
        CHECK(editor.Abilities(editor.Make()).ApplyEffect(spec).Error() == ErrorCode::NotReady);
    }

    {
        AbilityScene other;
        REQUIRE(other.Ready());
        CHECK(other.Abilities(other.Make()).ApplyEffect(spec).Error() ==
              ErrorCode::InvalidArgument);
    }

    AbilityScene tagless(WorldKind::Game, false);
    REQUIRE(tagless.Ready());
    AbilitySystemComponent& plain = tagless.Abilities(tagless.MakeWith<TestVitalsSet>());
    const ObjectHandle buff = scene.assets.Effect();
    (void)scene.MakeInfinite(buff);
    AbilityEffectSpec granting = scene.SpecOf(buff, scene.source);
    REQUIRE(granting.AddGrantedTag(scene.world.Tag("Team")));
    CHECK(plain.ApplyEffect(granting).Error() == ErrorCode::Unsupported);
    CHECK(plain.ApplyEffect(spec).IsOk());

    REQUIRE(scene.world.world->DestroyComponent(scene.target));
    scene.Advance(0.25);
    CHECK(scene.Source().ApplyEffectTo(scene.target, spec).Error() == ErrorCode::NotFound);
}

TEST(AbilityEffectApply_BusyWhileAttributesAreCalculated) {
    ActiveScene scene;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -10.0f);
    const AbilityEffectSpec spec = scene.Spec();
    TestVitalsSet& set = scene.world.Attached<TestVitalsSet>(scene.target);
    struct Probe {
        const AbilityEffectSpec* spec = nullptr;
        ErrorCode error = ErrorCode::None;
    } probe{&spec};
    set.hookData = &probe;
    set.clampHook = [](const TestVitalsSet& vitals, const AttributeKey&) noexcept {
        Probe& data = *static_cast<Probe*>(vitals.hookData);
        data.error = vitals.AbilitySystem()->ApplyEffect(*data.spec).Error();
    };
    REQUIRE(scene.Target().SetAttributeBase(scene.keys.mana, 1.0f));
    set.clampHook = nullptr;
    CHECK(probe.error == ErrorCode::Busy);
    CHECK(scene.Health() == 100.0f);
}

TEST(AbilityEffectApply_StopsEffectsThatCallEachOther) {
    ActiveScene scene;
    AbilityLogs logs;
    (void)scene.Change(scene.effect, "health", AttributeOp::Add, -1.0f);
    const AbilityEffectSpec spec = scene.Spec();
    uint32 refused = 0;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            if (event.kind == Kind::Executed) {
                const AbilityEffectApplied applied = scene.Apply(spec);
                refused += applied.refusal == AbilityEffectRefusal::TooDeep ? 1u : 0u;
            }
        });
    (void)scene.Apply(spec);
    // 열여섯 번째 안에서 부른 것이 거절된다.
    CHECK(scene.Health() == 84.0f && refused == 1);
    CHECK(logs.Took(1, 0, "more than 16 levels deep"));
    // 깊이는 되돌아왔다.
    (void)scene.Apply(spec);
    CHECK(scene.Health() == 68.0f);
    CHECK(logs.Took(1));
}

} // namespace ability_effect_apply_tests_file

} // namespace rocks::test
