#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <Object/TypeLease.h>
#include <WorldConditions/WorldConditionBuildContext.h>
#include <WorldConditions/WorldConditionContext.h>
#include <WorldConditions/WorldConditionState.h>
#include <WorldConditions/WorldRuntimeConditionWithState.h>
#include <WorldConditionsTestFixtures/TestConditionClock.h>
#include <WorldConditionsTestFixtures/TestConditionSchema.h>
#include <WorldConditionsTestFixtures/TestConditionUser.generated.h>
#include <WorldConditionsTestFixtures/TestConditionUser.h>
#include <WorldConditionsTestFixtures/TestDataCondition.h>
#include <WorldConditionsTestFixtures/TestMood.generated.h>
#include <WorldConditionsTestFixtures/TestMood.h>
#include <WorldConditionsTestFixtures/TestRefusedCondition.generated.h>
#include <WorldConditionsTestFixtures/TestWorldCondition.h>

// 시험 조건의 실행 몫이다(Docs/Design/SmartObject 2.7절).
namespace rocks::world_condition_fixture {

namespace {

constexpr usize TestStateAlignment = 32;

// 정렬을 확인하고 산 수를 세는 상태다.
struct alignas(TestStateAlignment) TestConditionStateValue {
    ~TestConditionStateValue() noexcept {
        if (probe != nullptr) {
            --probe->liveStates;
        }
    }

    TestConditionProbe* probe = nullptr;
};

// 뒤 상태 앞에 빈 바이트가 생기게 하는 작은 상태다.
struct SmallTestState {
    uint32 value = 0;
};

void CallHook(TestConditionProbe& probe, TestConditionCall call,
              WorldConditionContext& context) noexcept {
    if (probe.hook != nullptr) {
        probe.hook(probe, call, context);
    }
}

uint32 NextSequence(TestConditionProbe& probe) noexcept {
    return probe.sequence != nullptr ? ++*probe.sequence : 0;
}

bool RecordActivate(TestConditionProbe& probe, WorldConditionContext& context) noexcept {
    ++probe.activations;
    probe.activatedAt = NextSequence(probe);
    probe.invalidator = context.MakeInvalidator();
    CallHook(probe, TestConditionCall::Activate, context);
    return probe.activates;
}

WorldConditionResult RecordEvaluate(TestConditionProbe& probe,
                                    WorldConditionContext& context) noexcept {
    ++probe.evaluations;
    if (probe.invalidateWhileEvaluating) {
        (void)probe.invalidator.Invalidate();
    }

    CallHook(probe, TestConditionCall::Evaluate, context);
    return WorldConditionResult{probe.answer, probe.canBeCached};
}

void RecordDeactivate(TestConditionProbe& probe, WorldConditionContext& context) noexcept {
    ++probe.deactivations;
    probe.deactivatedAt = NextSequence(probe);
    CallHook(probe, TestConditionCall::Deactivate, context);
}

class PlainTestRuntime final : public WorldRuntimeCondition {
public:
    explicit PlainTestRuntime(TestConditionProbe& probe) noexcept : probe_(probe) {
    }

    bool Activate(WorldConditionContext& context, void* state) const noexcept override {
        probe_.statesAligned = probe_.statesAligned && state == nullptr;
        return RecordActivate(probe_, context);
    }

    WorldConditionResult Evaluate(WorldConditionContext& context, void*) const noexcept override {
        return RecordEvaluate(probe_, context);
    }

    void Deactivate(WorldConditionContext& context, void*) const noexcept override {
        RecordDeactivate(probe_, context);
    }

private:
    TestConditionProbe& probe_;
};

class StatefulTestRuntime final : public WorldRuntimeConditionWithState<TestConditionStateValue> {
public:
    explicit StatefulTestRuntime(TestConditionProbe& probe) noexcept : probe_(probe) {
    }

protected:
    bool ActivateWith(WorldConditionContext& context,
                      TestConditionStateValue& state) const noexcept override {
        if (state.probe == nullptr) {
            state.probe = &probe_;
            ++probe_.liveStates;
        }

        probe_.statesAligned =
            probe_.statesAligned && reinterpret_cast<usize>(&state) % TestStateAlignment == 0;
        return RecordActivate(probe_, context);
    }

