#include "AbilityActiveTestSupport.h"
#include "AbilityCalculationTestSupport.h"

#include <Abilities/AttributeChange.h>
#include <Abilities/AttributeExecution.h>
#include <Abilities/EffectDurationSet.generated.h>
#include <Abilities/EffectDurationSet.h>
#include <Abilities/EffectExecutionContext.h>
#include <Abilities/EffectExecutionOutput.h>
#include <Abilities/TagCountChange.h>
#include <Abilities/TagWatchKind.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

// 효과가 실행할 때마다 하는 계산이다(Docs/Design/Abilities 5.6절).
namespace rocks::test {
namespace {
namespace ability_effect_execution_tests_file {

using ability_test::AbilityLogs;
using ability_test::ActiveScene;
using ability_test::EffectEvents;
using ability_test::TestExecutionProbe;
using ability_test::TestVitalsSet;
using Context = EffectExecutionContext;
using Kind = AbilityEffectEventKind;
using Output = EffectExecutionOutput;
using Side = AttributeCaptureSide;

// effect는 즉시 효과다.
struct ExecutionScene : ActiveScene {
    ObjectHandle Add(TestExecutionProbe& to, StringView source = {},
                     StringView target = {}) noexcept {
        return ability_test::AddExecution(assets, effect, &to, source, target);
    }

    template <class Work>
    void Execute(TestExecutionProbe& to, Work work) noexcept {
        ability_test::Execute(world.system, to, Move(work));
    }

    // 대상의 마나에 amount를 더한다.
    void AddMana(TestExecutionProbe& to, float amount) noexcept {
        Execute(to, [this, amount](const Context&, Output& output) noexcept {
            output.Add(keys.mana, AttributeOp::Add, amount);
            return Result<void>::Success();
        });
    }

    // 마나에 magnitude를 하는 즉시 효과다.
    ObjectHandle Mark(AttributeOp op, float magnitude) noexcept {
        const ObjectHandle data = assets.Effect();
        (void)Change(data, "mana", op, magnitude);
        return data;
    }

