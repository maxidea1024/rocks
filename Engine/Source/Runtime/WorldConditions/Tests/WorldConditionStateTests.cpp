#include "WorldConditionTestSupport.h"

#include <WorldConditionsTestFixtures/TestConditionClock.h>
#include <WorldConditionsTestFixtures/TestConditionService.h>
#include <WorldConditionsTestFixtures/TestConditionUser.generated.h>
#include <WorldConditionsTestFixtures/TestConditionUser.h>
#include <WorldConditionsTestFixtures/TestDataCondition.generated.h>
#include <WorldConditionsTestFixtures/TestDataCondition.h>
#include <WorldConditionsTestFixtures/TestMood.generated.h>
#include <WorldConditionsTestFixtures/TestMood.h>
#include <WorldConditionsTestFixtures/TestSpecialUser.generated.h>
#include <WorldConditionsTestFixtures/TestSpecialUser.h>
#include <WorldConditionsTestFixtures/TestWeather.generated.h>
#include <WorldConditionsTestFixtures/TestWeather.h>

// 조건 식의 활성화·캐시·무효화·문맥이다(Docs/Design/SmartObject 2.4–2.6절).
namespace rocks::test {

namespace world_condition_state_tests_file {

namespace {

using namespace world_condition_fixture;
using world_condition_test::ConditionLogs;
using world_condition_test::ConditionScene;

// 식을 만들어 상태를 준비한다.
struct RunningConditions {
    explicit RunningConditions(ConditionScene& scene) noexcept
        : layout(MakeLayoutOrStop(scene)), state(scene.counting),
          context(scene.registry, scene.access, *layout) {
        auto made = scene.Build(layout);
        ready = made.IsOk() && state.Initialize(Move(made.Value())).IsOk();
    }

    static SharedPtr<const WorldConditionContextLayout>
    MakeLayoutOrStop(ConditionScene& scene) noexcept {
        auto made = scene.MakeLayout();
        if (!made) {
            platform::Fatal("The test layout could not be made");
        }

        return Move(made.Value());
    }

    SharedPtr<const WorldConditionContextLayout> layout;
    WorldConditionState state;
    WorldConditionContext context;
    bool ready = false;
};

} // namespace

TEST(WorldConditionState_EmptyExpressionIsTrue) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    RunningConditions run(scene);
    REQUIRE(run.ready);
    CHECK(!run.state.IsActive());
    CHECK(run.state.IsTrue(run.context));
    CHECK(run.state.Activate(run.context));
    CHECK(run.state.IsActive());
    CHECK(run.state.IsTrue(run.context));
    run.state.Deactivate(run.context);
    CHECK(!run.state.IsActive());
    CHECK(logs.Total() == 0);
}

TEST(WorldConditionState_CallsBeforeReady) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Add() != nullptr);
    RunningConditions run(scene);
    REQUIRE(run.ready);
    WorldConditionState blank(scene.counting);
    CHECK(!blank.IsInitialized());
    CHECK(!blank.Activate(run.context));
    CHECK(!blank.IsTrue(run.context));
    blank.Deactivate(run.context);
    CHECK(logs.Total() == 2);
    // 활성이 아니면 평가하지 않는다.
    CHECK(!run.state.IsTrue(run.context));
    CHECK(scene.probes[0].evaluations == 0);
    CHECK(logs.Count(LogLevel::Error, "can't be evaluated before they are activated") == 1);
    const auto refused = blank.Initialize(SharedPtr<const WorldConditionTemplate>());
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
}

TEST(WorldConditionState_ActivationOrderAndRepeat) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Add() != nullptr && scene.Add() != nullptr);
    RunningConditions run(scene);
    REQUIRE(run.ready);
    CHECK(run.state.Activate(run.context));
    CHECK(run.state.Activate(run.context));
    CHECK(scene.probes[0].activatedAt == 1 && scene.probes[1].activatedAt == 2);
    CHECK(scene.probes[0].activations == 1);
    // 활성인 상태는 다시 초기화하지 못한다.
    auto again = scene.Build(run.layout);
    REQUIRE(again.IsOk());
    const auto refused = run.state.Initialize(Move(again.Value()));
    CHECK(!refused && refused.Error() == ErrorCode::Busy);
    CHECK(run.state.IsActive());
    run.state.Deactivate(run.context);
    run.state.Deactivate(run.context);
    CHECK(scene.probes[1].deactivatedAt == 3 && scene.probes[0].deactivatedAt == 4);
    CHECK(scene.probes[0].deactivations == 1);
    CHECK(logs.Total() == 1);
}

