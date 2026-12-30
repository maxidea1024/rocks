#pragma once

#include "../BtFocusMemory.h"

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeService.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Core/Text/String.h>

namespace rocks {

// BtServiceDefaultFocus 실행 노드다(UE UBTService_DefaultFocus — Docs/Design/AiRuntime 8.13절).
// Tick·tick 간격·탐색 알림이 없고 활성·비활성 알림만 쓴다.
class BtRuntimeDefaultFocus final : public BtRuntimeService {
public:
    BtRuntimeDefaultFocus(BlackboardKey key, BlackboardKeyKind kind, uint8 priority,
                          String description) noexcept;

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<BtFocusMemory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<BtFocusMemory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;
    void OnBecomeRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    void OnCeaseRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;

private:
    // key 값으로 focus를 둔다(Object는 Actor일 때, Vector는 유효한 위치일 때).
    void ApplyFocus(BehaviorTreeComponent& owner, const BlackboardComponent& blackboard,
                    BtFocusMemory& state) const noexcept;
    // UE OnBlackboardKeyValueChange.
    BlackboardNotificationResult HandleBlackboardChange(const BlackboardComponent& blackboard,
                                                        BlackboardKey changed) const noexcept;

    BlackboardKey key_;
    BlackboardKeyKind kind_;
    uint8 priority_;
    String description_;
};

} // namespace rocks
