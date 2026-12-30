#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeAuxiliary.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>

// 보조 노드 실행 도우미다(UE UBTAuxiliaryNode — Docs/Design/AiRuntime 4.8절).
namespace rocks {

const BtRuntimeNode* BtRuntimeAuxiliary::MyNode() const noexcept {
    const BtRuntimeComposite* parent = ParentNode();
    if (childIndex_ == BtChildOwnedByComposite) {
        return parent;
    }

    return parent != nullptr ? parent->ChildNode(childIndex_) : nullptr;
}

void BtRuntimeAuxiliary::WrappedOnBecomeRelevant(BehaviorTreeComponent& owner,
                                                 uint8* memory) const noexcept {
    if (notifyBecomeRelevant_) {
        OnBecomeRelevant(owner, memory);
    }
}

void BtRuntimeAuxiliary::WrappedOnCeaseRelevant(BehaviorTreeComponent& owner,
                                                uint8* memory) const noexcept {
    if (notifyCeaseRelevant_) {
        OnCeaseRelevant(owner, memory);
    }
}

bool BtRuntimeAuxiliary::WrappedTickNode(BehaviorTreeComponent& owner, uint8* memory,
                                         float deltaSeconds, float& nextNeeded) const noexcept {
    if (!notifyTick_) {
        return false;
    }

    if (!tickIntervals_) {
        TickNode(owner, memory, deltaSeconds);
        nextNeeded = 0.0f;
        return true;
    }

    BtTickIntervalMemory& tick = BtNodeMemory<BtTickIntervalMemory>::Get(SpecialMemoryFrom(memory));
    tick.nextTickRemainingTime -= deltaSeconds;
    tick.accumulatedDeltaTime += deltaSeconds;

    const bool ticks = tick.nextTickRemainingTime <= 0.0f;
    if (ticks) {
        const float useDeltaTime = tick.accumulatedDeltaTime;
        tick.accumulatedDeltaTime = 0.0f;
        // 다음 frame Tick으로 둔다(보통 TickNode가 새 시간을 정한다 — UE).
        tick.nextTickRemainingTime = 0.0f;
        TickNode(owner, memory, useDeltaTime);
    }

    if (tick.nextTickRemainingTime < nextNeeded) {
        nextNeeded = tick.nextTickRemainingTime;
    }

    return ticks;
}

void BtRuntimeAuxiliary::SetNextTickTime(uint8* memory, float remainingTime) const noexcept {
    if (tickIntervals_) {
        BtNodeMemory<BtTickIntervalMemory>::Get(SpecialMemoryFrom(memory)).nextTickRemainingTime =
            remainingTime;
    }
}

float BtRuntimeAuxiliary::NextTickRemainingTime(uint8* memory) const noexcept {
    if (!tickIntervals_) {
        return 0.0f;
    }

    const float remaining =
        BtNodeMemory<BtTickIntervalMemory>::Get(SpecialMemoryFrom(memory)).nextTickRemainingTime;
    return remaining > 0.0f ? remaining : 0.0f;
}

float BtRuntimeAuxiliary::NextNeededDeltaTime(uint8* memory) const noexcept {
    if (!notifyTick_) {
        return BtDisableTick;
    }

    if (!tickIntervals_) {
        return 0.0f;
    }

    return BtNodeMemory<BtTickIntervalMemory>::Get(SpecialMemoryFrom(memory)).nextTickRemainingTime;
}

} // namespace rocks
