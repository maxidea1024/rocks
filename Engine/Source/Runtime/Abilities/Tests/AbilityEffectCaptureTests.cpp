#include "AbilitySpecTestSupport.h"

#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/AttributeInitial.generated.h>
#include <Abilities/AttributeInitial.h>
#include <Abilities/EffectDurationSet.generated.h>
#include <Abilities/EffectDurationSet.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>

// 적용 값이 잡은 것과 그것으로 하는 셈, 베끼기다(Docs/Design/Abilities 3.5·4.3·4.5절).
namespace rocks::test {

namespace ability_effect_capture_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::EffectScene;
using ability_test::SpecScene;
using detail::EffectSpecAccess;
using detail::EffectSpecState;

// 두 쪽의 기간 수치다.
struct DurationKeys {
    AttributeKey outgoing = AttributeKey::Of<EffectDurationSet>("outgoing");
    AttributeKey incoming = AttributeKey::Of<EffectDurationSet>("incoming");
};

} // namespace

// 대상을 다시 잡으면 앞 대상의 수치가 남지 않는다.
TEST(AbilityEffectCapture_ForgetsTheOldTarget) {
    SpecScene scene;
    AbilityLogs logs;
    const DurationKeys durations;
    scene.assets.SetDuration(scene.effect, 10.0f);
    (void)scene.assets.Modifier(
        scene.effect, "health", AttributeOp::Add,
        scene.assets.FromAttribute(scene.effect, "mana", AttributeCaptureSide::Target));
    AbilitySystemComponent& first = scene.world.Abilities(scene.target);
    REQUIRE(first.AddAttributeSet<EffectDurationSet>());
    REQUIRE(first.SetAttributeBase(durations.incoming, 0.25f));
    REQUIRE(first.AddLooseTag(scene.world.Tag("Team")));
    AbilityEffectSpec spec = scene.Spec();
    CHECK(scene.Magnitude(spec) == 50.0f);
    CHECK(scene.Duration(spec).Value() == 2.5f);

    scene.target = scene.world.Make();
    CHECK(scene.Duration(spec).Value() == 10.0f);
    REQUIRE(scene.Calculate(spec));
    const EffectSpecState& state = EffectSpecAccess::State(spec);
    CHECK(!state.Modifiers()[0].known);
    CHECK(state.Captured()[0].IsMissing());
    CHECK(state.Query().targetTags.IsEmpty());
    CHECK(logs.Took(0));
}

// 수치에 걸린 변경의 태그 조건은 읽는 효과의 태그로 본다. 굳힌 값도 같다.
TEST(AbilityEffectCapture_ConditionsUseTheTagsOfTheEffect) {
    SpecScene scene;
    for (const bool snapshot : {true, false}) {
        (void)scene.assets.Modifier(scene.effect, "health", AttributeOp::Add,
                                    scene.assets.FromAttribute(scene.effect, "mana",
                                                               AttributeCaptureSide::Source,
                                                               snapshot));
    }

    const EffectModifierTemplate againstStunned = scene.Needs("", "State.Stunned");
    // 원본 자신에게는 듣지 않는다.
    scene.Contribute(scene.source, scene.keys.mana,
                     {.active = false,
                      .magnitude = 8.0f,
                      .modifier = &againstStunned,
                      .source = scene.From("")});
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(scene.Calculate(spec));
    const EffectSpecState& state = EffectSpecAccess::State(spec);
    CHECK(state.Modifiers()[0].magnitude == 50.0f);
    CHECK(state.Modifiers()[1].magnitude == 50.0f);

    REQUIRE(scene.world.Abilities(scene.target).AddLooseTag(scene.world.Tag("State.Stunned")));
    REQUIRE(scene.Calculate(spec));
    CHECK(state.Modifiers()[0].magnitude == 58.0f);
    CHECK(state.Modifiers()[1].magnitude == 58.0f);
    CHECK(scene.world.Current(scene.source, scene.keys.mana) == 50.0f);
}

