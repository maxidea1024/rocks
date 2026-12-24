#include "../Private/EffectSpecAccess.h"
#include "../Private/EffectSpecState.h"
#include "AbilityEffectTestSupport.h"
#include "AbilityTestSupport.h"

#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/EffectDurationSet.generated.h>
#include <Abilities/EffectDurationSet.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>

// 적용 값 만들기와 크기 셈이다(Docs/Design/Abilities 3.3·3.5·4.3절). 기대값은 손으로 셈했다.
namespace rocks::test {

namespace ability_effect_spec_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::EffectScene;
using ability_test::TestVitalsSet;
using ability_test::VitalKeys;
using detail::EffectSpecAccess;
using detail::EffectSpecState;

float NotANumber() noexcept {
    return platform::PlatformMath::QuietNaN<float>();
}

// 체력 100, 마나 50인 컴포넌트 둘과 효과 에셋이다.
struct SpecScene {
    SpecScene() noexcept
        : assets(&world.dictionary), source(world.MakeWith<TestVitalsSet>()),
          target(world.MakeWith<TestVitalsSet>()), effect(assets.Effect()) {
    }

    AbilitySystemComponent& Source() noexcept {
        return world.Abilities(source);
    }

    AbilityEffectSpec Spec(float level = 1.0f) noexcept {
        auto made = Source().MakeEffectSpec(assets.Built(effect), AbilityTemplateSet::Root, level);
        if (!made) {
            platform::Fatal("Test effect spec could not be made");
        }

        return Move(made.Value());
    }

    // 대상까지 잡고 크기를 셈한다.
    Result<void> Calculate(AbilityEffectSpec& spec) noexcept {
        EffectSpecState& state = EffectSpecAccess::State(spec);
        detail::AbilitySystemState& component = world.State(target);
        if (auto captured = state.CaptureTarget(component); !captured) {
            return captured;
        }

        return state.CalculateModifiers(component);
    }

    // 하나뿐인 변경의 크기다. 셈하지 못하면 Fatal이다.
    float Magnitude(AbilityEffectSpec& spec) noexcept {
        if (!Calculate(spec)) {
            platform::Fatal("Test effect magnitude could not be calculated");
        }

        return EffectSpecAccess::State(spec).Modifiers()[0].magnitude;
    }

    Result<float> Duration(AbilityEffectSpec& spec) noexcept {
        EffectSpecState& state = EffectSpecAccess::State(spec);
        if (auto captured = state.CaptureTarget(world.State(target)); !captured) {
            return Result<float>::Failure(captured.Error());
        }

        return state.CalculateDuration();
    }

    // component의 수치 key에 살아 있는 변경을 붙인다.
    void Contribute(ObjectHandle component, const AttributeKey& key, AttributeOp op,
                    float magnitude, uint8 channel = 0) noexcept {
        detail::AttributeTable& table = world.State(component).Attributes();
        auto node = table.FindOrAdd(key);
        if (!node ||
            !table.AddContribution(*node.Value(),
                                   {.op = op, .channel = channel, .magnitude = magnitude}) ||
            !table.Settle()) {
            platform::Fatal("Test contribution could not be added");
        }
    }

    AbilityScene world;
    EffectScene assets;
    ObjectHandle source;
    ObjectHandle target;
    ObjectHandle effect;
    VitalKeys keys;
};

} // namespace

TEST(AbilityEffectSpec_ContextNamesTheActors) {
    SpecScene scene;
    const ObjectHandle owner = scene.world.Spawn();
    const ObjectHandle avatar = scene.world.Spawn();
    scene.Source().SetActors(owner, avatar);
    const AbilityEffectSpec spec = scene.Spec();
    CHECK(spec.Context().instigator == owner);
    CHECK(spec.Context().causer == avatar);
    CHECK(spec.Context().sourceComponent == scene.source);
    CHECK(!spec.Context().hit.HasValue());
}

