#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeConsideration.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTreeTestFixtures/ProbeAllocatingInstanceData.h>
#include <StateTreeTestFixtures/PropertyRefCallback.h>
#include <StateTreeTestFixtures/TestCallLog.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.h>

namespace rocks::state_tree_fixture {

// scoreFromValue일 때 instance value를 나누는 수다(value가 백분율 점수다).
inline constexpr float ProbeScorePercent = 100.0f;

// 실행 시험 consideration이다(Docs/Design/StateTree 10.6절). 점수를 매길 때마다 그때 instance
// value를 기록하고 값을 바꾼다(평가 범위 instance가 평가마다 기본값인지 본다).
ROCKS_CLASS()
class ProbeConsideration final : public StateTreeConsideration {
    ROCKS_GENERATED_BODY()

public:
    explicit ProbeConsideration(Allocator& allocator) noexcept
        : StateTreeConsideration(allocator), allocating(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    StateTreeInstanceDefaults ExecutionRuntimeDefaults() const noexcept override {
        return runtimeDefaults;
    }

    // 자르기 전의 점수다.
    ROCKS_PROPERTY(Edit, Category = "Test") float score = 1.0f;
    // 참이면 score 대신 instance value / ProbeScorePercent다(binding이 준 값의 점수).
    ROCKS_PROPERTY(Edit, Category = "Test") bool scoreFromValue = false;
    ROCKS_PROPERTY(Edit, Category = "Test") TestTaskInstanceData instance;
    // 참이면 instance 형식이 allocating이다(평가 범위 instance 만들기 실패를 낸다).
    ROCKS_PROPERTY(Edit, Category = "Test") bool allocatingInstance = false;
    ROCKS_PROPERTY(Edit, Category = "Test") ProbeAllocatingInstanceData allocating;
    // 비어 있지 않으면 instance 대신 이 값이 기본값이다(컴파일 시험만 쓴다 — 실행하지 않는다).
    ROCKS_NATIVE() StateTreeInstanceDefaults defaults;
    // 있으면 실행 runtime data의 기본값이다(ProbeExecutionRuntimeData — 빌드 동안 살아 있어야
    // 한다).
    ROCKS_NATIVE() StateTreeInstanceDefaults runtimeDefaults;
    ROCKS_NATIVE() TestCallLog* log = nullptr;
    ROCKS_NATIVE() int32* liveCounter = nullptr;
    // 있으면 점수를 매길 때마다 부른다.
    ROCKS_NATIVE() PropertyRefCallback* callback = nullptr;
};

} // namespace rocks::state_tree_fixture
