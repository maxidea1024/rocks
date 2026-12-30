#pragma once

#include <Ai/BehaviorTree/BtTaskNode.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>
#include <AiTestFixtures/TestKeyResolve.h>
#include <AiTestFixtures/TestServiceRuntime.h>
#include <AiTestFixtures/TestTaskRuntime.h>
#include <Meta/Annotations.h>

namespace rocks::ai_fixture {

// 시험 task다(Docs/Design/AiRuntime 3.9절): memory 크기·정렬, tick 간격, 만들기 실패, 다른 종류
// 실행 노드, key 선택자를 정한다.
ROCKS_CLASS()
class TestTask final : public BtTaskNode {
    ROCKS_GENERATED_BODY()

public:
    explicit TestTask(Allocator& allocator) noexcept : BtTaskNode(allocator), targetKey(allocator) {
    }

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override {
        if (failCreate) {
            return Result<UniquePtr<BtRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
        }

        if (wrongKind) {
            return context.MakeNode<TestServiceRuntime>(TestMemoryShape{0, 1, liveCounter},
                                                        TestNodeHooks{});
        }

        auto key = ResolveTestKey(targetKey, context);
        if (!key) {
            return Result<UniquePtr<BtRuntimeNode>>::Failure(key.Error());
        }

        return context.MakeNode<TestTaskRuntime>(
            TestMemoryShape{memorySize, memoryAlignment, liveCounter},
            TestNodeHooks{eventLog, control, notify}, tickIntervals, key.Value());
    }

    ROCKS_PROPERTY(Edit, Category = "Test") uint32 memorySize = 0;
    ROCKS_PROPERTY(Edit, Category = "Test") uint32 memoryAlignment = 1;
    // notify 표지 bit다(TestNotify* — 실행 노드의 notifyTick·notifyTaskFinished).
    ROCKS_PROPERTY(Edit, Category = "Test") uint32 notify = 0;
    // 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() int32* liveCounter = nullptr;
    // 호출 기록·조종 값 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() TestEventLog* eventLog = nullptr;
    ROCKS_NATIVE() TestControl* control = nullptr;
    ROCKS_PROPERTY(Edit, Category = "Test") bool tickIntervals = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool failCreate = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool wrongKind = false;
    ROCKS_PROPERTY(Edit, Category = "Test") BlackboardKeySelector targetKey;
};

} // namespace rocks::ai_fixture
