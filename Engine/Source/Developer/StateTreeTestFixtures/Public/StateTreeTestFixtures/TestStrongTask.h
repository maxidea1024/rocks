#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeTask.h>
#include <StateTreeTestFixtures/TestStrongInstanceData.h>

namespace rocks::state_tree_fixture {

// 복사 op가 없는 instance data(TestStrongInstanceData)를 가진 시험 task다(3.8절 Error 시험).
ROCKS_CLASS()
class ROCKS_STATETREETESTFIXTURES_API TestStrongTask final : public StateTreeTask {
    ROCKS_GENERATED_BODY()

public:
    explicit TestStrongTask(Allocator& allocator) noexcept : StateTreeTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 만들기 실패(InvalidArgument)·빈 포인터 성공·다른 종류 실행 노드를 고른다.
    ROCKS_PROPERTY(Edit, Category = "Test") bool failCreate = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool returnNull = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool wrongKind = false;
    ROCKS_PROPERTY(Edit, Category = "Test") TestStrongInstanceData instance;
    // 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() int32* liveCounter = nullptr;
};

} // namespace rocks::state_tree_fixture
