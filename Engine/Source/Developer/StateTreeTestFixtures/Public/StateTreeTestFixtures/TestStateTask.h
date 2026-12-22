#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeTask.h>
#include <StateTreeTestFixtures/ProbeExecutionRuntimeData.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.h>

namespace rocks::state_tree_fixture {

// instance data(TestTaskInstanceData)가 있는 시험 task다(Docs/Design/StateTree 3.10절).
ROCKS_CLASS()
class TestStateTask final : public StateTreeTask {
    ROCKS_GENERATED_BODY()

public:
    explicit TestStateTask(Allocator& allocator) noexcept : StateTreeTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    StateTreeInstanceDefaults ExecutionRuntimeDefaults() const noexcept override;

    // 만들기 실패(InvalidArgument)·빈 포인터 성공·다른 종류 실행 노드를 고른다.
    ROCKS_PROPERTY(Edit, Category = "Test") bool failCreate = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool returnNull = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool wrongKind = false;
    ROCKS_PROPERTY(Edit, Category = "Test") TestTaskInstanceData instance;
    // hasRuntime이면 실행 runtime data의 기본값이 runtime이다(10.8절).
    ROCKS_PROPERTY(Edit, Category = "Test") bool hasRuntime = false;
    ROCKS_PROPERTY(Edit, Category = "Test") ProbeExecutionRuntimeData runtime;
    // 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() int32* liveCounter = nullptr;
};

} // namespace rocks::state_tree_fixture