TEST(AbilityEffectSpec_RefusesBadArguments) {
    SpecScene scene;
    const SharedPtr<const AbilityTemplateSet> set = scene.assets.Built(scene.effect);
    CHECK(scene.Source().MakeEffectSpec({}, 0, 1.0f).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Source().MakeEffectSpec(set, 1, 1.0f).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Source().MakeEffectSpec(set, 0, NotANumber()).Error() ==
          ErrorCode::InvalidArgument);

    // 다른 태그 사전으로 만든 사본이다.
    EffectScene other;
    CHECK(scene.Source().MakeEffectSpec(other.Built(other.Effect()), 0, 1.0f).Error() ==
          ErrorCode::InvalidArgument);

    AbilityEffectSpec spec = scene.Spec();
    CHECK(spec.SetLevel(NotANumber()).Error() == ErrorCode::InvalidArgument);
    CHECK(spec.SetCallerValue(tags::TagId{}, 1.0f).Error() == ErrorCode::InvalidArgument);
    CHECK(spec.SetCallerValue(Name{}, 1.0f).Error() == ErrorCode::InvalidArgument);
    CHECK(spec.SetCallerValue(scene.world.Tag("Team"), NotANumber()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(spec.SetStackCount(0).Error() == ErrorCode::InvalidArgument);
    CHECK(spec.AddGrantedTag(tags::TagId{}).Error() == ErrorCode::InvalidArgument);
    CHECK(spec.AddAssetTag(tags::TagId{}).Error() == ErrorCode::InvalidArgument);
    // 즉시 효과에는 기간이 없다.
    CHECK(spec.SetDuration(1.0f).Error() == ErrorCode::Unsupported);
    CHECK(spec.StackCount() == 1);
}

TEST(AbilityEffectSpec_LeveledMagnitudeFollowsLevel) {
    SpecScene scene;
    const ObjectHandle table = scene.assets.Table("Damage", 1.0f, 5.0f);
    const ObjectHandle magnitude = scene.assets.Leveled(scene.effect, 10.0f);
    LeveledValue& value = scene.assets.Get<LeveledMagnitude>(magnitude).magnitude;
    scene.assets.Link<LeveledMagnitude>(magnitude, value.table, table);
    value.row = scene.assets.Text("Damage");
    (void)scene.assets.Modifier(scene.effect, "health", AttributeOp::Add, magnitude);
    AbilityEffectSpec spec = scene.Spec(1.0f);
    CHECK(scene.Magnitude(spec) == 10.0f);
    REQUIRE(spec.SetLevel(2.0f));
    CHECK(scene.Magnitude(spec) == 30.0f);
}

TEST(AbilityEffectSpec_AttributeMagnitudeUsesTheWholeFormula) {
    SpecScene scene;
    const ObjectHandle table = scene.assets.Table("Scale", 10.0f, 20.0f);
    const ObjectHandle magnitude =
        scene.assets.FromAttribute(scene.effect, "mana", AttributeCaptureSide::Source);
    AttributeMagnitude& source = scene.assets.Get<AttributeMagnitude>(magnitude);
    source.coefficient.value = 2.0f;
    source.preAdd.value = 3.0f;
    source.postAdd.value = 4.0f;
    (void)scene.assets.Modifier(scene.effect, "health", AttributeOp::Add, magnitude);
    AbilityEffectSpec plain = scene.Spec();
    // 2 × (50 + 3) + 4
    CHECK(scene.Magnitude(plain) == 110.0f);

    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 2.0f));
    scene.assets.Link<AttributeMagnitude>(magnitude, source.curve.table, table);
    source.curve.row = scene.assets.Text("Scale");
    AbilityEffectSpec curved = scene.Spec();
    // 커브가 2를 15로 바꾼다: 2 × (15 + 3) + 4
    CHECK(scene.Magnitude(curved) == 40.0f);
}

TEST(AbilityEffectSpec_SnapshotKeepsTheValueAndLiveFollows) {
    SpecScene scene;
    (void)scene.assets.Modifier(
        scene.effect, "health", AttributeOp::Add,
        scene.assets.FromAttribute(scene.effect, "mana", AttributeCaptureSide::Source, true));
    (void)scene.assets.Modifier(
        scene.effect, "health", AttributeOp::Add,
        scene.assets.FromAttribute(scene.effect, "mana", AttributeCaptureSide::Source, false));
    scene.Contribute(scene.source, scene.keys.mana, AttributeOp::Add, 5.0f);
    AbilityEffectSpec spec = scene.Spec();
    scene.Contribute(scene.source, scene.keys.mana, AttributeOp::Add, 10.0f);
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 60.0f));
    REQUIRE(scene.Calculate(spec));
    const EffectSpecState& state = EffectSpecAccess::State(spec);
    CHECK(state.Modifiers()[0].magnitude == 55.0f);
    CHECK(state.Modifiers()[1].magnitude == 75.0f);
}