// 태그 필터에 맞는 효과의 변경만 읽는다. 굳힌 값도 같다.
TEST(AbilityEffectCapture_FilterPicksTheContributions) {
    SpecScene scene;
    for (const bool snapshot : {true, false}) {
        const ObjectHandle magnitude = scene.assets.FromAttribute(
            scene.effect, "mana", AttributeCaptureSide::Source, snapshot);
        scene.assets.AddTag(scene.assets.Get<AttributeMagnitude>(magnitude).sourceTags, "Team");
        (void)scene.assets.Modifier(scene.effect, "health", AttributeOp::Add, magnitude);
    }

    scene.Contribute(scene.source, scene.keys.mana, AttributeOp::Add, 1.0f);
    scene.Contribute(scene.source, scene.keys.mana,
                     {.magnitude = 2.0f, .source = scene.From("State.Rooted")});
    scene.Contribute(scene.source, scene.keys.mana,
                     {.magnitude = 4.0f, .source = scene.From("Team")});
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(scene.Calculate(spec));
    const EffectSpecState& state = EffectSpecAccess::State(spec);
    CHECK(state.Modifiers()[0].magnitude == 54.0f);
    CHECK(state.Modifiers()[1].magnitude == 54.0f);
}

// 기절에만 듣는 저항이다: 기간 수치의 변경에도 효과의 태그로 조건을 본다.
TEST(AbilityEffectCapture_DurationConditions) {
    SpecScene scene;
    const DurationKeys durations;
    scene.assets.SetDuration(scene.effect, 10.0f);
    REQUIRE(scene.world.Abilities(scene.target).AddAttributeSet<EffectDurationSet>());
    const EffectModifierTemplate stunOnly = scene.Needs("State.Stunned", "");
    scene.Contribute(scene.target, durations.incoming,
                     {.op = AttributeOp::Multiply,
                      .active = false,
                      .magnitude = 0.5f,
                      .modifier = &stunOnly,
                      .source = scene.From("")});
    AbilityEffectSpec plain = scene.Spec();
    CHECK(scene.Duration(plain).Value() == 10.0f);
    AbilityEffectSpec stun = scene.Spec();
    REQUIRE(stun.AddAssetTag(scene.world.Tag("State.Stunned.Long")));
    CHECK(scene.Duration(stun).Value() == 5.0f);
}

// 원본의 기간 수치는 만들 때의 수로 굳고, 대상의 것은 적용할 때 읽는다.
TEST(AbilityEffectCapture_OutgoingDurationIsFixedAtTheStart) {
    SpecScene scene;
    const DurationKeys durations;
    scene.assets.SetDuration(scene.effect, 10.0f);
    AbilitySystemComponent& target = scene.world.Abilities(scene.target);
    REQUIRE(scene.Source().AddAttributeSet<EffectDurationSet>());
    REQUIRE(target.AddAttributeSet<EffectDurationSet>());
    scene.Contribute(scene.source, durations.outgoing, AttributeOp::Multiply, 2.0f);
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(scene.Source().SetAttributeBase(durations.outgoing, 8.0f));
    REQUIRE(target.SetAttributeBase(durations.incoming, 0.5f));
    CHECK(scene.Duration(spec).Value() == 10.0f);
    // 이미 잡은 대상의 것도 살아 있다.
    REQUIRE(target.SetAttributeBase(durations.incoming, 0.25f));
    CHECK(
        EffectSpecAccess::State(spec).CalculateDuration(scene.world.State(scene.target)).Value() ==
        5.0f);
}

// 최대 기간의 크기를 셈하지 못하면 기간도 없다.
TEST(AbilityEffectCapture_MaxDurationMustBeKnown) {
    SpecScene scene;
    AbilityLogs logs;
    scene.assets.SetDuration(scene.effect, 10.0f);
    const ObjectHandle limit = scene.assets.Sub<CallerMagnitude>(scene.effect);
    scene.assets.Get<CallerMagnitude>(limit).name = scene.assets.Text("Limit");
    AbilityEffect& data = scene.assets.Edit(scene.effect);
    scene.assets.Link<AbilityEffect>(scene.effect, data.maxDuration, limit);
    AbilityEffectSpec spec = scene.Spec();
    CHECK(scene.Duration(spec).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(1, 0, "has no duration: the caller did not set its value"));
    REQUIRE(spec.SetCallerValue(scene.assets.Text("Limit"), 3.0f));
    CHECK(scene.Duration(spec).Value() == 3.0f);
    // UE와 달리 0은 한도가 없다는 뜻이 아니다.
    REQUIRE(spec.SetCallerValue(scene.assets.Text("Limit"), 0.0f));
    CHECK(scene.Duration(spec).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(1, 0, "at least one millisecond"));
}

