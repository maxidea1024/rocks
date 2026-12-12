#pragma once

#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/BtService.h>
#include <AiTestFixtures/TestServiceRuntime.h>
#include <Meta/Annotations.h>

namespace rocks::ai_fixture {

// 시험 service다(Docs/Design/AiRuntime 3.9절): memory 크기·정렬과 만들기 실패를 정한다.
ROCKS_CLASS()
class TestService final : public BtService {
    ROCKS_GENERATED_BODY()

public:
    explicit TestService(Allocator& allocator) noexcept : BtService(allocator) {
    }

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override {
        if (failCreate) {
            return Result<UniquePtr<BtRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
        }

        return context.MakeNode<TestServiceRuntime>(
            TestMemoryShape{memorySize, memoryAlignment, liveCounter},
            TestNodeHooks{eventLog, control, notify});
    }

    ROCKS_PROPERTY(Edit, Category = "Test") uint32 memorySize = 0;
    ROCKS_PROPERTY(Edit, Category = "Test") uint32 memoryAlignment = 1;
    // notify 표지 bit다(TestNotify* — 실행 노드의 관련 알림·탐색 시작 표지).
    ROCKS_PROPERTY(Edit, Category = "Test") uint32 notify = 0;
    // 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() int32* liveCounter = nullptr;
    // 호출 기록·조종 값 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() TestEventLog* eventLog = nullptr;
    ROCKS_NATIVE() TestControl* control = nullptr;
    ROCKS_PROPERTY(Edit, Category = "Test") bool failCreate = false;
};

} // namespace rocks::ai_fixture
