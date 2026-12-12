#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>
#include <AiTestFixtures/TestDecoratorRuntime.h>
#include <AiTestFixtures/TestKeyResolve.h>
#include <Meta/Annotations.h>

namespace rocks::ai_fixture {

// 시험 decorator다(Docs/Design/AiRuntime 3.9절): memory 크기·정렬, tick 간격, 만들기 실패, key
// 선택자를 정한다.
ROCKS_CLASS()
class TestDecorator final : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit TestDecorator(Allocator& allocator) noexcept : BtDecorator(allocator), key(allocator) {
    }

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override {
        if (failCreate) {
            return Result<UniquePtr<BtRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
        }

        auto resolved = ResolveTestKey(key, context);
        if (!resolved) {
            return Result<UniquePtr<BtRuntimeNode>>::Failure(resolved.Error());
        }

        return context.MakeNode<TestDecoratorRuntime>(
            TestMemoryShape{memorySize, memoryAlignment, liveCounter},
            TestNodeHooks{eventLog, control, notify}, tickIntervals, resolved.Value());
    }

    ROCKS_PROPERTY(Edit, Category = "Test") uint32 memorySize = 0;
    ROCKS_PROPERTY(Edit, Category = "Test") uint32 memoryAlignment = 1;
    // notify 표지 bit다(TestNotify* — 실행 노드의 활성·비활성·처리·관련·Tick 표지).
    ROCKS_PROPERTY(Edit, Category = "Test") uint32 notify = 0;
    // 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() int32* liveCounter = nullptr;
    // 호출 기록·조종 값 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() TestEventLog* eventLog = nullptr;
    ROCKS_NATIVE() TestControl* control = nullptr;
    ROCKS_PROPERTY(Edit, Category = "Test") bool tickIntervals = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool failCreate = false;
    ROCKS_PROPERTY(Edit, Category = "Test") BlackboardKeySelector key;
};

} // namespace rocks::ai_fixture
