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
            TestMemoryShape{memorySize, memoryAlignment, liveCounter}, tickIntervals,
            resolved.Value());
    }

    ROCKS_PROPERTY(Edit, Category = "Test") uint32 memorySize = 0;
    ROCKS_PROPERTY(Edit, Category = "Test") uint32 memoryAlignment = 1;
    // 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() int32* liveCounter = nullptr;
    ROCKS_PROPERTY(Edit, Category = "Test") bool tickIntervals = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool failCreate = false;
    ROCKS_PROPERTY(Edit, Category = "Test") BlackboardKeySelector key;
};

} // namespace rocks::ai_fixture
