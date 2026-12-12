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
            TestMemoryShape{memorySize, memoryAlignment, liveCounter});
    }

    ROCKS_PROPERTY(Edit, Category = "Test") uint32 memorySize = 0;
    ROCKS_PROPERTY(Edit, Category = "Test") uint32 memoryAlignment = 1;
    // 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() int32* liveCounter = nullptr;
    ROCKS_PROPERTY(Edit, Category = "Test") bool failCreate = false;
};

} // namespace rocks::ai_fixture
