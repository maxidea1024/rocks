#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyEnum.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Core/Text/String.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks {

// BtDecoratorDoesPathExist 실행 노드다(UE UBTDecorator_DoesPathExist — Docs/Design/AiRuntime
// 8.13절). filter는 overrideFilter일 때만 쓰는 사본이다.
class BtRuntimeDoesPathExist final : public BtRuntimeDecorator {
public:
    BtRuntimeDoesPathExist(BlackboardKey from, BlackboardKey to,
                           const ValueOrBlackboardKeyEnum& queryType, bool overrideFilter,
                           NavQueryFilter filter, String description) noexcept;

    bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                    uint8* memory) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;

private:
    BlackboardKey from_;
    BlackboardKey to_;
    ValueOrBlackboardKeyEnum queryType_;
    NavQueryFilter filter_;
    String description_;
    bool overrideFilter_;
};

} // namespace rocks
