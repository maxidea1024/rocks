#include "AbilityActiveTestSupport.h"
#include "AbilityCalculationTestSupport.h"

#include <Abilities/AttributeReadOptions.h>
#include <Abilities/EffectCalculationContext.h>
#include <Abilities/EffectDependency.h>
#include <Abilities/EffectDurationSet.generated.h>
#include <Abilities/EffectDurationSet.h>
#include <Abilities/EffectTagConditions.generated.h>
#include <Abilities/EffectTagConditions.h>
#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/PlatformMath.h>

// 게임이 짠 크기 계산과 그것이 기대는 것이다(Docs/Design/Abilities 5.5절).
namespace rocks::test {
namespace {
namespace ability_magnitude_calculation_tests_file {

using ability_test::AbilityLogs;
using ability_test::ActiveScene;
using ability_test::TestCalculationProbe;
using ability_test::TestMagnitudeCalculation;
using ability_test::TestVitalsSet;
using Side = AttributeCaptureSide;

// effect는 계산한 만큼 최대 체력을 올리는, 끝없이 붙는 효과다.
struct CalculationScene : ActiveScene {
    CalculationScene() noexcept {
        (void)MakeInfinite(effect);
    }

    // 붙은 효과가 probe를 쓴다.
    ~CalculationScene() {
        world.End();
    }

    ObjectHandle Add(StringView attribute = {}, Side side = Side::Source,
                     bool snapshot = false) noexcept {
        const ObjectHandle magnitude =
            ability_test::Calculated(assets, effect, &probe, attribute, side, snapshot);
        (void)assets.Modifier(effect, "maxHealth", AttributeOp::Add, magnitude);
        return magnitude;
    }

    template <class Work>
    void Calculate(Work work) noexcept {
        ability_test::Calculate(world.system, probe, Move(work));
    }

    // 계산이 value를 돌려준다.
    void Answer(float& value) noexcept {
        Calculate([&value](const EffectCalculationContext&, EffectCaptureIndex) noexcept {
            return Result<float>::Success(value);
        });
    }

    TestCalculationProbe probe;
};

TEST(AbilityMagnitudeCalculation_FollowsTheFormula) {
    CalculationScene scene;
    float value = 10.0f;
    scene.Answer(value);
    const ObjectHandle made = scene.Add();
    CalculatedMagnitude& magnitude = scene.assets.Get<CalculatedMagnitude>(made);
    AbilityEffectSpec plain = scene.Spec();
    CHECK(scene.Magnitude(plain) == 10.0f);

    magnitude.coefficient.value = 2.0f;
    magnitude.preAdd.value = 3.0f;
    magnitude.postAdd.value = 1.0f;
    AbilityEffectSpec spec = scene.Spec();
    CHECK(scene.Magnitude(spec) == 27.0f);

    // 행은 1에서 0, 3에서 100이다. 식이 낸 2로 찾는다.
    const ObjectHandle table = scene.assets.Table("Final", 0.0f, 100.0f);
    scene.assets.Link<CalculatedMagnitude>(made, magnitude.finalCurve.table, table);
    magnitude.finalCurve.row = scene.assets.Text("Final");
    value = -2.5f;
    AbilityEffectSpec curved = scene.Spec();
    CHECK(scene.Magnitude(curved) == 50.0f);
}

TEST(AbilityMagnitudeCalculation_FollowsWhatItCaptured) {
    for (const bool snapshot : {false, true}) {
        CalculationScene scene;
        (void)scene.Add("mana", Side::Source, snapshot);
        (void)scene.Apply();
        CHECK(scene.MaxHealth() == 150.0f);
        REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 20.0f));
        CHECK(scene.MaxHealth() == (snapshot ? 150.0f : 120.0f));
    }

