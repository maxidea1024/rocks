#pragma once

#include <Ai/BehaviorTree/Decorators/BtDecoratorBlackboardBase.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyClass.h>

namespace rocks {

// blackboard Object key 객체가 testClass(또는 파생)인지 보는 decorator다(UE
// UBTDecorator_IsBBEntryOfClass — Docs/Design/AiRuntime 8.4절). key가 바뀌어 조건이 반전과 다르면
// 다시 평가를 요청한다.
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorIsBlackboardEntryOfClass final : public BtDecoratorBlackboardBase {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorIsBlackboardEntryOfClass(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 시험 클래스다(UE TestClass — 0이면 늘 거짓).
    ROCKS_PROPERTY(Edit, Category = "Test") ValueOrBlackboardKeyClass testClass;
};

} // namespace rocks