TEST(WorldConditionState_FailedActivationIsRetried) {
    ConditionScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Add() != nullptr && scene.Add() != nullptr);
    REQUIRE(scene.Add() != nullptr && scene.Add() != nullptr);
    RunningConditions run(scene);
    REQUIRE(run.ready);
    scene.probes[2].activates = false;
    CHECK(!run.state.Activate(run.context));
    CHECK(!run.state.IsActive());
    // 성공한 조건만 거꾸로 비활성화하고, 뒤의 조건은 부르지 않는다.
    CHECK(scene.probes[1].deactivatedAt == 4 && scene.probes[0].deactivatedAt == 5);
    CHECK(scene.probes[2].deactivations == 0);
    CHECK(scene.probes[3].activations == 0);
    // 실패가 식을 통과시키지 않는다(SMOD5).
    CHECK(!run.state.IsTrue(run.context));
    scene.probes[2].activates = true;
    CHECK(run.state.Activate(run.context));
    CHECK(run.state.IsTrue(run.context));
    run.state.Deactivate(run.context);
}

TEST(WorldConditionState_CachesOnlyWhatMayBeCached) {
    ConditionScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Add() != nullptr && scene.Add() != nullptr);
    scene.probes[0].canBeCached = true;
    RunningConditions run(scene);
    REQUIRE(run.ready);
    REQUIRE(run.state.Activate(run.context));
    CHECK(run.state.IsTrue(run.context));
    scene.probes[0].answer = false;
    CHECK(run.state.IsTrue(run.context));
    CHECK(scene.probes[0].evaluations == 1);
    CHECK(scene.probes[1].evaluations == 2);
    scene.probes[1].answer = false;
    CHECK(!run.state.IsTrue(run.context));
    // 비활성화하면 캐시도 없어진다.
    run.state.Deactivate(run.context);
    scene.probes[1].answer = true;
    REQUIRE(run.state.Activate(run.context));
    CHECK(!run.state.IsTrue(run.context));
    CHECK(scene.probes[0].evaluations == 2);
    run.state.Deactivate(run.context);
}

TEST(WorldConditionState_CachesTheInvertedAnswer) {
    ConditionScene scene;
    REQUIRE(scene.Ready());
    TestWorldCondition* const inverted = scene.Add();
    REQUIRE(inverted != nullptr && scene.Add() != nullptr);
    inverted->invert = true;
    scene.probes[0].canBeCached = true;
    scene.probes[0].answer = false;
    RunningConditions run(scene);
    REQUIRE(run.ready);
    REQUIRE(run.state.Activate(run.context));
    // 둘째 조건이 캐시를 막으므로 두 번째 답은 첫 조건의 캐시에서 나온다.
    CHECK(run.state.IsTrue(run.context));
    CHECK(run.state.IsTrue(run.context));
    CHECK(scene.probes[0].evaluations == 1 && scene.probes[1].evaluations == 2);
    run.state.Deactivate(run.context);
}

TEST(WorldConditionState_InvalidationAsksOnlyThatCondition) {
    ConditionScene scene;
    REQUIRE(scene.Ready());
    TestWorldCondition* const first = scene.Add();
    REQUIRE(first != nullptr && scene.Add() != nullptr);
    first->invert = true;
    scene.probes[0].canBeCached = true;
    scene.probes[0].answer = false;
    scene.probes[1].canBeCached = true;
    RunningConditions run(scene);
    REQUIRE(run.ready);
    REQUIRE(run.state.Activate(run.context));
    CHECK(run.state.IsTrue(run.context));
    CHECK(run.state.IsTrue(run.context));
    CHECK(scene.probes[0].evaluations == 1 && scene.probes[1].evaluations == 1);
    // 상태를 옮겨도 손잡이는 같은 상태를 가리킨다.
    WorldConditionState moved(Move(run.state));
    CHECK(!run.state.IsActive());
    scene.probes[0].answer = true;
    CHECK(scene.probes[0].invalidator.Invalidate());
    CHECK(!moved.IsTrue(run.context));
    CHECK(scene.probes[0].evaluations == 2 && scene.probes[1].evaluations == 1);
    moved.Deactivate(run.context);
}