    CalculationScene scene;
    (void)scene.Add("mana", Side::Target);
    (void)scene.Apply();
    REQUIRE(scene.Target().SetAttributeBase(scene.keys.mana, 30.0f));
    CHECK(scene.MaxHealth() == 130.0f);
}

// 읽는 방법마다 다른 수가 나온다. 필터는 변경을 준 효과의 태그로 고른다.
TEST(AbilityMagnitudeCalculation_ReadsThePartItAsksFor) {
    CalculationScene scene;
    (void)scene.Add("mana");
    const auto contribute = [&](AttributeOp op, uint8 channel, float magnitude,
                                StringView from) noexcept {
        scene.Contribute(
            scene.source, scene.keys.mana,
            {.op = op, .channel = channel, .magnitude = magnitude, .source = scene.From(from)});
    };
    contribute(AttributeOp::Add, 0, 1.0f, "");
    contribute(AttributeOp::Add, 0, 4.0f, "Team");
    contribute(AttributeOp::Multiply, 1, 2.0f, "");
    tags::TagIdSet team(scene.world.dictionary, scene.world.system);
    tags::TagIdSet rooted(scene.world.dictionary, scene.world.system);
    REQUIRE(team.TryAdd(scene.world.Tag("Team")));
    REQUIRE(rooted.TryAdd(scene.world.Tag("State.Rooted")));
    using Value = AttributeCaptureValue;
    uint32 checked = 0;
    scene.Calculate([&](const EffectCalculationContext& context, EffectCaptureIndex mana) noexcept {
        CHECK(context.Read(mana).Value() == 110.0f);
        CHECK(context.Read(mana, {.value = Value::Base}).Value() == 50.0f);
        CHECK(context.Read(mana, {.value = Value::Bonus}).Value() == 60.0f);
        CHECK(context.Read(mana, {.value = Value::UpToChannel}).Value() == 55.0f);
        CHECK(context.Read(mana, {.value = Value::UpToChannel, .channel = 1}).Value() == 110.0f);
        CHECK(context.Read(mana, {.sourceFilter = &team}).Value() == 54.0f);
        CHECK(context.Read(mana, {.sourceFilter = &rooted}).Value() == 50.0f);
        // 원본만 태그를 가졌다.
        CHECK(context.Read(mana, {.targetFilter = &team}).Value() == 50.0f);
        CHECK(context.Read(mana, {.base = 10.0f}).Value() == 30.0f);
        CHECK(context.Read(mana, {.value = Value::Bonus, .base = 10.0f}).Value() == 20.0f);
        ++checked;
        return Result<float>::Success(1.0f);
    });
    AbilityEffectSpec spec = scene.Spec();
    CHECK(scene.Magnitude(spec) == 1.0f && checked > 0);
}

TEST(AbilityMagnitudeCalculation_SeesTheApplication) {
    CalculationScene scene;
    (void)scene.Add("mana");
    const Name amount = scene.assets.Text("Amount");
    const tags::TagId team = scene.world.Tag("Team");
    REQUIRE(scene.Source().AddLooseTag(scene.world.Tag("State.Rooted")));
    REQUIRE(scene.Target().AddLooseTag(scene.world.Tag("State.Stunned")));
    AbilityEffectSpec spec = scene.Spec(3.0f);
    REQUIRE(spec.SetCallerValue(amount, 7.0f) && spec.SetCallerValue(team, 8.0f));
    REQUIRE(spec.SetStackCount(2));
    uint32 checked = 0;
    scene.Calculate([&](const EffectCalculationContext& context, EffectCaptureIndex) noexcept {
        CHECK(context.Level() == 3.0f && context.StackCount() == 2);
        CHECK(&context.Target() == &scene.Target() && context.Source() == &scene.Source());
        CHECK(context.SourceTags().HasExact(scene.world.Tag("State.Rooted")));
        CHECK(context.TargetTags().HasExact(scene.world.Tag("State.Stunned")));
        CHECK(context.CallerValue(amount).Value() == 7.0f);
        CHECK(context.CallerValue(team).Value() == 8.0f);
        CHECK(!context.CallerValue(scene.assets.Text("Other")).HasValue());
        CHECK(!context.CallerValue(scene.world.Tag("State.Rooted")).HasValue());
        CHECK(context.Data().asset == scene.assets.Edit(scene.effect).Id());
        CHECK(context.Context().sourceComponent == scene.source);
        ++checked;
        return Result<float>::Success(1.0f);
    });
    CHECK(scene.Magnitude(spec) == 1.0f && checked > 0);

    // 원본이 사라졌다. 잡은 수치는 남는다.
    REQUIRE(scene.world.world->DestroyComponent(scene.source));
    scene.Advance(0.25);
    scene.Calculate([&](const EffectCalculationContext& context, EffectCaptureIndex mana) noexcept {
        CHECK(context.Source() == nullptr && context.Read(mana).Value() == 50.0f);
        return Result<float>::Success(2.0f);
    });
    CHECK(scene.Magnitude(spec) == 2.0f);
}

TEST(AbilityMagnitudeCalculation_FailureRefusesTheEffect) {
    CalculationScene scene;
    AbilityLogs logs;
    (void)scene.Add("mana");
    // 원본에 마나가 없다. 계산이 정한다.
    const ObjectHandle bare = scene.world.Make();
    const auto refused = scene.Apply(scene.SpecOf(scene.effect, bare));
    CHECK(refused.outcome == AbilityEffectOutcome::Refused);
    CHECK(refused.refusal == AbilityEffectRefusal::InvalidMagnitude);
    CHECK(logs.Took(1, 0, "its calculation failed with NotFound"));
    scene.Calculate([](const EffectCalculationContext& context, EffectCaptureIndex mana) noexcept {
        return Result<float>::Success(context.Read(mana).ValueOr(7.0f));
    });
    AbilityEffectSpec spec = scene.SpecOf(scene.effect, bare);
    CHECK(scene.Magnitude(spec) == 7.0f);

    float broken = platform::PlatformMath::QuietNaN<float>();
    scene.Answer(broken);
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::InvalidMagnitude);
    CHECK(logs.Took(1, 0, "the result is not finite") && scene.Count() == 0);
}