TEST(AbilityEffectCapture_PeriodFollowsLevel) {
    SpecScene scene;
    AbilityLogs logs;
    scene.assets.SetDuration(scene.effect, 10.0f);
    AbilityEffectSpec none = scene.Spec();
    CHECK(EffectSpecAccess::State(none).CalculatePeriod().Value() == 0.0f);

    const ObjectHandle table = scene.assets.Table("Period", 1.0f, 0.0f);
    LeveledValue& period = scene.assets.Edit(scene.effect).period;
    period.value = 2.0f;
    scene.assets.Link<AbilityEffect>(scene.effect, period.table, table);
    period.row = scene.assets.Text("Period");
    AbilityEffectSpec spec = scene.Spec(1.0f);
    CHECK(EffectSpecAccess::State(spec).CalculatePeriod().Value() == 2.0f);
    REQUIRE(spec.SetLevel(2.0f));
    CHECK(EffectSpecAccess::State(spec).CalculatePeriod().Value() == 1.0f);
    CHECK(logs.Took(0));
    REQUIRE(spec.SetLevel(3.0f));
    CHECK(EffectSpecAccess::State(spec).CalculatePeriod().Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(1, 0, "has a period of"));
}

// 태그 사전이 없는 World에서도 태그 없는 효과는 셈한다. 사전이 다른 대상은 잡지 못한다.
TEST(AbilityEffectCapture_WorldsWithOtherTags) {
    AbilityScene tagless(WorldKind::Game, false);
    REQUIRE(tagless.Ready());
    EffectScene assets;
    const ObjectHandle effect = assets.Effect();
    (void)assets.Modifier(effect, "health", AttributeOp::Add, assets.Leveled(effect, 4.0f));
    const ObjectHandle plain = tagless.MakeWith<ability_test::TestVitalsSet>();
    auto spec = tagless.Abilities(plain).MakeEffectSpec(assets.Built(effect),
                                                        AbilityTemplateSet::Root, 1.0f);
    REQUIRE(spec);
    EffectSpecState& state = EffectSpecAccess::State(spec.Value());
    REQUIRE(state.CaptureTarget(tagless.State(plain)));
    REQUIRE(state.CalculateModifiers(tagless.State(plain)));
    CHECK(state.Modifiers()[0].magnitude == 4.0f);

    AbilityScene tagged;
    REQUIRE(tagged.Ready());
    const ObjectHandle other = tagged.MakeWith<ability_test::TestVitalsSet>();
    CHECK(state.CaptureTarget(tagged.State(other)).Error() == ErrorCode::InvalidArgument);
}

TEST(AbilityEffectCapture_CloneKeepsEverything) {
    SpecScene scene;
    const DurationKeys durations;
    scene.assets.SetDuration(scene.effect, 10.0f);
    (void)scene.assets.Modifier(
        scene.effect, "health", AttributeOp::Add,
        scene.assets.FromAttribute(scene.effect, "mana", AttributeCaptureSide::Source, true));
    const tags::TagId team = scene.world.Tag("Team");
    const tags::TagId rooted = scene.world.Tag("State.Rooted");
    AbilitySystemComponent& target = scene.world.Abilities(scene.target);
    REQUIRE(scene.Source().AddAttributeSet<EffectDurationSet>());
    REQUIRE(target.AddAttributeSet<EffectDurationSet>());
    REQUIRE(scene.Source().SetAttributeBase(durations.outgoing, 2.0f));
    REQUIRE(target.SetAttributeBase(durations.incoming, 0.25f));
    REQUIRE(scene.Source().AddLooseTag(team));
    REQUIRE(target.AddLooseTag(rooted));

    AbilityEffectSpec spec = scene.Spec(2.0f);
    REQUIRE(spec.SetCallerValue(team, 5.0f));
    REQUIRE(spec.SetStackCount(3));
    REQUIRE(spec.AddGrantedTag(team));
    REQUIRE(spec.AddAssetTag(rooted));
    spec.Context().origin.Emplace(1.0, 2.0, 3.0);
    REQUIRE(spec.Context().custom.Emplace<AttributeInitial>(scene.world.types, scene.world.system));
    static_cast<AttributeInitial*>(spec.Context().custom.Data())->value = 9.0f;
    REQUIRE(scene.Calculate(spec));

    auto cloned = spec.TryClone();
    REQUIRE(cloned);
    AbilityEffectSpec& copy = cloned.Value();
    const EffectSpecState& state = EffectSpecAccess::State(copy);
    REQUIRE(spec.SetCallerValue(team, 6.0f));
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 1.0f));
    CHECK(copy.CallerValue(team).Value() == 5.0f);
    CHECK(copy.Level() == 2.0f);
    CHECK(copy.StackCount() == 3);
    CHECK(copy.Context().origin.Value() == Vec3d(1.0, 2.0, 3.0));
    CHECK(copy.Context().custom.Data() != spec.Context().custom.Data());
    CHECK(static_cast<const AttributeInitial*>(copy.Context().custom.Data())->value == 9.0f);
    CHECK(state.grantedTags.HasExact(team));
    CHECK(state.SourceActorTags().HasExact(team));
    CHECK(state.AddedAssetTags().HasExact(rooted));
    CHECK(state.Query().sourceTags.HasExact(team));
    CHECK(state.Query().sourceTags.HasExact(rooted));
    CHECK(state.Query().targetTags.HasExact(rooted));
    // 다시 잡거나 셈하지 않아도 같다.
    REQUIRE(state.Modifiers().Size() == 1);
    CHECK(state.Modifiers()[0].known);
    CHECK(state.Modifiers()[0].magnitude == 50.0f);
    CHECK(state.CalculateDuration(scene.world.State(scene.target)).Value() == 5.0f);
    CHECK(scene.Magnitude(copy) == 50.0f);

    REQUIRE(spec.SetDuration(20.0f));
    auto locked = spec.TryClone();
    REQUIRE(locked);
    CHECK(EffectSpecAccess::State(locked.Value())
              .CalculateDuration(scene.world.State(scene.target))
              .Value() == 20.0f);
}