TEST(AbilityEffectSpec_LiveValueStaysAfterTheSourceIsGone) {
    SpecScene scene;
    (void)scene.assets.Modifier(
        scene.effect, "health", AttributeOp::Add,
        scene.assets.FromAttribute(scene.effect, "mana", AttributeCaptureSide::Source));
    scene.Contribute(scene.source, scene.keys.mana, AttributeOp::Add, 5.0f);
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(scene.world.world->DestroyComponent(scene.source));
    REQUIRE(scene.world.Frame());
    CHECK(scene.Magnitude(spec) == 55.0f);
}

TEST(AbilityEffectSpec_ReadsTheChosenPartOfAnAttribute) {
    SpecScene scene;
    const auto add = [&](AttributeCaptureValue value, uint8 channel) noexcept {
        const ObjectHandle magnitude =
            scene.assets.FromAttribute(scene.effect, "mana", AttributeCaptureSide::Target);
        AttributeMagnitude& source = scene.assets.Get<AttributeMagnitude>(magnitude);
        source.value = value;
        source.channel = channel;
        (void)scene.assets.Modifier(scene.effect, "health", AttributeOp::Add, magnitude);
    };
    add(AttributeCaptureValue::Current, 0);
    add(AttributeCaptureValue::Base, 0);
    add(AttributeCaptureValue::Bonus, 0);
    add(AttributeCaptureValue::UpToChannel, 1);
    scene.Contribute(scene.target, scene.keys.mana, AttributeOp::Add, 6.0f, 1);
    scene.Contribute(scene.target, scene.keys.mana, AttributeOp::Multiply, 2.0f, 2);
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(scene.Calculate(spec));
    const Span<const EffectSpecState::ModifierValue> values =
        EffectSpecAccess::State(spec).Modifiers();
    CHECK(values[0].magnitude == 112.0f);
    CHECK(values[1].magnitude == 50.0f);
    CHECK(values[2].magnitude == 62.0f);
    CHECK(values[3].magnitude == 56.0f);
}

TEST(AbilityEffectSpec_CallerValueIsRequiredUnlessOptional) {
    SpecScene scene;
    AbilityLogs logs;
    const ObjectHandle magnitude = scene.assets.Sub<CallerMagnitude>(scene.effect);
    CallerMagnitude& caller = scene.assets.Get<CallerMagnitude>(magnitude);
    const tags::TagId team = scene.world.Tag("Team");
    caller.tag = tags::Tag{scene.world.dictionary.IdOf(team)};
    caller.fallback = 8.0f;
    (void)scene.assets.Modifier(scene.effect, "health", AttributeOp::Add, magnitude);

    AbilityEffectSpec spec = scene.Spec();
    CHECK(scene.Calculate(spec).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(1, 0, "the caller did not set its value"));
    // 태그가 있으면 이름으로 넣은 값은 보지 않는다.
    REQUIRE(spec.SetCallerValue(scene.assets.Text("Team"), 1.0f));
    CHECK(scene.Calculate(spec).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(1));
    REQUIRE(spec.SetCallerValue(team, 2.0f));
    CHECK(scene.Magnitude(spec) == 2.0f);
    REQUIRE(spec.SetCallerValue(team, 3.0f));
    CHECK(scene.Magnitude(spec) == 3.0f);
    CHECK(spec.CallerValue(team).Value() == 3.0f);
    CHECK(spec.CallerValue(scene.assets.Text("Team")).Value() == 1.0f);
    CHECK(!spec.CallerValue(scene.world.Tag("State")).HasValue());

    caller.optional = true;
    AbilityEffectSpec optional = scene.Spec();
    CHECK(scene.Magnitude(optional) == 8.0f);
}

TEST(AbilityEffectSpec_CallerValueByName) {
    SpecScene scene;
    const ObjectHandle magnitude = scene.assets.Sub<CallerMagnitude>(scene.effect);
    scene.assets.Get<CallerMagnitude>(magnitude).name = scene.assets.Text("Damage");
    (void)scene.assets.Modifier(scene.effect, "health", AttributeOp::Add, magnitude);
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(spec.SetCallerValue(scene.assets.Text("Damage"), -4.0f));
    CHECK(scene.Magnitude(spec) == -4.0f);
}

