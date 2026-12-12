#pragma once

#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/BtCompositeNode.h>
#include <AiTestFixtures/TestCompositeRuntime.h>
#include <Meta/Annotations.h>

namespace rocks::ai_fixture {

// 시험 composite다(Docs/Design/AiRuntime 3.9절): memory 크기·정렬과 자식 decorator 중단 가능
// 여부(UE CanAbortLowerPriority·CanAbortSelf)를 정한다.
ROCKS_CLASS()
class TestComposite final : public BtCompositeNode {
    ROCKS_GENERATED_BODY()

public:
    explicit TestComposite(Allocator& allocator) noexcept : BtCompositeNode(allocator) {
    }

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override {
        return context.MakeNode<TestCompositeRuntime>(
            TestMemoryShape{memorySize, memoryAlignment, liveCounter},
            TestNodeHooks{eventLog, control, 0}, canAbortLowerPriority, canAbortSelf);
    }

    ROCKS_PROPERTY(Edit, Category = "Test") uint32 memorySize = 0;
    ROCKS_PROPERTY(Edit, Category = "Test") uint32 memoryAlignment = 1;
    // 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() int32* liveCounter = nullptr;
    // 호출 기록·조종 값 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() TestEventLog* eventLog = nullptr;
    ROCKS_NATIVE() TestControl* control = nullptr;
    ROCKS_PROPERTY(Edit, Category = "Test") bool canAbortLowerPriority = true;
    ROCKS_PROPERTY(Edit, Category = "Test") bool canAbortSelf = true;
};

} // namespace rocks::ai_fixture