TEST(WorldConditionState_InvalidationWhileEvaluatingIsNotLost) {
    ConditionScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Add() != nullptr && scene.Add() != nullptr);
    scene.probes[0].canBeCached = true;
    scene.probes[0].invalidateWhileEvaluating = true;
    scene.probes[1].canBeCached = true;
    RunningConditions run(scene);
    REQUIRE(run.ready);
    REQUIRE(run.state.Activate(run.context));
    CHECK(run.state.IsTrue(run.context));
    scene.probes[0].invalidateWhileEvaluating = false;
    scene.probes[0].answer = false;
    CHECK(!run.state.IsTrue(run.context));
    CHECK(scene.probes[0].evaluations == 2 && scene.probes[1].evaluations == 1);
    // 이제는 식 전체가 캐시됐다.
    CHECK(!run.state.IsTrue(run.context));
    CHECK(scene.probes[0].evaluations == 2);
    run.state.Deactivate(run.context);
}

namespace {

// 정한 콜백에서 같은 상태의 함수 넷을 부른다.
struct ReentryAttempt {
    WorldConditionState* state = nullptr;
    SharedPtr<const WorldConditionTemplate> other;
    TestConditionCall during = TestConditionCall::Evaluate;
    uint32 refusals = 0;
};

void TryReentry(TestConditionProbe& probe, TestConditionCall call,
                WorldConditionContext& context) noexcept {
    ReentryAttempt& attempt = *static_cast<ReentryAttempt*>(probe.hookData);
    if (call != attempt.during) {
        return;
    }

    attempt.refusals += attempt.state->Activate(context) ? 0 : 1;
    attempt.refusals += attempt.state->IsTrue(context) ? 0 : 1;
    const auto initialized = attempt.state->Initialize(attempt.other);
    attempt.refusals += !initialized && initialized.Error() == ErrorCode::Busy ? 1 : 0;
    // 거절됐는지는 비활성화 횟수로 안다.
    attempt.state->Deactivate(context);
}

// 정한 콜백에서 그 상태를 없앤다.
struct StateRemoval {
    Optional<WorldConditionState> state;
    TestConditionCall during = TestConditionCall::Evaluate;
};

void RemoveState(TestConditionProbe& probe, TestConditionCall call,
                 WorldConditionContext&) noexcept {
    StateRemoval& removal = *static_cast<StateRemoval*>(probe.hookData);
    if (call == removal.during) {
        removal.state.Reset();
    }
}

// 다른 상태를 같은 문맥으로 평가한 뒤 자기 손잡이를 다시 만든다.
void EvaluateNested(TestConditionProbe& probe, TestConditionCall call,
                    WorldConditionContext& context) noexcept {
    if (call == TestConditionCall::Evaluate) {
        WorldConditionState& nested = *static_cast<WorldConditionState*>(probe.hookData);
        probe.answer = nested.IsTrue(context);
        probe.invalidator = context.MakeInvalidator();
    }
}

constexpr TestConditionCall AllCalls[] = {TestConditionCall::Activate, TestConditionCall::Evaluate,
                                          TestConditionCall::Deactivate};

} // namespace

TEST(WorldConditionState_ReentryIsRefused) {
    for (const TestConditionCall during : AllCalls) {
        ConditionLogs logs;
        ConditionScene scene;
        REQUIRE(scene.Ready());
        REQUIRE(scene.Add() != nullptr);
        RunningConditions run(scene);
        REQUIRE(run.ready);
        auto other = scene.Build(run.layout);
        REQUIRE(other.IsOk());
        ReentryAttempt attempt{&run.state, Move(other.Value()), during};
        scene.probes[0].hook = &TryReentry;
        scene.probes[0].hookData = &attempt;
        CHECK(run.state.Activate(run.context));
        CHECK(run.state.IsActive());
        CHECK(run.state.IsTrue(run.context));
        run.state.Deactivate(run.context);
        CHECK(!run.state.IsActive());
        CHECK(attempt.refusals == 3);
        CHECK(logs.Count(LogLevel::Error, "was called from a condition of the same state") == 4);
        CHECK(logs.Total() == 4);
        CHECK(scene.probes[0].activations == 1 && scene.probes[0].evaluations == 1 &&
              scene.probes[0].deactivations == 1);
        scene.probes[0].hook = nullptr;
    }
}