    WorldConditionResult EvaluateWith(WorldConditionContext& context,
                                      TestConditionStateValue&) const noexcept override {
        return RecordEvaluate(probe_, context);
    }

    void DeactivateWith(WorldConditionContext& context,
                        TestConditionStateValue&) const noexcept override {
        RecordDeactivate(probe_, context);
    }

private:
    TestConditionProbe& probe_;
};

class SmallTestRuntime final : public WorldRuntimeConditionWithState<SmallTestState> {
protected:
    bool ActivateWith(WorldConditionContext&, SmallTestState& state) const noexcept override {
        ++state.value;
        return true;
    }

    WorldConditionResult EvaluateWith(WorldConditionContext&,
                                      SmallTestState& state) const noexcept override {
        return WorldConditionResult{state.value == 1, false};
    }

    void DeactivateWith(WorldConditionContext&, SmallTestState& state) const noexcept override {
        --state.value;
    }
};

class DataTestRuntime final : public WorldRuntimeCondition {
public:
    DataTestRuntime(TestConditionProbe& probe, WorldConditionDataRef mood,
                    WorldConditionDataRef user) noexcept
        : probe_(probe), mood_(mood), user_(user) {
    }

    WorldConditionResult Evaluate(WorldConditionContext& context, void*) const noexcept override {
        ++probe_.evaluations;
        const TestMood* const mood = context.FindStruct<TestMood>(mood_);
        const auto* const service = context.FindService<TestConditionClock>();
        (void)probe_.seenText.TryAssign(service != nullptr ? "Service " : "");
        (void)probe_.seenText.TryAppend(context.FindObject(user_).IsNull() ? "" : "User ");
        (void)probe_.seenText.TryAppend(mood != nullptr ? "Mood" : "");
        return WorldConditionResult{mood != nullptr && mood->happiness > 0, mood_.IsPersistent()};
    }

private:
    TestConditionProbe& probe_;
    WorldConditionDataRef mood_;
    WorldConditionDataRef user_;
};

} // namespace

Result<UniquePtr<WorldRuntimeCondition>>
TestWorldCondition::CreateRuntimeCondition(WorldConditionBuildContext& context) const noexcept {
    using Made = Result<UniquePtr<WorldRuntimeCondition>>;
    if (failCreate) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    if (returnNull) {
        return Made::Success(UniquePtr<WorldRuntimeCondition>());
    }

    if (hasSmallState) {
        return context.MakeCondition<SmallTestRuntime>();
    }

    if (probe == nullptr) {
        return Made::Success(UniquePtr<WorldRuntimeCondition>());
    }

    return hasState ? context.MakeCondition<StatefulTestRuntime>(*probe)
                    : context.MakeCondition<PlainTestRuntime>(*probe);
}

Result<UniquePtr<WorldRuntimeCondition>>
TestDataCondition::CreateRuntimeCondition(WorldConditionBuildContext& context) const noexcept {
    using Made = Result<UniquePtr<WorldRuntimeCondition>>;
    auto mood = context.RequireData("Mood", TypeIdOf<TestMood>());
    if (!mood) {
        return Made::Failure(mood.Error());
    }

    if (probe == nullptr) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    return context.MakeCondition<DataTestRuntime>(
        *probe, mood.Value(), context.FindData("User", TypeIdOf<TestConditionUser>()));
}

bool TestConditionSchema::IsConditionAllowed(const TypeLease& type) const noexcept {
    return !type.IsA(TypeIdOf<TestRefusedCondition>());
}

} // namespace rocks::world_condition_fixture

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::world_condition_fixture::TestConditionClock)