TEST(AbilityEffectCapture_ReportsAllocationFailure) {
    SpecScene scene;
    (void)scene.assets.Modifier(
        scene.effect, "health", AttributeOp::Add,
        scene.assets.FromAttribute(scene.effect, "mana", AttributeCaptureSide::Source, true));
    scene.Contribute(scene.source, scene.keys.mana, AttributeOp::Add, 5.0f);
    const tags::TagId team = scene.world.Tag("Team");
    const tags::TagId rooted = scene.world.Tag("State.Rooted");
    REQUIRE(scene.Source().AddLooseTag(team));
    const SharedPtr<const AbilityTemplateSet> set = scene.assets.Built(scene.effect);

    // 만들기, 태그 더하기, 셈, 베끼기를 차례로 실패시킨다.
    const auto run = [&]() noexcept {
        auto made = scene.Source().MakeEffectSpec(set, AbilityTemplateSet::Root, 1.0f);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        AbilityEffectSpec& spec = made.Value();
        EffectSpecState& state = EffectSpecAccess::State(spec);
        if (auto added = spec.AddAssetTag(rooted); !added) {
            // 합친 것과 따로 둔 것이 어긋나지 않는다.
            CHECK(!state.Query().sourceTags.HasExact(rooted));
            CHECK(!state.AddedAssetTags().HasExact(rooted));
            CHECK(state.Query().sourceTags.HasExact(team));
            return added;
        }

        if (auto calculated = scene.Calculate(spec); !calculated) {
            return calculated;
        }

        auto cloned = spec.TryClone();
        return cloned ? Result<void>::Success() : Result<void>::Failure(cloned.Error());
    };
    usize attempt = 1;
    for (bool finished = false; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const Result<void> result = run();
        scene.world.memory.DisableFailure();
        finished = result.IsOk();
        if (!finished) {
            CHECK(result.Error() == ErrorCode::OutOfMemory);
        }
    }

    CHECK(attempt > 2);

    // 한 번 셈한 뒤에는 할당하지 않는다. 살아 있는 값이 바뀔 때마다 다시 셈하기 때문이다.
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(scene.Calculate(spec));
    scene.world.memory.FailFromAttempt(1);
    EffectSpecState& state = EffectSpecAccess::State(spec);
    CHECK(state.CalculateModifiers(scene.world.State(scene.target)));
    scene.world.memory.DisableFailure();
    REQUIRE(state.Modifiers().Size() == 1);
    CHECK(state.Modifiers()[0].magnitude == 55.0f);
}

} // namespace ability_effect_capture_tests_file

} // namespace rocks::test