TEST(WorldConditionState_CallbackMayDestroyTheState) {
    for (const TestConditionCall during : AllCalls) {
        ConditionLogs logs;
        ConditionScene scene;
        REQUIRE(scene.Ready());
        REQUIRE(scene.Add() != nullptr && scene.Add() != nullptr && scene.Add() != nullptr);
        RunningConditions run(scene);
        REQUIRE(run.ready);
        StateRemoval removal{Optional<WorldConditionState>(Move(run.state)), during};
        scene.probes[1].hook = &RemoveState;
        scene.probes[1].hookData = &removal;
        const bool activated = removal.state->Activate(run.context);
        CHECK(activated == (during != TestConditionCall::Activate));
        if (during == TestConditionCall::Activate) {
            // 활성화한 둘을 거꾸로 비활성화하고 셋째는 부르지 않는다.
            CHECK(scene.probes[2].activations == 0);
            CHECK(scene.probes[1].deactivatedAt == 3 && scene.probes[0].deactivatedAt == 4);
        } else {
            CHECK(removal.state->IsTrue(run.context));
            CHECK(scene.probes[2].evaluations == 1);
        }

        if (during == TestConditionCall::Deactivate) {
            removal.state->Deactivate(run.context);
            for (const TestConditionProbe& probe : scene.probes) {
                CHECK(probe.deactivations == 1);
            }
        }

        CHECK(!removal.state.HasValue());
        // 평가하는 동안 없앤 활성 상태만 비활성화하지 못했다고 알린다.
        CHECK(logs.Total() == (during == TestConditionCall::Evaluate ? 1u : 0u));
        for (TestConditionProbe& probe : scene.probes) {
            CHECK(!probe.invalidator.IsValid());
            probe.hook = nullptr;
        }
    }
}

TEST(WorldConditionState_NestedEvaluationKeepsTheOuterCondition) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    // 안쪽 식은 첫 조건 하나다. 바깥 식은 첫 조건과 둘째 조건이다.
    REQUIRE(scene.Add() != nullptr);
    RunningConditions inner(scene);
    REQUIRE(inner.ready);
    TestConditionProbe& innerProbe = scene.probes[0];
    REQUIRE(scene.Clear());
    REQUIRE(scene.Add() != nullptr && scene.Add() != nullptr);
    auto outerQuery = scene.Build(inner.layout);
    REQUIRE(outerQuery.IsOk());
    WorldConditionState outer(scene.counting);
    REQUIRE(outer.Initialize(Move(outerQuery.Value())).IsOk());
    REQUIRE(inner.state.Activate(inner.context) && outer.Activate(inner.context));
    TestConditionProbe& nesting = scene.probes[2];
    scene.probes[1].canBeCached = true;
    nesting.canBeCached = true;
    nesting.hook = &EvaluateNested;
    nesting.hookData = &inner.state;
    CHECK(outer.IsTrue(inner.context));
    CHECK(innerProbe.evaluations == 1);
    // 다시 만든 손잡이는 바깥 식의 둘째 조건 것이다.
    innerProbe.answer = false;
    CHECK(outer.IsTrue(inner.context));
    CHECK(nesting.evaluations == 1);
    CHECK(nesting.invalidator.Invalidate());
    CHECK(!outer.IsTrue(inner.context));
    CHECK(nesting.evaluations == 2 && scene.probes[1].evaluations == 1);
    // 바깥 호출이 끝나면 콜백 밖이다.
    CHECK(!inner.context.MakeInvalidator().IsValid());
    CHECK(logs.Total() == 1);
    outer.Deactivate(inner.context);
    inner.state.Deactivate(inner.context);
}