// 읽을 수치가 없으면 적용하지 못한다. 대상에 없는 수치의 변경은 셈하지 못해도 된다(ABD14).
TEST(AbilityEffectSpec_MissingAttributes) {
    SpecScene scene;
    AbilityLogs logs;
    const ObjectHandle plain = scene.world.Make();
    (void)scene.assets.Modifier(
        scene.effect, "health", AttributeOp::Add,
        scene.assets.FromAttribute(scene.effect, "mana", AttributeCaptureSide::Source));
    auto made = scene.world.Abilities(plain).MakeEffectSpec(scene.assets.Built(scene.effect),
                                                            AbilityTemplateSet::Root, 1.0f);
    REQUIRE(made);
    CHECK(scene.Calculate(made.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(1, 0, "the attribute it reads does not exist"));

    scene.target = plain;
    REQUIRE(scene.Calculate(made.Value()));
    const EffectSpecState::ModifierValue& value =
        EffectSpecAccess::State(made.Value()).Modifiers()[0];
    CHECK(!value.known);
    CHECK(!value.hasAttribute);
    CHECK(logs.Took(0));
}

TEST(AbilityEffectSpec_MagnitudeMustBeFinite) {
    SpecScene scene;
    AbilityLogs logs;
    const ObjectHandle magnitude =
        scene.assets.FromAttribute(scene.effect, "mana", AttributeCaptureSide::Source);
    scene.assets.Get<AttributeMagnitude>(magnitude).coefficient.value = 3.0e38f;
    (void)scene.assets.Modifier(scene.effect, "health", AttributeOp::Add, magnitude);
    AbilityEffectSpec spec = scene.Spec();
    CHECK(scene.Calculate(spec).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(1, 0, "the result is not finite"));
}

TEST(AbilityEffectSpec_DurationIsScaledAndLimited) {
    SpecScene scene;
    AbilityLogs logs;
    scene.assets.SetDuration(scene.effect, 10.0f);
    AbilityEffectSpec plain = scene.Spec();
    CHECK(scene.Duration(plain).Value() == 10.0f);

    REQUIRE(scene.Source().AddAttributeSet<EffectDurationSet>());
    REQUIRE(scene.world.Abilities(scene.target).AddAttributeSet<EffectDurationSet>());
    const AttributeKey outgoing = AttributeKey::Of<EffectDurationSet>("outgoing");
    const AttributeKey incoming = AttributeKey::Of<EffectDurationSet>("incoming");
    REQUIRE(scene.Source().SetAttributeBase(outgoing, 2.0f));
    REQUIRE(scene.world.Abilities(scene.target).SetAttributeBase(incoming, 0.25f));
    // 반대쪽 수치는 듣지 않는다.
    REQUIRE(scene.Source().SetAttributeBase(incoming, 64.0f));
    REQUIRE(scene.world.Abilities(scene.target).SetAttributeBase(outgoing, 64.0f));
    AbilityEffectSpec scaled = scene.Spec();
    CHECK(scene.Duration(scaled).Value() == 5.0f);

    AbilityEffect& data = scene.assets.Edit(scene.effect);
    scene.assets.Link<AbilityEffect>(scene.effect, data.maxDuration,
                                     scene.assets.Leveled(scene.effect, 4.0f));
    AbilityEffectSpec limited = scene.Spec();
    CHECK(scene.Duration(limited).Value() == 4.0f);
    // 쓰는 쪽이 정한 기간은 그대로다.
    REQUIRE(limited.SetDuration(20.0f));
    CHECK(scene.Duration(limited).Value() == 20.0f);
    CHECK(limited.SetDuration(0.0f).Error() == ErrorCode::InvalidArgument);

    CHECK(logs.Took(0));
    REQUIRE(scene.world.Abilities(scene.target).SetAttributeBase(incoming, 0.0f));
    AbilityEffectSpec none = scene.Spec();
    CHECK(scene.Duration(none).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(1, 0, "at least one millisecond"));
}

TEST(AbilityEffectSpec_StacksScaleByOperation) {
    SpecScene scene;
    const auto add = [&](AttributeOp op, float magnitude) noexcept {
        (void)scene.assets.Modifier(scene.effect, "health", op,
                                    scene.assets.Leveled(scene.effect, magnitude));
    };
    add(AttributeOp::Add, 2.0f);
    add(AttributeOp::AddFinal, 2.0f);
    add(AttributeOp::Multiply, 1.25f);
    add(AttributeOp::Divide, 1.25f);
    add(AttributeOp::MultiplyCompound, 2.0f);
    add(AttributeOp::Override, 2.0f);
    AbilityEffectSpec spec = scene.Spec();
    REQUIRE(scene.Calculate(spec));
    const EffectSpecState& state = EffectSpecAccess::State(spec);
    CHECK(state.StackedMagnitude(0, 3) == 6.0f);
    CHECK(state.StackedMagnitude(1, 3) == 6.0f);
    CHECK(state.StackedMagnitude(2, 3) == 1.75f);
    CHECK(state.StackedMagnitude(3, 3) == 1.75f);
    CHECK(state.StackedMagnitude(4, 3) == 8.0f);
    CHECK(state.StackedMagnitude(5, 3) == 2.0f);

    scene.assets.Edit(scene.effect).scaleByStacks = false;
    AbilityEffectSpec flat = scene.Spec();
    REQUIRE(scene.Calculate(flat));
    CHECK(EffectSpecAccess::State(flat).StackedMagnitude(0, 3) == 2.0f);
}

TEST(AbilityEffectSpec_CapturesTagsOfBothSides) {
    SpecScene scene;
    const tags::TagId team = scene.world.Tag("Team");
    const tags::TagId rooted = scene.world.Tag("State.Rooted");
    REQUIRE(scene.Source().AddLooseTag(team));
    AbilityEffectSpec spec = scene.Spec();
    // 만든 뒤에 바뀐 원본의 태그는 보지 않는다.
    REQUIRE(scene.Source().RemoveLooseTag(team));
    REQUIRE(spec.AddAssetTag(rooted));
    REQUIRE(scene.world.Abilities(scene.target).AddLooseTag(rooted));
    REQUIRE(scene.Calculate(spec));
    const detail::AttributeQuery query = EffectSpecAccess::State(spec).Query();
    CHECK(query.sourceTags.HasExact(team));
    CHECK(query.sourceTags.HasExact(rooted));
    CHECK(query.targetTags.HasExact(rooted));
    CHECK(!query.targetTags.HasExact(team));
}

TEST(AbilityEffectSpec_CloneKeepsWhatWasCaptured) {
    SpecScene scene;
    (void)scene.assets.Modifier(
        scene.effect, "health", AttributeOp::Add,
        scene.assets.FromAttribute(scene.effect, "mana", AttributeCaptureSide::Source, true));
    AbilityEffectSpec spec = scene.Spec(2.0f);
    const tags::TagId team = scene.world.Tag("Team");
    REQUIRE(spec.SetCallerValue(team, 5.0f));
    REQUIRE(spec.SetStackCount(3));
    REQUIRE(spec.AddGrantedTag(team));
    spec.Context().origin.Emplace(1.0, 2.0, 3.0);
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 1.0f));

    auto cloned = spec.TryClone();
    REQUIRE(cloned);
    AbilityEffectSpec& copy = cloned.Value();
    REQUIRE(spec.SetCallerValue(team, 6.0f));
    CHECK(copy.CallerValue(team).Value() == 5.0f);
    CHECK(copy.Level() == 2.0f);
    CHECK(copy.StackCount() == 3);
    CHECK(copy.Context().origin.Value() == Vec3d(1.0, 2.0, 3.0));
    CHECK(EffectSpecAccess::State(copy).grantedTags.HasExact(team));
    CHECK(scene.Magnitude(copy) == 50.0f);
}

