#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreePropertyFunction.h>
#include <StateTreeTestFixtures/ProbeFunctionInstanceData.h>
#include <StateTreeTestFixtures/PropertyRefCallback.h>
#include <StateTreeTestFixtures/TestCallLog.h>

namespace rocks::state_tree_fixture {

// 실행 시험 property function이다(Docs/Design/StateTree 10.7절). result에 left *
// ProbeFunctionScale + right를 더한다. 기본값이 0이므로 instance를 다시 만들지 않으면 값이 쌓인다.
ROCKS_CLASS()
class ProbeFunction final : public StateTreePropertyFunction {
    ROCKS_GENERATED_BODY()

public:
    explicit ProbeFunction(Allocator& allocator) noexcept : StateTreePropertyFunction(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    StateTreeInstanceDefaults ExecutionRuntimeDefaults() const noexcept override {
        return runtimeDefaults;
    }

    ROCKS_PROPERTY(Edit, Category = "Test") ProbeFunctionInstanceData instance;
    // 비어 있지 않으면 instance 대신 이 값이 기본값이고, 실행은 기록만 한다.
    ROCKS_NATIVE() StateTreeInstanceDefaults defaults;
    // 있으면 실행 runtime data의 기본값이다(ProbeExecutionRuntimeData — 빌드 동안 살아 있어야
    // 한다).
    ROCKS_NATIVE() StateTreeInstanceDefaults runtimeDefaults;
    ROCKS_NATIVE() TestCallLog* log = nullptr;
    ROCKS_NATIVE() int32* liveCounter = nullptr;
    // 있으면 계산한 뒤에 부른다.
    ROCKS_NATIVE() PropertyRefCallback* callback = nullptr;
};

} // namespace rocks::state_tree_fixture