TEST(WorldConditionState_StatesAreConstructedAndDestroyed) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    TestWorldCondition* const first = scene.Add();
    TestWorldCondition* const second = scene.Add();
    TestWorldCondition* const third = scene.Add();
    REQUIRE(first != nullptr && second != nullptr && third != nullptr);
    first->hasState = true;
    third->hasState = true;
    {
        RunningConditions run(scene);
        REQUIRE(run.ready);
        REQUIRE(run.state.Activate(run.context));
        CHECK(scene.probes[0].liveStates == 1 && scene.probes[2].liveStates == 1);
        CHECK(scene.probes[0].statesAligned && scene.probes[1].statesAligned &&
              scene.probes[2].statesAligned);
        CHECK(scene.probes[0].invalidator.IsValid());
        // 비활성화하지 않고 없앤다.
    }

    CHECK(scene.probes[0].liveStates == 0 && scene.probes[2].liveStates == 0);
    CHECK(scene.probes[0].deactivations == 0);
    CHECK(logs.Count(LogLevel::Error, "was destroyed while active") == 1);
    // 상태가 없어진 뒤의 무효화는 알리고 넘어간다.
    CHECK(!scene.probes[0].invalidator.IsValid());
    CHECK(!scene.probes[0].invalidator.Invalidate());
    CHECK(logs.Count(LogLevel::Warning, "after its state was destroyed") == 1);
    CHECK(!WorldConditionInvalidator().Invalidate());
    CHECK(logs.Total() == 2);
    for (TestConditionProbe& probe : scene.probes) {
        probe.invalidator = WorldConditionInvalidator();
    }

    CHECK(scene.counting.live == 0);
}

TEST(WorldConditionContext_RefusesAnotherLayout) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.Add() != nullptr);
    RunningConditions run(scene);
    REQUIRE(run.ready);
    auto other = scene.MakeLayout();
    REQUIRE(other.IsOk());
    WorldConditionContext context(scene.registry, scene.access, *other.Value());
    CHECK(!run.state.Activate(context));
    CHECK(scene.probes[0].activations == 0);
    REQUIRE(run.state.Activate(run.context));
    CHECK(!run.state.IsTrue(context));
    run.state.Deactivate(context);
    CHECK(run.state.IsActive());
    CHECK(logs.Count(LogLevel::Error, "made for another schema layout") == 3);
    run.state.Deactivate(run.context);
    // 활성이 아니면 비활성화는 아무것도 하지 않는다.
    run.state.Deactivate(context);
    CHECK(logs.Total() == 3);
}

TEST(WorldConditionContext_ChecksValueTypes) {
    ConditionScene scene;
    REQUIRE(scene.Ready());
    const WorldConditionDataDesc descs[] = {
        {"User", TypeIdOf<TestConditionUser>(), WorldConditionContextType::Dynamic},
        {"Mood", TypeIdOf<TestMood>(), WorldConditionContextType::Persistent},
        {"Special", TypeIdOf<TestSpecialUser>(), WorldConditionContextType::Dynamic}};
    scene.Schema()->descs = Span<const WorldConditionDataDesc>(descs);
    auto layout = scene.MakeLayout();
    REQUIRE(layout.IsOk());
    WorldConditionContext context(scene.registry, scene.access, *layout.Value());
    const auto user = layout.Value()->Find("User");
    const auto mood = layout.Value()->Find("Mood");
    const auto special = layout.Value()->Find("Special");
    CHECK(user.IsValid() && !user.IsPersistent() && mood.IsPersistent());
    CHECK(!layout.Value()->Find("Nobody").IsValid());

    const ObjectHandle plainUser = asset_test::Make<TestConditionUser>(
        scene.registry, TypeIdOf<TestConditionUser>(), scene.owner.Handle(), "PlainUser");
    const ObjectHandle specialUser = asset_test::Make<TestSpecialUser>(
        scene.registry, TypeIdOf<TestSpecialUser>(), scene.owner.Handle(), "SpecialUser");
    REQUIRE(!plainUser.IsNull() && !specialUser.IsNull());
    CHECK(context.SetObject("User", plainUser));
    CHECK(context.FindObject(user) == plainUser);
    CHECK(context.SetObject("User", specialUser));
    CHECK(context.FindObject(user) == specialUser);
    CHECK(context.SetObject("Special", specialUser));
    // 틀린 값은 앞 값도 지운다.
    CHECK(!context.SetObject("Special", plainUser));
    CHECK(context.FindObject(special).IsNull());
    CHECK(!context.SetObject("User", scene.schema.Handle()));
    CHECK(context.FindObject(user).IsNull());
    CHECK(context.SetObject("User", ObjectHandle{}));
    CHECK(!context.SetObject("Mood", plainUser));
    CHECK(!context.SetObject("Nobody", plainUser));

    const TestMood happy{};
    const TestWeather rainy{};
    CHECK(context.SetStruct("Mood", happy));
    CHECK(context.FindStruct<TestMood>(mood) == &happy);
    CHECK(context.FindStruct<TestWeather>(mood) == nullptr);
    CHECK(context.FindStruct<TestMood>(WorldConditionDataRef{}) == nullptr);
    CHECK(!context.SetStruct("Mood", rainy));
    CHECK(context.FindStruct<TestMood>(mood) == nullptr);
    CHECK(!context.SetStruct("User", happy));
    CHECK(!context.SetStruct("Nobody", happy));
}

