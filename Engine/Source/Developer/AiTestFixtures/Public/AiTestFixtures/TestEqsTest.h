#pragma once

#include <Ai/Eqs/EnvQueryBuildContext.h>
#include <Ai/Eqs/EnvQueryTest.h>
#include <AiTestFixtures/TestEqsTestRuntime.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Meta/Annotations.h>

namespace rocks::ai_fixture {

// 시험 값 시험이다(Docs/Design/AiRuntime 11.17절): item마다 날 값·둘째 값·강제 상태, bool 시험,
// 비용, Actor item만 받기, 만들기 실패, 형식 검사할 context를 정한다.
ROCKS_CLASS()
class TestEqsTest final : public EnvQueryTest {
    ROCKS_GENERATED_BODY()

public:
    explicit TestEqsTest(Allocator& allocator) noexcept
        : EnvQueryTest(allocator), values(allocator), secondValues(allocator),
          forceStates(allocator) {
    }

    // bool 시험 기본값으로 바꾼다(UE SetWorkOnFloatValues(false)).
    void UseBoolValues() noexcept {
        boolMode = true;
        SetWorkOnBoolValues();
    }

    Result<UniquePtr<EnvQueryRuntimeTest>>
    CreateRuntimeTest(EnvQueryBuildContext& context) const noexcept override {
        using Created = Result<UniquePtr<EnvQueryRuntimeTest>>;
        if (failCreate) {
            return Created::Failure(ErrorCode::InvalidArgument);
        }

        if (auto checked = context.CheckContextType(checkedContext, "checkedContext"); !checked) {
            return Created::Failure(checked.Error());
        }

        auto made = UniquePtr<TestEqsTestRuntime>::TryMake(
            context.NodeAllocator(), context.NodeAllocator(), cost, actorItemsOnly, boolMode);
        if (!made) {
            return Created::Failure(made.Error());
        }

        TestEqsTestRuntime& runtime = *made.Value();
        auto copied = runtime.values.TryAppend(values.View());
        if (copied) {
            copied = runtime.secondValues.TryAppend(secondValues.View());
        }

        if (copied) {
            copied = runtime.forceStates.TryAppend(forceStates.View());
        }

        if (!copied) {
            return Created::Failure(copied.Error());
        }

        return Created::Success(UniquePtr<EnvQueryRuntimeTest>(Move(made.Value())));
    }

    ROCKS_PROPERTY(Edit, Category = "Test") Array<float> values;
    ROCKS_PROPERTY(Edit, Category = "Test") Array<float> secondValues;
    ROCKS_PROPERTY(Edit, Category = "Test") Array<int32> forceStates;
    ROCKS_PROPERTY(Edit, Category = "Test") EnvTestCost cost = EnvTestCost::Low;
    ROCKS_PROPERTY(Edit, Category = "Test") Guid checkedContext;
    ROCKS_PROPERTY(Edit, Category = "Test") bool boolMode = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool actorItemsOnly = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool failCreate = false;
};

} // namespace rocks::ai_fixture
