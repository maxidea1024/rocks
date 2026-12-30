#pragma once

#include <Ai/BehaviorTree/Tasks/BtTaskBlackboardBase.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>

namespace rocks {

// blackboard Float key에 값을 쓰는 task다(UE UBTTask_SetKeyValueFloat — Docs/Design/AiRuntime
// 8.5절). blackboard가 없거나 key 번호가 없으면 Failed, 쓰기 실패는 Warning 뒤 Failed다(AID6).
ROCKS_CLASS()
class ROCKS_AI_API BtTaskSetKeyValueFloat final : public BtTaskBlackboardBase {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskSetKeyValueFloat(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 쓸 값이다(UE Value — 상수 또는 다른 key).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") ValueOrBlackboardKeyFloat value;
};

} // namespace rocks