    void MakePeriodic(float seconds) noexcept {
        MakeInfinite(effect).period.value = seconds;
    }
};

// 붙은 효과가 끝까지 probe를 쓰므로 장면보다 먼저 만든다.
struct Probes {
    TestExecutionProbe first;
    TestExecutionProbe second;
};

// 변경 목록이 먼저이고, 뒤의 계산은 앞의 계산이 바꾼 수치를 읽는다.
TEST(AbilityEffectExecution_RunsInOrder) {
    Probes probes;
    ExecutionScene scene;
    (void)scene.Change(scene.effect, "mana", AttributeOp::Add, 10.0f);
    (void)scene.Add(probes.first, {}, "mana");
    (void)scene.Add(probes.second, {}, "mana");
    scene.Execute(probes.first, [&](const Context& context, Output& output) noexcept {
        CHECK(context.Read(probes.first.target).Value() == 60.0f);
        output.Add(scene.keys.mana, AttributeOp::Multiply, 2.0f);
        output.Add(scene.keys.mana, AttributeOp::Add, 5.0f);
        // 계산이 끝난 뒤에 한다.
        CHECK(context.Read(probes.first.target).Value() == 60.0f);
        return Result<void>::Success();
    });
    scene.Execute(probes.second, [&](const Context& context, Output& output) noexcept {
        CHECK(context.Read(probes.second.target).Value() == 125.0f);
        output.Add(scene.keys.mana, AttributeOp::Add, 1.0f);
        return Result<void>::Success();
    });
    EffectEvents events;
    const AbilityWatchHandle watch = scene.Record(scene.target, events);
    (void)scene.Apply();
    CHECK(scene.Mana() == 126.0f && events.Took({Kind::Executed, Kind::Applied}));
    CHECK(probes.first.calls == 1 && probes.second.calls == 1);
}

// 원본의 공격으로 대상의 체력을 깎는다. 원본은 만들 때의 수, 대상은 지금의 수다.
TEST(AbilityEffectExecution_ReadsBothSides) {
    Probes probes;
    ExecutionScene scene;
    (void)scene.Add(probes.first, "mana", "mana");
    const AbilitySystemComponent* expected = &scene.Target();
    scene.Execute(probes.first, [&](const Context& context, Output& output) noexcept {
        const float attack = context.Read(probes.first.source).ValueOr(0.0f);
        const float armor = context.Read(probes.first.target).ValueOr(0.0f);
        CHECK(&context.Target() == expected && context.Source() == &scene.Source());
        CHECK(context.Effect().IsNull());
        output.Add(scene.keys.health, AttributeOp::Add, armor - attack);
        // 대상에 없는 수치는 넘긴다.
        output.Add(AttributeKey::Of<EffectDurationSet>("outgoing"), AttributeOp::Add, 1.0f);
        return Result<void>::Success();
    });
    AbilityLogs logs;
    const AbilityEffectSpec spec = scene.Spec();
    REQUIRE(scene.Source().SetAttributeBase(scene.keys.mana, 1000.0f));
    REQUIRE(scene.Target().SetAttributeBase(scene.keys.mana, 20.0f));
    (void)scene.Apply(spec);
    CHECK(scene.Health() == 70.0f && logs.Took(0));

    // 마나가 없는 대상이다. 빈 값을 읽고, 줄 수치도 없다.
    AbilitySystemComponent& empty = scene.world.Abilities(scene.world.Make());
    expected = &empty;
    const auto bare = empty.ApplyEffect(spec);
    CHECK(bare && bare.Value().outcome == AbilityEffectOutcome::Executed && logs.Took(0));
}

TEST(AbilityEffectExecution_ScalesByStacksUnlessHandled) {
    Probes probes;
    ExecutionScene scene;
    (void)scene.Add(probes.first);
    bool handles = false;
    scene.Execute(probes.first, [&](const Context& context, Output& output) noexcept {
        CHECK(context.StackCount() == 3);
        output.Add(scene.keys.mana, AttributeOp::Add, 10.0f);
        if (handles) {
            output.HandleStacks();
        }

        return Result<void>::Success();
    });
    const auto apply = [&]() noexcept {
        REQUIRE(scene.Target().SetAttributeBase(scene.keys.mana, 0.0f));
        AbilityEffectSpec spec = scene.Spec();
        REQUIRE(spec.SetStackCount(3));
        (void)scene.Apply(spec);
    };
    apply();
    CHECK(scene.Mana() == 30.0f);
    handles = true;
    apply();
    CHECK(scene.Mana() == 10.0f);
    handles = false;
    scene.assets.Edit(scene.effect).scaleByStacks = false;
    apply();
    CHECK(scene.Mana() == 10.0f);
}

TEST(AbilityEffectExecution_RunsEveryPeriod) {
    Probes probes;
    ExecutionScene scene;
    (void)scene.Add(probes.first, {}, "mana");
    scene.MakePeriodic(1.0f);
    AbilityEffectHandle seen;
    scene.Execute(probes.first, [&](const Context& context, Output& output) noexcept {
        seen = context.Effect();
        output.Add(scene.keys.mana, AttributeOp::Add,
                   context.Read(probes.first.target).ValueOr(0.0f));
        return Result<void>::Success();
    });
    const auto applied = scene.Apply();
    CHECK(scene.Mana() == 100.0f && seen == applied.effect);
    scene.Advance(1.0);
    CHECK(scene.Mana() == 200.0f && probes.first.calls == 2);
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    scene.Advance(1.0);
    // 바탕값에 한 것은 남는다.
    CHECK(scene.Mana() == 200.0f && probes.first.calls == 2);
}

// 실패한 계산이 낸 것은 모두 버린다. 나머지는 한다.
TEST(AbilityEffectExecution_FailureDropsItsOutput) {
    Probes probes;
    ExecutionScene scene;
    AbilityLogs logs;
    (void)scene.Change(scene.effect, "mana", AttributeOp::Add, 1.0f);
    const ObjectHandle entry = scene.Add(probes.first);
    (void)ability_test::AddEntryLink(scene.assets, entry, scene.Mark(AttributeOp::Add, 100.0f));
    (void)scene.Add(probes.second);
    scene.AddMana(probes.second, 2.0f);
    enum class Failing : uint8 {
        Error,
        NotFinite,
        NoAttribute,
        StackedNotFinite
    };
    for (const Failing failing :
         {Failing::Error, Failing::NotFinite, Failing::NoAttribute, Failing::StackedNotFinite}) {
        scene.Execute(probes.first, [&, failing](const Context&, Output& output) noexcept {
            output.ApplyLinks();
            output.Add(scene.keys.mana, AttributeOp::Add, 50.0f);
            if (failing == Failing::NotFinite) {
                output.Add(scene.keys.mana, AttributeOp::Add,
                           platform::PlatformMath::QuietNaN<float>());
            } else if (failing == Failing::NoAttribute) {
                output.Add(AttributeKey{}, AttributeOp::Add, 1.0f);
            } else if (failing == Failing::StackedNotFinite) {
                output.Add(scene.keys.mana, AttributeOp::Add, 3.0e38f);
            }

            // 실패한 뒤에 낸 것이 앞의 실패를 지우지 않는다.
            output.Add(scene.keys.mana, AttributeOp::Add, 1.0f);
            return failing == Failing::Error ? Result<void>::Failure(ErrorCode::NotReady)
                                             : Result<void>::Success();
        });
        REQUIRE(scene.Target().SetAttributeBase(scene.keys.mana, 0.0f));
        AbilityEffectSpec spec = scene.Spec();
        REQUIRE(spec.SetStackCount(2));
        (void)scene.Apply(spec);
        CHECK(scene.Mana() == 6.0f);
        CHECK(logs.Took(1, 0,
                        failing == Failing::Error
                            ? "skips its execution 0, which failed: NotReady"
                            : "skips its execution 0, which failed: InvalidArgument"));
    }
}

// 계산이 부른 항목의 효과만, 변경을 모두 한 뒤에 건다.
TEST(AbilityEffectExecution_AppliesItsLinks) {
    Probes probes;
    ExecutionScene scene;
    const ObjectHandle entry = scene.Add(probes.first);
    (void)ability_test::AddEntryLink(scene.assets, entry, scene.Mark(AttributeOp::Multiply, 2.0f));
    EffectLink& forTeam =
        ability_test::AddEntryLink(scene.assets, entry, scene.Mark(AttributeOp::Add, 1000.0f));
    scene.assets.AddTag(forTeam.requiredSourceTags, "Team");
    (void)scene.Add(probes.second);
    bool links = false;
    scene.Execute(probes.first, [&](const Context&, Output& output) noexcept {
        if (links) {
            output.ApplyLinks();
        }

        return Result<void>::Success();
    });
    // 이어지는 효과가 없는 항목이다. 불러도 아무 일도 없다.
    scene.Execute(probes.second, [&](const Context&, Output& output) noexcept {
        output.Add(scene.keys.mana, AttributeOp::Add, 10.0f);
        output.ApplyLinks();
        return Result<void>::Success();
    });
    (void)scene.Apply();
    CHECK(scene.Mana() == 60.0f);
    links = true;
    (void)scene.Apply();
    CHECK(scene.Mana() == 140.0f);
    REQUIRE(scene.Source().AddLooseTag(scene.world.Tag("Team")));
    (void)scene.Apply();
    CHECK(scene.Mana() == 1300.0f);
}

// 계산이 없는 항목은 실행할 때마다 건다. 레벨과 문맥만 넘긴다.
TEST(AbilityEffectExecution_EntryWithoutCalculationAlwaysLinks) {
    ExecutionScene scene;
    const Name amount = scene.assets.Text("Amount");
    const ObjectHandle data = scene.assets.Effect();
    const ObjectHandle given = scene.assets.Sub<CallerMagnitude>(data);
    CallerMagnitude& magnitude = scene.assets.Get<CallerMagnitude>(given);
    magnitude.name = amount;
    magnitude.optional = true;
    magnitude.fallback = 1.0f;
    (void)scene.assets.Modifier(data, "mana", AttributeOp::Add, given);
    (void)ability_test::AddEntryLink(scene.assets,
                                     ability_test::AddEntry(scene.assets, scene.effect), data);
    scene.MakePeriodic(1.0f);
    EffectEvents events;
    float level = 0.0f;
    const AbilityWatchHandle watch =
        scene.Watch(scene.target, [&](const AbilityEffectEvent& event) noexcept {
            events.Add(event);
            if (event.kind == Kind::Executed && event.effect.IsNull()) {
                level = event.level;
            }
        });
    AbilityEffectSpec spec = scene.Spec(4.0f);
    REQUIRE(spec.SetCallerValue(amount, 100.0f));
    (void)scene.Apply(spec);
    CHECK(scene.Mana() == 51.0f && level == 4.0f);
    scene.Advance(1.0);
    CHECK(scene.Mana() == 52.0f);
}

// 주기 효과가 실행하며 붙인 효과는 주기 효과와 함께 떨어진다.
TEST(AbilityEffectExecution_LinkedEffectEndsWithItsOwner) {
    ExecutionScene scene;
    const ObjectHandle buff = scene.assets.Effect();
    (void)scene.Change(buff, "maxHealth", AttributeOp::Add, 10.0f);
    (void)scene.MakeInfinite(buff);
    const ObjectHandle entry = ability_test::AddEntry(scene.assets, scene.effect);
    ability_test::AddEntryLink(scene.assets, entry, buff).endWithOwner = true;
    scene.MakePeriodic(1.0f);
    const auto applied = scene.Apply();
    scene.Advance(1.0);
    CHECK(scene.MaxHealth() == 120.0f && scene.Count() == 3);
    REQUIRE(scene.Target().RemoveEffect(applied.effect));
    CHECK(scene.MaxHealth() == 100.0f && scene.Count() == 0);
}

// 계산이 읽는 수치만 고친다. 대상의 수치도, 다른 항목이 읽는 것도 그대로다.
TEST(AbilityEffectExecution_CaptureModifiersChangeWhatItReads) {
    Probes probes;
    ExecutionScene scene;
    const ObjectHandle entry = scene.Add(probes.first, "mana", "mana");
    (void)scene.Add(probes.second, "mana", "mana");
    const auto change = [&](Side side, AttributeOp op, float value) noexcept -> decltype(auto) {
        return ability_test::AddCaptureModifier(scene.assets, entry, "mana", side, op,
                                                scene.assets.Leveled(entry, value));
    };
    change(Side::Target, AttributeOp::Multiply, 0.5f);
    change(Side::Target, AttributeOp::Add, 10.0f);
    scene.assets.AddTag(change(Side::Target, AttributeOp::Add, 1000.0f).targetTags.required,
                        "Team");
    scene.assets.AddTag(change(Side::Source, AttributeOp::Add, 3.0f).sourceTags.ignored,
                        "State.Rooted");
    // 고치기 전의 대상 마나를 읽는다. 뒤의 단계에 더한다.
    ability_test::AddCaptureModifier(scene.assets, entry, "mana", Side::Target, AttributeOp::Add,
                                     scene.assets.FromAttribute(entry, "mana", Side::Target))
        .channel = 2;
    float source = 0.0f;
    float target = 0.0f;
    scene.Execute(probes.first, [&](const Context& context, Output&) noexcept {
        source = context.Read(probes.first.source).Value();
        target = context.Read(probes.first.target).Value();
        CHECK(context.Read(probes.first.target, {.value = AttributeCaptureValue::Base}).Value() ==
              50.0f);
        return Result<void>::Success();
    });
    scene.Execute(probes.second, [&](const Context& context, Output&) noexcept {
        CHECK(context.Read(probes.second.source).Value() == 50.0f);
        CHECK(context.Read(probes.second.target).Value() == 50.0f);
        return Result<void>::Success();
    });
    (void)scene.Apply();
    // (50 + 10) × 0.5 + 50이다.
    CHECK(source == 53.0f && target == 80.0f && probes.second.calls == 1);
    CHECK(scene.Mana() == 50.0f);

    REQUIRE(scene.Source().AddLooseTag(scene.world.Tag("State.Rooted")));
    REQUIRE(scene.Target().AddLooseTag(scene.world.Tag("Team")));
    (void)scene.Apply();
    CHECK(source == 50.0f && target == 580.0f);
}

TEST(AbilityEffectExecution_CaptureModifierWithoutMagnitudeSkipsTheExecution) {
    Probes probes;
    ExecutionScene scene;
    AbilityLogs logs;
    const ObjectHandle entry = scene.Add(probes.first, {}, "mana");
    const ObjectHandle given = scene.assets.Sub<CallerMagnitude>(entry);
    scene.assets.Get<CallerMagnitude>(given).name = scene.assets.Text("Amount");
    (void)ability_test::AddCaptureModifier(scene.assets, entry, "mana", Side::Target,
                                           AttributeOp::Add, given);
    (void)scene.Add(probes.second);
    scene.AddMana(probes.second, 1.0f);
    (void)scene.Apply();
    CHECK(probes.first.calls == 0 && scene.Mana() == 51.0f);
    CHECK(logs.Took(2, 0, "skips its execution 0"));
}

// World의 seed가 같으면 같은 난수다.
TEST(AbilityEffectExecution_RandomRepeats) {
    constexpr usize Rolls = 8;
    float seen[2][Rolls] = {};
    for (float (&rolls)[Rolls] : seen) {
        Probes probes;
        ExecutionScene scene;
        (void)scene.Add(probes.first);
        usize count = 0;
        scene.Execute(probes.first, [&](const Context& context, Output&) noexcept {
            const float roll = context.RandomFloat();
            CHECK(roll >= 0.0f && roll < 1.0f);
            rolls[count++] = roll;
            return Result<void>::Success();
        });
        for (usize roll = 0; roll < Rolls; ++roll) {
            (void)scene.Apply();
        }
    }

    usize different = 0;
    for (usize roll = 0; roll < Rolls; ++roll) {
        CHECK(seen[0][roll] == seen[1][roll]);
        different += seen[0][roll] == seen[0][0] ? 0u : 1u;
    }

    CHECK(different > 0);
}

// 계산이 없는 항목이 자기 자신을 가리킨다. 실행할 때마다 하나씩 쌓인다.
TEST(AbilityEffectExecution_StacksItselfEveryPeriod) {
    ExecutionScene scene;
    AbilityLogs logs;
    AbilityEffect& data = scene.assets.Edit(scene.effect);
    data.stacking = EffectStacking::ByTarget;
    data.stackPeriod = EffectStackPeriod::Keep;
    (void)scene.Change(scene.effect, "mana", AttributeOp::Add, 1.0f);
    (void)ability_test::AddEntryLink(
        scene.assets, ability_test::AddEntry(scene.assets, scene.effect), scene.effect);
    scene.MakePeriodic(1.0f);
    const auto applied = scene.Apply();
    CHECK(scene.Target().EffectStackCount(applied.effect) == 2 && scene.Mana() == 51.0f);
    scene.Advance(1.0);
    CHECK(scene.Target().EffectStackCount(applied.effect) == 3 && scene.Mana() == 53.0f);
    CHECK(scene.Count() == 1 && logs.Took(0));
}

// 수치의 알림이 간 뒤에 고른 효과를 건다.
TEST(AbilityEffectExecution_TellsItsChangesBeforeItsLinks) {
    Probes probes;
    ExecutionScene scene;
    const ObjectHandle entry = scene.Add(probes.first);
    (void)ability_test::AddEntryLink(scene.assets, entry, scene.Mark(AttributeOp::Add, 100.0f));
    scene.Execute(probes.first, [&](const Context&, Output& output) noexcept {
        output.Add(scene.keys.mana, AttributeOp::Add, 1.0f);
        output.ApplyLinks();
        return Result<void>::Success();
    });
    float seen[4] = {};
    usize count = 0;
    auto function = AbilitySystemComponent::AttributeWatcher::TryCreate(
        scene.world.system, [&](const AttributeChange& change) noexcept {
            if (count < 4) {
                seen[count++] = change.now;
            }
        });
    REQUIRE(function);
    auto watch = scene.Target().WatchAttribute(scene.keys.mana, Move(function.Value()));
    REQUIRE(watch);
    (void)scene.Apply();
    CHECK(count == 2 && seen[0] == 51.0f && seen[1] == 151.0f);
}

// 실행하는 동안 묶음의 코드가 그 효과를 지우면 고른 효과를 걸지 않는다.
TEST(AbilityEffectExecution_RemovedEffectAppliesNoLinks) {
    Probes probes;
    ExecutionScene scene;
    AbilityLogs logs;
    const ObjectHandle entry = scene.Add(probes.first);
    (void)ability_test::AddEntryLink(scene.assets, entry, scene.Mark(AttributeOp::Add, 100.0f));
    scene.Execute(probes.first, [&](const Context&, Output& output) noexcept {
        output.Add(scene.keys.mana, AttributeOp::Add, 1.0f);
        output.ApplyLinks();
        return Result<void>::Success();
    });
    scene.MakePeriodic(1.0f);
    scene.assets.Edit(scene.effect).executeOnApply = false;
    (void)scene.Apply();
    TestVitalsSet& set = scene.world.Attached<TestVitalsSet>(scene.target);
    set.hookData = &scene;
    set.executedHook = [](TestVitalsSet& vitals, const AttributeExecution& execution) noexcept {
        CHECK(
            static_cast<ExecutionScene*>(vitals.hookData)->Target().RemoveEffect(execution.effect));
    };
    scene.Advance(1.0);
    CHECK(scene.Mana() == 51.0f && scene.Count() == 0 && logs.Took(0));
}

// 배수 하나를 쌓인 수 1로 곱해도 작은 값이 사라지지 않는다.
TEST(AbilityEffectExecution_KeepsSmallMagnitudes) {
    constexpr float Small = 1.0e-8f;
    Probes probes;
    ExecutionScene scene;
    AbilityLogs logs;
    (void)scene.Add(probes.first);
    scene.Execute(probes.first, [&](const Context&, Output& output) noexcept {
        output.Add(scene.keys.mana, AttributeOp::Multiply, Small);
        return Result<void>::Success();
    });
    (void)scene.Apply();
    CHECK(scene.Mana() == 50.0f * Small && logs.Took(0));
}

// 계산 안에서는 수치도 효과도 바꾸지 못한다. 태그는 바꿀 수 있고, 알림은 적용이 끝날 때 간다.
TEST(AbilityEffectExecution_CannotChangeTheTarget) {
    Probes probes;
    ExecutionScene scene;
    AbilityLogs logs;
    const ObjectHandle buff = scene.assets.Effect();
    (void)scene.MakeInfinite(buff);
    const AbilityEffectSpec other = scene.SpecOf(buff, scene.source);
    const auto attached = scene.Apply(other);
    (void)scene.Add(probes.first);
    const tags::TagId team = scene.world.Tag("Team");
    uint32 told = 0;
    auto function = AbilitySystemComponent::TagWatcher::TryCreate(
        scene.world.system, [&](const TagCountChange&) noexcept { ++told; });
    REQUIRE(function);
    auto watch = scene.Source().WatchTag(team, TagWatchKind::Presence, Move(function.Value()));
    REQUIRE(watch);
    scene.Execute(probes.first, [&](const Context&, Output&) noexcept {
        AbilitySystemComponent& target = scene.Target();
        CHECK(target.SetAttributeBase(scene.keys.mana, 1.0f).Error() == ErrorCode::Busy);
        CHECK(target.ApplyEffect(other).Error() == ErrorCode::Busy);
        CHECK(target.RemoveEffect(attached.effect).Error() == ErrorCode::Busy);
        CHECK(target.SetEffectLevel(attached.effect, 2.0f).Error() == ErrorCode::Busy);
        CHECK(scene.Source().ApplyEffect(other).Error() == ErrorCode::Busy);
        CHECK(scene.Source().AddLooseTag(team));
        CHECK(told == 0);
        return Result<void>::Success();
    });
    (void)scene.Apply();
    CHECK(probes.first.calls == 1 && told == 1);
    CHECK(scene.Mana() == 50.0f && scene.Count() == 1 && logs.Took(0));
}

// 계산이 컴포넌트를 없애라고 해도 이번 적용은 끝까지 한다. 컴포넌트는 그 뒤에 떠난다.
TEST(AbilityEffectExecution_ComponentMayBeDestroyedInsideACalculation) {
    for (const bool periodic : {false, true}) {
        Probes probes;
        ExecutionScene scene;
        AbilityLogs logs;
        (void)scene.Add(probes.first);
        (void)scene.Add(probes.second);
        scene.Execute(probes.first, [&](const Context&, Output& output) noexcept {
            CHECK(scene.world.world->DestroyComponent(scene.target));
            output.Add(scene.keys.mana, AttributeOp::Add, 1.0f);
            return Result<void>::Success();
        });
        scene.AddMana(probes.second, 2.0f);
        if (periodic) {
            scene.MakePeriodic(1.0f);
        }

        (void)scene.Apply();
        CHECK(probes.second.calls == 1 && scene.Mana() == 53.0f);
        REQUIRE(scene.world.world->Settle());
        CHECK(!scene.world.world->Resolve<AbilitySystemComponent>(scene.target));
        CHECK(logs.Took(0));
    }
}

// 메모리가 모자라 하지 못한 것이 있으면 적용이 실패하거나 Error가 남는다.
TEST(AbilityEffectExecution_AllocationFailureIsNeverSilent) {
    Probes probes;
    ExecutionScene scene;
    AbilityLogs logs;
    const ObjectHandle entry = scene.Add(probes.first, {}, "mana");
    (void)ability_test::AddCaptureModifier(scene.assets, entry, "mana", Side::Target,
                                           AttributeOp::Add, scene.assets.Leveled(entry, 1.0f));
    scene.Execute(probes.first, [&](const Context& context, Output& output) noexcept {
        CHECK(context.Read(probes.first.target).Value() == 1.0f);
        output.Add(scene.keys.mana, AttributeOp::Add, 1.0f);
        output.Add(scene.keys.health, AttributeOp::Add, -1.0f);
        return Result<void>::Success();
    });
    const AbilityEffectSpec spec = scene.Spec();
    uint32 skipped = 0;
    bool finished = false;
    for (usize attempt = 1; !finished; ++attempt) {
        REQUIRE(scene.Target().SetAttributeBase(scene.keys.mana, 0.0f));
        REQUIRE(scene.Target().SetAttributeBase(scene.keys.health, 100.0f));
        scene.world.memory.FailOnAttempt(attempt);
        const auto applied = scene.Target().ApplyEffect(spec);
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        const bool untouched = scene.Mana() == 0.0f && scene.Health() == 100.0f;
        const bool complete = scene.Mana() == 1.0f && scene.Health() == 99.0f;
        const bool reported = !logs.Took(0);
        if (!applied) {
            CHECK(untouched && !finished && applied.Error() == ErrorCode::OutOfMemory);
        } else if (!complete) {
            CHECK(reported);
            ++skipped;
        }

        CHECK(!finished || (complete && !reported));
    }

    CHECK(skipped > 0);
}

} // namespace ability_effect_execution_tests_file
} // namespace
} // namespace rocks::test
