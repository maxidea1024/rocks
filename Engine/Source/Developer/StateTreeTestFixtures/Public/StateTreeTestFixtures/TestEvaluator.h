#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeEvaluator.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.h>

namespace rocks::state_tree_fixture {

// instance data(TestTaskInstanceData)가 있는 시험 evaluator다(Docs/Design/StateTree 3.10절).
ROCKS_CLASS()
class TestEvaluator final : public StateTreeEvaluator {
    ROCKS_GENERATED_BODY()

public:
    explicit TestEvaluator(Allocator& allocator) noexcept : StateTreeEvaluator(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 만들기 실패(InvalidArgument)·빈 포인터 성공·다른 종류 실행 노드를 고른다.
    ROCKS_PROPERTY(Edit, Category = "Test") bool failCreate = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool returnNull = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool wrongKind = false;
    ROCKS_PROPERTY(Edit, Category = "Test") TestTaskInstanceData instance;
    // 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() int32* liveCounter = nullptr;
};

} // namespace rocks::state_tree_fixture