// 붙은 뒤에 실패하면 앞의 크기를 지킨다.
TEST(AbilityMagnitudeCalculation_AttachedEffectKeepsItsMagnitude) {
    CalculationScene scene;
    AbilityLogs logs;
    (void)scene.Add("mana");
    scene.Calculate([](const EffectCalculationContext& context, EffectCaptureIndex mana) noexcept {
        const float value = context.Read(mana).ValueOr(0.0f);
        return value < 10.0f ? Result<float>::Failure(ErrorCode::NotReady)
                             : Result<float>::Success(value);
    });
    (void)scene.Apply();
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 5.0f));
    CHECK(scene.MaxHealth() == 150.0f && logs.Took(1, 0, "NotReady"));
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 4.0f));
    CHECK(scene.MaxHealth() == 150.0f && logs.Took(0));
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 40.0f));
    CHECK(scene.MaxHealth() == 140.0f && logs.Took(0));
}

// 계산이 없는 수치를 0으로 갈음해 이미 듣고 있어도, 그 수치가 생기면 따라간다.
TEST(AbilityMagnitudeCalculation_HearsAttributesThatAppearLater) {
    CalculationScene scene;
    AbilityLogs logs;
    const ObjectHandle made = scene.Add("mana", Side::Target);
    const ObjectHandle inner = scene.assets.Get<CalculatedMagnitude>(made).calculation.Handle();
    AttributeRef& reads = scene.assets.Get<TestMagnitudeCalculation>(inner).attribute;
    reads.set = ClassRef<AttributeSet>::Of<EffectDurationSet>();
    reads.attribute = scene.assets.Text("outgoing");
    scene.Calculate([](const EffectCalculationContext& context, EffectCaptureIndex read) noexcept {
        return Result<float>::Success(10.0f * context.Read(read).ValueOr(0.0f));
    });
    (void)scene.Apply();
    CHECK(scene.MaxHealth() == 100.0f);
    REQUIRE(scene.Target().AddAttributeSet<EffectDurationSet>());
    CHECK(scene.MaxHealth() == 110.0f);
    REQUIRE(scene.Target().SetAttributeBase(AttributeKey::Of<EffectDurationSet>("outgoing"), 3.0f));
    CHECK(scene.MaxHealth() == 130.0f && logs.Took(0));
}

// 계산이 자기가 기대는 것을 알려도 자기를 다시 부르지 않는다.
TEST(AbilityMagnitudeCalculation_CannotChangeEffects) {
    CalculationScene scene;
    AbilityLogs logs;
    EffectDependency dependency(scene.world.system);
    scene.probe.dependency = &dependency;
    float value = 10.0f;
    scene.Answer(value);
    (void)scene.Add();
    const auto applied = scene.Apply();
    REQUIRE(applied.outcome == AbilityEffectOutcome::Attached);
    scene.Calculate([&](const EffectCalculationContext&, EffectCaptureIndex) noexcept {
        CHECK(scene.Target().RemoveEffect(applied.effect).Error() == ErrorCode::Busy);
        dependency.Notify();
        return Result<float>::Success(20.0f);
    });
    REQUIRE(scene.Target().SetEffectLevel(applied.effect, 2.0f));
    CHECK(scene.MaxHealth() == 120.0f);
    CHECK(logs.Took(1, 0, "EffectDependency::Notify was called too early"));
}

