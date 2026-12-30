#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.h>

namespace rocks::state_tree_fixture {

// 시험 condition이다(Docs/Design/StateTree 3.10절). hasInstance가 instance
// data(TestTaskInstanceData) 유무를, stateChangeEvents가 실행 노드의 상태 변화 event 표지를 정한다.
ROCKS_CLASS()
class TestCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit TestCondition(Allocator& allocator) noexcept : StateTreeCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 만들기 실패(InvalidArgument)·빈 포인터 성공·다른 종류 실행 노드를 고른다.
    ROCKS_PROPERTY(Edit, Category = "Test") bool failCreate = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool returnNull = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool wrongKind = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool hasInstance = true;
    ROCKS_PROPERTY(Edit, Category = "Test") bool stateChangeEvents = false;
    ROCKS_PROPERTY(Edit, Category = "Test") TestTaskInstanceData instance;
    // 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() int32* liveCounter = nullptr;
};

} // namespace rocks::state_tree_fixture
