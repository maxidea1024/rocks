#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeEvaluator.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTreeTestFixtures/TestCallLog.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.h>

namespace rocks {
class PropertyBag;
} // namespace rocks

namespace rocks::state_tree_fixture {

// 실행 시험 evaluator다(Docs/Design/StateTree 4.14절). TreeStart·TreeStop·Tick을 기록하고 instance
// value에 Tick 수를 센다.
ROCKS_CLASS()
class ProbeEvaluator final : public StateTreeEvaluator {
    ROCKS_GENERATED_BODY()

public:
    explicit ProbeEvaluator(Allocator& allocator) noexcept : StateTreeEvaluator(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    StateTreeInstanceDefaults ExecutionRuntimeDefaults() const noexcept override {
        return runtimeDefaults;
    }

    ROCKS_PROPERTY(Edit, Category = "Test") TestTaskInstanceData instance;
    // 있으면 실행 runtime data의 기본값이다(ProbeExecutionRuntimeData — 빌드 동안 살아 있어야
    // 한다).
    ROCKS_NATIVE() StateTreeInstanceDefaults runtimeDefaults;
    ROCKS_NATIVE() TestCallLog* log = nullptr;
    ROCKS_NATIVE() int32* liveCounter = nullptr;
    // 있으면 TreeStart에서 이 묶음으로 SetGlobalParameters를 부른다(8.8절).
    ROCKS_NATIVE() const PropertyBag* newGlobalParameters = nullptr;
};

} // namespace rocks::state_tree_fixture
