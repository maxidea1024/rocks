#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeService.h>
#include <Ai/BehaviorTree/Runtime/BtSearchData.h>

// service 실행 도우미다(UE UBTService — Docs/Design/AiRuntime 4.8절).
namespace rocks {

void BtRuntimeService::TickNode(BehaviorTreeComponent& owner, uint8* memory,
                                float deltaSeconds) const noexcept {
    (void)deltaSeconds;
    ScheduleNextTick(owner, memory);
}

void BtRuntimeService::ScheduleNextTick(BehaviorTreeComponent& owner,
                                        uint8* memory) const noexcept {
    const float low = interval_ - randomDeviation_ > 0.0f ? interval_ - randomDeviation_ : 0.0f;
    const float high = interval_ + randomDeviation_;
    // 범위가 비면 UE FRandRange(a, a)처럼 그 값이다(편차 0).
    const float next = low < high ? owner.Random().NextFloatInRange(low, high) : low;
    SetNextTickTime(memory, next);
}

void BtRuntimeService::NotifyParentActivation(BtSearchData& search) const noexcept {
    NotifyParentActivation(search, notifyTick_, notifyOnSearch_);
}

void BtRuntimeService::NotifyParentActivation(BtSearchData& search, bool ticks,
                                              bool searches) const noexcept {
    if (!searches && !ticks) {
        return;
    }

    BehaviorTreeComponent& owner = search.Owner();
    uint8* memory = search.NodeMemory(*this);
    if (ticks) {
        const float remaining =
            restartTimerOnEachActivation_ ? 0.0f : NextTickRemainingTime(memory);
        if (remaining <= 0.0f) {
            ScheduleNextTick(owner, memory);
        }
    }

    if (searches) {
        OnSearchStart(search);
    }

    if (callTickOnSearchStart_) {
        TickNode(owner, memory, 0.0f);
    }
}

} // namespace rocks
