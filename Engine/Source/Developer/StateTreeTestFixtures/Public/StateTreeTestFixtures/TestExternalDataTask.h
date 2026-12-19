#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeExternalDataDesc.h>
#include <StateTree/StateTreeTask.h>
#include <StateTreeTestFixtures/TestDataCallback.h>

namespace rocks::state_tree_fixture {

// 외부 data를 둘까지 연결하는 시험 task다(Docs/Design/StateTree 6.7절). 빈 형식은 연결하지 않는다.
// 연결 실패를 무시하면 실행 노드를 그대로 돌려준다(컴파일의 "failed to resolve" 판정 시험).
// 실행 때 EnterState·Tick에서 callback을 부르고 Running이다.
ROCKS_CLASS()
class TestExternalDataTask final : public StateTreeTask {
    ROCKS_GENERATED_BODY()

public:
    explicit TestExternalDataTask(Allocator& allocator) noexcept : StateTreeTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    ROCKS_NATIVE() TypeId firstType;
    ROCKS_NATIVE()
    StateTreeExternalDataRequirement firstRequirement = StateTreeExternalDataRequirement::Required;
    ROCKS_NATIVE() TypeId secondType;
    ROCKS_NATIVE()
    StateTreeExternalDataRequirement secondRequirement = StateTreeExternalDataRequirement::Required;
    ROCKS_NATIVE() bool ignoreLinkFailure = false;
    ROCKS_NATIVE() TestDataCallback* callback = nullptr;
    // 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() int32* liveCounter = nullptr;
};

} // namespace rocks::state_tree_fixture
