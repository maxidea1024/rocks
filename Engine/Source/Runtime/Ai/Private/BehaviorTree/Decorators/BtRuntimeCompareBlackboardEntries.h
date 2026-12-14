#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeBlackboardDecorator.h>
#include <Core/Text/String.h>

namespace rocks {

// BtDecoratorCompareBlackboardEntries 실행 노드다(UE UBTDecorator_CompareBBEntries — Docs/Design/
// AiRuntime 8.4절). 두 key를 관찰한다(기반의 기본 통지 — RequestBranchEvaluation).
class BtRuntimeCompareBlackboardEntries final : public BtRuntimeBlackboardDecorator {
public:
    // sameKind는 두 key 종류가 같은지다(UE SelectedKeyType 비교 — 둘 다 못 풀었으면 같다).
    BtRuntimeCompareBlackboardEntries(BlackboardKey keyA, BlackboardKey keyB, bool sameKind,
                                      BtBlackboardEntryComparison operation,
                                      String description) noexcept;

    bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                    uint8* memory) const noexcept override;

    Result<void> StaticDescription(String& out) const noexcept override;

private:
    String description_;
    BtBlackboardEntryComparison operation_;
    bool sameKind_;
};

} // namespace rocks
