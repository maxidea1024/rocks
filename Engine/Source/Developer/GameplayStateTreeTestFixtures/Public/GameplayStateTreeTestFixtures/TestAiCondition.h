#pragma once

#include <GameplayStateTree/Conditions/StateTreeAiCondition.h>
#include <GameplayStateTreeTestFixtures/TestAiConditionRuntime.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeBuildContext.h>

namespace rocks::gameplay_state_tree_fixture {

// AI 스키마만 받는 시험 condition이다(Docs/Design/StateTree 12.3절). 언제나 참이다.
ROCKS_CLASS()
class TestAiCondition final : public StateTreeAiCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit TestAiCondition(Allocator& allocator) noexcept : StateTreeAiCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override {
        return context.MakeNode<TestAiConditionRuntime>();
    }
};

} // namespace rocks::gameplay_state_tree_fixture
