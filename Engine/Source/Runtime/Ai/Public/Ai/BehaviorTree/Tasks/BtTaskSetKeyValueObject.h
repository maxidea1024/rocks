#pragma once

#include <Ai/BehaviorTree/Tasks/BtTaskBlackboardBase.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyObject.h>
#include <Base/Guid.h>

namespace rocks {

// blackboard Object key에 값을 쓰는 task다(UE UBTTask_SetKeyValueObject — Docs/Design/AiRuntime
// 8.5절). blackboard가 없거나 key 번호가 없으면 Failed, 쓰기 실패는 Warning 뒤 Failed다(AID6).
ROCKS_CLASS()
class ROCKS_AI_API BtTaskSetKeyValueObject final : public BtTaskBlackboardBase {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskSetKeyValueObject(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // key·값 기반 클래스다(UE BaseClass — 0은 Object).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") Guid baseClass;

    // 쓸 값이다(UE Value — 상수 또는 다른 key).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") ValueOrBlackboardKeyObject value;
};

} // namespace rocks