TEST(WorldConditionContext_FeedsConditions) {
    ConditionScene scene;
    REQUIRE(scene.Ready());
    // 조건은 기반 클래스로 찾고 스키마는 파생 클래스를 준다.
    const WorldConditionDataDesc descs[] = {
        {"User", TypeIdOf<TestSpecialUser>(), WorldConditionContextType::Dynamic},
        {"Mood", TypeIdOf<TestMood>(), WorldConditionContextType::Dynamic}};
    scene.Schema()->descs = Span<const WorldConditionDataDesc>(descs);
    TestConditionProbe probe(scene.env.allocator);
    REQUIRE(scene.AddCondition<TestDataCondition>(&probe) != nullptr);
    RunningConditions run(scene);
    REQUIRE(run.ready);
    REQUIRE(run.state.Activate(run.context));
    CHECK(!run.state.IsTrue(run.context));
    CHECK(probe.seenText.View() == "");

    TestMood mood{};
    mood.happiness = 1;
    TestConditionClock clock;
    const ObjectHandle specialUser = asset_test::Make<TestSpecialUser>(
        scene.registry, TypeIdOf<TestSpecialUser>(), scene.owner.Handle(), "SpecialUser");
    CHECK(run.context.SetStruct("Mood", mood));
    CHECK(run.context.SetObject("User", specialUser));
    CHECK(run.context.SetService(clock));
    CHECK(run.state.IsTrue(run.context));
    CHECK(probe.seenText.View() == "Service User Mood");
    // Dynamic 값을 읽은 답은 캐시하지 않는다.
    mood.happiness = 0;
    CHECK(!run.state.IsTrue(run.context));
    CHECK(probe.evaluations == 3);
    run.state.Deactivate(run.context);
}

TEST(WorldConditionContext_Services) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.Ready());
    auto layout = scene.MakeLayout();
    REQUIRE(layout.IsOk());
    WorldConditionContext context(scene.registry, scene.access, *layout.Value());
    TestConditionService<0> first;
    TestConditionService<0> replacement;
    TestConditionService<1> second;
    TestConditionService<2> third;
    TestConditionService<3> fourth;
    TestConditionService<4> fifth;
    CHECK(context.FindService<TestConditionService<0>>() == nullptr);
    CHECK(context.SetService(first) && context.SetService(second));
    CHECK(context.SetService(third) && context.SetService(fourth));
    CHECK(context.SetService(replacement));
    CHECK(context.FindService<TestConditionService<0>>() == &replacement);
    CHECK(context.FindService<TestConditionService<3>>() == &fourth);
    CHECK(logs.Total() == 0);
    CHECK(!context.SetService(fifth));
    CHECK(context.FindService<TestConditionService<4>>() == nullptr);
    CHECK(logs.Count(LogLevel::Error, "can't hold more than 4 services") == 1);
    // 콜백 밖에서는 손잡이를 만들지 못한다.
    CHECK(!context.MakeInvalidator().IsValid());
    CHECK(logs.Count(LogLevel::Error, "only be made while a condition is being called") == 1);
}

} // namespace world_condition_state_tests_file

} // namespace rocks::test