TEST(AbilityMagnitudeCalculation_DecidesTheDuration) {
    CalculationScene scene;
    AbilityLogs logs;
    AbilityEffect& data = scene.assets.Edit(scene.effect);
    data.durationPolicy = EffectDurationPolicy::Timed;
    scene.assets.Link<AbilityEffect>(
        scene.effect, data.duration,
        ability_test::Calculated(scene.assets, scene.effect, &scene.probe, "mana", Side::Target));
    REQUIRE(scene.Target().SetAttributeBase(scene.keys.mana, 4.0f));
    const auto applied = scene.Apply();
    REQUIRE(applied.outcome == AbilityEffectOutcome::Attached);
    CHECK(scene.Target().EffectRemaining(applied.effect).Value() == 4.0f);
    // 기간이 기대는 것은 묻지 않는다. 남은 시간은 뒤에 바뀌지 않는다.
    CHECK(scene.probe.asked == 0);

    REQUIRE(scene.Target().SetAttributeBase(scene.keys.mana, 0.0f));
    CHECK(scene.Apply().refusal == AbilityEffectRefusal::InvalidDuration);
    CHECK(logs.Took(1, 0, "at least one millisecond"));
}

TEST(AbilityEffectDependency_NotifyCalculatesAgain) {
    CalculationScene scene;
    EffectDependency dependency(scene.world.system);
    // 아무도 기대지 않는다.
    dependency.Notify();
    float value = 30.0f;
    scene.Answer(value);
    scene.probe.dependency = &dependency;
    // 두 변경이 같은 것에 기댄다. 알림 한 번에 한 번씩만 셈한다.
    (void)scene.Add();
    (void)scene.Add();
    const auto applied = scene.Apply();
    CHECK(scene.MaxHealth() == 160.0f);
    value = 10.0f;
    CHECK(scene.MaxHealth() == 160.0f);
    uint32 calls = scene.probe.calls;
    dependency.Notify();
    CHECK(scene.MaxHealth() == 120.0f && scene.probe.calls == calls + 2);

    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    calls = scene.probe.calls;
    dependency.Notify();
    CHECK(scene.MaxHealth() == 100.0f && scene.probe.calls == calls);
}

// 대상이 달라 번호가 같은 두 효과도 함께 따라간다. 한쪽이 떨어져도 다른 쪽은 남는다.
TEST(AbilityEffectDependency_ServesManyTargets) {
    CalculationScene scene;
    EffectDependency dependency(scene.world.system);
    float value = 30.0f;
    scene.Answer(value);
    scene.probe.dependency = &dependency;
    (void)scene.Add();
    const auto applied = scene.Apply();
    const auto other = scene.Source().ApplyEffect(scene.Spec());
    REQUIRE(other && other.Value().effect.serial == applied.effect.serial);
    value = 10.0f;
    dependency.Notify();
    CHECK(scene.MaxHealth() == 110.0f);
    CHECK(scene.world.Current(scene.source, scene.keys.maxHealth) == 110.0f);

    REQUIRE(scene.world.world->DestroyComponent(scene.target));
    scene.Advance(0.25);
    value = 20.0f;
    dependency.Notify();
    CHECK(scene.world.Current(scene.source, scene.keys.maxHealth) == 120.0f);
}

TEST(AbilityEffectDependency_MayDieFirst) {
    CalculationScene scene;
    AbilityLogs logs;
    auto dependency = UniquePtr<EffectDependency>::TryMake(scene.world.system, scene.world.system);
    REQUIRE(dependency);
    float value = 30.0f;
    scene.Answer(value);
    scene.probe.dependency = dependency.Value().Get();
    (void)scene.Add();
    const auto applied = scene.Apply();
    dependency.Value().Reset();
    scene.probe.dependency = nullptr;
    value = 10.0f;
    CHECK(scene.MaxHealth() == 130.0f);
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(scene.MaxHealth() == 100.0f && logs.Took(0));
}

// 거두어 둔 동안에는 듣지 않고, 다시 켤 때 새로 셈한다.
TEST(AbilityEffectDependency_InhibitedEffectDoesNotListen) {
    CalculationScene scene;
    EffectDependency dependency(scene.world.system);
    scene.assets.AddTag(scene.assets.AddRule<EffectTagConditions>(scene.effect).ongoing.ignored,
                        "Team");
    float value = 30.0f;
    scene.Answer(value);
    scene.probe.dependency = &dependency;
    (void)scene.Add();
    (void)scene.Apply();
    CHECK(scene.MaxHealth() == 130.0f);
    REQUIRE(scene.Target().AddLooseTag(scene.world.Tag("Team")));
    CHECK(scene.MaxHealth() == 100.0f);
    const uint32 calls = scene.probe.calls;
    value = 10.0f;
    dependency.Notify();
    CHECK(scene.MaxHealth() == 100.0f && scene.probe.calls == calls);

    REQUIRE(scene.Target().RemoveLooseTag(scene.world.Tag("Team")));
    CHECK(scene.MaxHealth() == 110.0f);
    value = 20.0f;
    dependency.Notify();
    CHECK(scene.MaxHealth() == 120.0f);
}

