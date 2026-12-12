#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeNode.h>
#include <Ai/BehaviorTree/Runtime/BtTickIntervalMemory.h>

namespace rocks {

// 보조 노드(decorator·service) 실행 기반이다(UE UBTAuxiliaryNode의 동작 몫 — Docs/Design/AiRuntime
// 3.5절). 부르는 쪽은 AI2b 실행기다.
class ROCKS_AI_API BtRuntimeAuxiliary : public BtRuntimeNode {
public:
    // 부모 composite 안 가지 번호다(UE GetChildIndex — composite 자신의 service는
    // BtChildOwnedByComposite).
    uint8 ChildIndex() const noexcept {
        return childIndex_;
    }

    // 실행기 알림 표지다(UE bNotifyBecomeRelevant·bNotifyCeaseRelevant·bNotifyTick·bTickIntervals —
    // 파생이 생성자에서 정한다).
    bool NotifyBecomeRelevant() const noexcept {
        return notifyBecomeRelevant_;
    }

    bool NotifyCeaseRelevant() const noexcept {
        return notifyCeaseRelevant_;
    }

    bool NotifyTick() const noexcept {
        return notifyTick_;
    }

    bool TickIntervals() const noexcept {
        return tickIntervals_;
    }

    // tick 간격을 쓰면 BtTickIntervalMemory다(UE GetSpecialMemorySize).
    usize SpecialMemorySize() const noexcept override {
        return tickIntervals_ ? sizeof(BtTickIntervalMemory) : 0;
    }

    usize SpecialMemoryAlignment() const noexcept override {
        return tickIntervals_ ? alignof(BtTickIntervalMemory) : 1;
    }

    // 가지가 활성·비활성될 때다(UE OnBecomeRelevant·OnCeaseRelevant).
    virtual void OnBecomeRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept {
        (void)owner;
        (void)memory;
    }

    virtual void OnCeaseRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept {
        (void)owner;
        (void)memory;
    }

    // NotifyTick이면 활성 동안 매 tick 부른다(UE TickNode).
    virtual void TickNode(BehaviorTreeComponent& owner, uint8* memory,
                          float deltaSeconds) const noexcept {
        (void)owner;
        (void)memory;
        (void)deltaSeconds;
    }

protected:
    explicit BtRuntimeAuxiliary(BtRuntimeNodeKind kind) noexcept : BtRuntimeNode(kind) {
    }

    bool notifyBecomeRelevant_ = false;
    bool notifyCeaseRelevant_ = false;
    bool notifyTick_ = false;
    bool tickIntervals_ = false;

private:
    friend class BehaviorTreeTemplateBuilder;

    uint8 childIndex_ = BtChildOwnedByComposite;
};

} // namespace rocks
