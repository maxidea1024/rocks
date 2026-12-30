#pragma once

#include <Ai/BehaviorTree/Tasks/BtTaskWait.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>

namespace rocks {

// blackboard Float key 시간을 기다리는 task다(UE UBTTask_WaitBlackboardTime — Docs/Design/
// AiRuntime 8.5절). 만들 때 waitTime의 key를 blackboardKey 이름으로 바꾼다. 트리에 blackboard가
// 없으면 waitTime은 기본값(0)이다(UE).
ROCKS_CLASS()
class ROCKS_AI_API BtTaskWaitBlackboardTime final : public BtTaskWait {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskWaitBlackboardTime(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 시간 key다(UE BlackboardKey — Float filter).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") BlackboardKeySelector blackboardKey;
};

} // namespace rocks