// 다시 적용되어 쌓이면 무엇에 기대는지 다시 묻는다. 레벨만 고칠 때는 묻지 않는다.
TEST(AbilityEffectDependency_IsAskedAgainWhenTheEffectStacks) {
    CalculationScene scene;
    scene.assets.Edit(scene.effect).stacking = EffectStacking::ByTarget;
    EffectDependency first(scene.world.system);
    EffectDependency second(scene.world.system);
    float value = 10.0f;
    scene.Answer(value);
    scene.probe.dependency = &first;
    (void)scene.Add();
    const auto applied = scene.Apply();
    scene.probe.dependency = &second;
    (void)scene.Apply();
    CHECK(scene.MaxHealth() == 120.0f);
    value = 20.0f;
    first.Notify();
    CHECK(scene.MaxHealth() == 120.0f);
    second.Notify();
    CHECK(scene.MaxHealth() == 140.0f);

    const uint32 asked = scene.probe.asked;
    REQUIRE(scene.Target().SetEffectLevel(applied.effect, 2.0f));
    CHECK(scene.probe.asked == asked);
}

// 붙이지 못한 효과는 알림을 받지 않는다.
TEST(AbilityEffectDependency_AllocationFailureLeavesNoWatch) {
    CalculationScene scene;
    AbilityLogs logs;
    EffectDependency dependency(scene.world.system);
    scene.probe.dependency = &dependency;
    float value = 10.0f;
    scene.Answer(value);
    (void)scene.Add();
    const AbilityEffectSpec spec = scene.Spec();
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto applied = scene.Target().ApplyEffect(spec);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        if (applied) {
            CHECK(!finished || scene.MaxHealth() == 110.0f);
            REQUIRE(scene.Target().RemoveEffect(applied.Value().effect));
            continue;
        }

        CHECK(applied.Error() == ErrorCode::OutOfMemory);
        const uint32 calls = scene.probe.calls;
        dependency.Notify();
        CHECK(scene.probe.calls == calls);
        CHECK(scene.MaxHealth() == 100.0f && scene.Count() == 0);
    }
}

TEST(AbilityEffectDependency_TooEarlyWhileAttributesAreCalculated) {
    CalculationScene scene;
    AbilityLogs logs;
    EffectDependency dependency(scene.world.system);
    float value = 30.0f;
    scene.Answer(value);
    scene.probe.dependency = &dependency;
    (void)scene.Add();
    (void)scene.Apply();
    value = 10.0f;
    TestVitalsSet& set = scene.world.Attached<TestVitalsSet>(scene.target);
    set.hookData = &dependency;
    set.clampHook = [](const TestVitalsSet& vitals, const AttributeKey& attribute) noexcept {
        if (vitals.Is(attribute, vitals.mana)) {
            static_cast<EffectDependency*>(vitals.hookData)->Notify();
        }
    };
    REQUIRE(scene.Target().SetAttributeBase(scene.keys.mana, 1.0f));
    set.clampHook = nullptr;
    CHECK(scene.MaxHealth() == 130.0f);
    CHECK(logs.Took(1, 0, "EffectDependency::Notify was called too early"));
    dependency.Notify();
    CHECK(scene.MaxHealth() == 110.0f && logs.Took(0));
}

// 알림을 받은 쪽이 기대는 것 자체를 없앤다.
TEST(AbilityEffectDependency_MayDieWhileNotifying) {
    CalculationScene scene;
    auto dependency = UniquePtr<EffectDependency>::TryMake(scene.world.system, scene.world.system);
    REQUIRE(dependency);
    float value = 30.0f;
    scene.Answer(value);
    scene.probe.dependency = dependency.Value().Get();
    (void)scene.Add();
    (void)scene.Apply();
    auto function = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.world.system, [&](const AttributeChange&) noexcept { dependency.Value().Reset(); });
    REQUIRE(function);
    auto watch = scene.Target().WatchAttribute(scene.keys.maxHealth, Move(function.Value()));
    REQUIRE(watch);
    value = 10.0f;
    dependency.Value()->Notify();
    CHECK(!dependency.Value() && scene.MaxHealth() == 110.0f);
}

} // namespace ability_magnitude_calculation_tests_file
} // namespace
} // namespace rocks::test
