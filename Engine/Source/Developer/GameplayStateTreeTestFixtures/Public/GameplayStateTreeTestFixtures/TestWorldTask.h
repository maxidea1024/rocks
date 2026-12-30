#pragma once

#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <GameplayStateTreeTestFixtures/TestWorldTaskRuntime.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeBuildContext.h>
#include <StateTree/StateTreeTask.h>

namespace rocks::gameplay_state_tree_fixture {

// World를 쓰는 시험 task다(Docs/Design/StateTree 12.2절). 상태에 들어갈 때 본 World 접근을 seen에
// 적는다.
ROCKS_CLASS()
class TestWorldTask final : public StateTreeTask {
    ROCKS_GENERATED_BODY()

public:
    explicit TestWorldTask(Allocator& allocator) noexcept : StateTreeTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override {
        if (auto needed = StateTreeWorldAccess::Require(context); !needed) {
            return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(needed.Error());
        }

        return context.MakeNode<TestWorldTaskRuntime>(seen);
    }

    // 시험이 정한다(저장하지 않는다).
    ROCKS_NATIVE() const StateTreeWorldAccess** seen = nullptr;
};

} // namespace rocks::gameplay_state_tree_fixture
