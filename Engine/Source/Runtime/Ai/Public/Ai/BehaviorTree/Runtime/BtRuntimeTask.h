#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeNode.h>
#include <Ai/BehaviorTree/Runtime/BtTickIntervalMemory.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>

namespace rocks {

// task 실행 노드 기반이다(UE UBTTaskNode의 동작 몫 — Docs/Design/AiRuntime 3.5절). 기본 동작은
// UE 기본 구현과 같다(ExecuteTask Succeeded, AbortTask Aborted). 부르는 쪽은 AI2b 실행기다.
class ROCKS_AI_API BtRuntimeTask : public BtRuntimeNode {
public:
    // 이 task의 service 실행 순번이다(UE Services).
    Span<const BtExecutionIndex> Services() const noexcept {
        return services_;
    }

    // 실행 중인 자신을 다시 고를 때 다시 시작하지 않는지다(UE bIgnoreRestartSelf — AI2c).
    bool IgnoreRestartSelf() const noexcept {
        return ignoreRestartSelf_;
    }

    // 실행기 알림 표지다(UE bNotifyTick·bNotifyTaskFinished·bTickIntervals — 파생이 생성자에서
    // 정한다).
    bool NotifyTick() const noexcept {
        return notifyTick_;
    }

    bool NotifyTaskFinished() const noexcept {
        return notifyTaskFinished_;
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

    // task를 시작한다(UE ExecuteTask — InProgress면 latent, 끝은 실행기에 알린다).
    virtual BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept {
        (void)owner;
        (void)memory;
        return BtNodeResult::Succeeded;
    }

    // 실행 중인 task를 멈춘다(UE AbortTask — InProgress면 latent 중단).
    virtual BtNodeResult AbortTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept {
        (void)owner;
        (void)memory;
        return BtNodeResult::Aborted;
    }

    // NotifyTick이면 실행 중 매 tick 부른다(UE TickTask).
    virtual void TickTask(BehaviorTreeComponent& owner, uint8* memory,
                          float deltaSeconds) const noexcept {
        (void)owner;
        (void)memory;
        (void)deltaSeconds;
    }

    // 기다리던 AI 메시지를 받았다(UE OnMessage — AI2b).
    virtual void OnMessage(BehaviorTreeComponent& owner, uint8* memory, Name message,
                           int32 requestId, bool success) const noexcept {
        (void)owner;
        (void)memory;
        (void)message;
        (void)requestId;
        (void)success;
    }

    // NotifyTaskFinished면 task가 끝났을 때 부른다(UE OnTaskFinished).
    virtual void OnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                                BtNodeResult result) const noexcept {
        (void)owner;
        (void)memory;
        (void)result;
    }

protected:
    BtRuntimeTask() noexcept : BtRuntimeNode(BtRuntimeNodeKind::Task) {
    }

    bool notifyTick_ = false;
    bool notifyTaskFinished_ = false;
    bool tickIntervals_ = false;

private:
    friend class BehaviorTreeTemplateBuilder;

    Span<const BtExecutionIndex> services_;
    bool ignoreRestartSelf_ = false;
};

} // namespace rocks
