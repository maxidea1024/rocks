#pragma once

#include <GameplayStateTree/Tasks/StateTreeAiTask.h>
#include <GameplayStateTreeTestFixtures/TestAiTaskRuntime.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeBuildContext.h>

namespace rocks::gameplay_state_tree_fixture {

// AI 스키마만 받는 시험 task다(Docs/Design/StateTree 12.3절).
ROCKS_CLASS()
class TestAiTask final : public StateTreeAiTask {
    ROCKS_GENERATED_BODY()

public:
    explicit TestAiTask(Allocator& allocator) noexcept : StateTreeAiTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override {
        return context.MakeNode<TestAiTaskRuntime>();
    }
};

} // namespace rocks::gameplay_state_tree_fixture