TEST(AbilityEffectSpec_ReportsAllocationFailure) {
    SpecScene scene;
    (void)scene.assets.Modifier(
        scene.effect, "health", AttributeOp::Add,
        scene.assets.FromAttribute(scene.effect, "mana", AttributeCaptureSide::Source, true));
    scene.Contribute(scene.source, scene.keys.mana, AttributeOp::Add, 5.0f);
    REQUIRE(scene.Source().AddLooseTag(scene.world.Tag("Team")));
    const SharedPtr<const AbilityTemplateSet> set = scene.assets.Built(scene.effect);

    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        auto made = scene.Source().MakeEffectSpec(set, AbilityTemplateSet::Root, 1.0f);
        Result<void> calculated = Result<void>::Failure(ErrorCode::OutOfMemory);
        bool cloned = false;
        if (made) {
            calculated = scene.Calculate(made.Value());
            cloned = calculated.IsOk() && made.Value().TryClone().IsOk();
        }

        scene.world.memory.DisableFailure();
        finished = cloned;
        if (!made) {
            CHECK(made.Error() == ErrorCode::OutOfMemory);
        } else if (!calculated) {
            CHECK(calculated.Error() == ErrorCode::OutOfMemory);
        }

        CHECK(!finished || attempt > 1);
    }
}

} // namespace ability_effect_spec_tests_file

} // namespace rocks::test
