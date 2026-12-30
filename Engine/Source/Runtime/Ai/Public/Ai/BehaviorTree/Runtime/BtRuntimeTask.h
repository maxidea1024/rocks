#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeNode.h>
#include <Ai/BehaviorTree/Runtime/BtTickIntervalMemory.h>
#include <Ai/Tasks/AiTask.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Gameplay/Ai/AiRequestId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class BtRuntimeRunBehaviorDynamic;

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

    // --- 실행기 도우미(UE UBTTaskNode — Docs/Design/AiRuntime 4.6절) ---

    // ExecuteTask를 부르고 tick 간격 memory에 모은 Tick 시간을 보정한다(UE WrappedExecuteTask).
    BtNodeResult WrappedExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept;

    // notifyTick이면 Tick한다(UE WrappedTickTask — 보조 노드 Tick과 같은 규칙).
    bool WrappedTickTask(BehaviorTreeComponent& owner, uint8* memory, float deltaSeconds,
                         float& nextNeeded) const noexcept;

    // notifyTaskFinished면 OnTaskFinished를 부른다(UE WrappedOnTaskFinished).
    void WrappedOnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                               BtNodeResult result) const noexcept;

    // latent task가 끝났다(UE FinishLatentTask — owner.OnTaskFinished).
    void FinishLatentTask(BehaviorTreeComponent& owner, BtNodeResult result) const noexcept;

    // latent 중단이 끝났다(UE FinishLatentAbort — Aborted로 OnTaskFinished).
    void FinishLatentAbort(BehaviorTreeComponent& owner) const noexcept;

    // brain의 AI 메시지를 기다린다(UE WaitForMessage — 받으면 OnMessage). requestId가 무효면 id를
    // 보지 않는다. 오류: 관찰자 등록 실패(할당).
    Result<void> WaitForMessage(BehaviorTreeComponent& owner, Name message,
                                AiRequestId requestId = AiRequestId::Invalid()) const noexcept;

    // 이 task가 기다리던 메시지를 모두 그만둔다(UE StopWaitingForMessages).
    void StopWaitingForMessages(BehaviorTreeComponent& owner) const noexcept;

    // tick 간격 memory의 남은 시간을 정한다·읽는다(UE SetNextTickTime·GetNextTickRemainingTime —
    // tick 간격이 아니면 할 일 없음·0).
    void SetNextTickTime(uint8* memory, float remainingTime) const noexcept;
    float NextTickRemainingTime(uint8* memory) const noexcept;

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

    // 기다리던 AI 메시지를 받았다(UE OnMessage). 기본은 상태가 Active면 성공 여부로
    // FinishLatentTask, Aborting이면 FinishLatentAbort다(UE).
    virtual void OnMessage(BehaviorTreeComponent& owner, uint8* memory, Name message,
                           AiRequestId requestId, bool success) const noexcept;

    // 동적 하위 트리 task면 자신이다(SetDynamicSubtree가 task를 고른다 — UE Cast). 기본은 null이다.
    virtual const BtRuntimeRunBehaviorDynamic* AsRunBehaviorDynamic() const noexcept {
        return nullptr;
    }

    // NotifyTaskFinished면 task가 끝났을 때 부른다(UE OnTaskFinished).
    virtual void OnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                                BtNodeResult result) const noexcept {
        (void)owner;
        (void)memory;
        (void)result;
    }

    // --- gameplay task(Docs/Design/AiRuntime 8.10절) ---

    // 이 노드가 만든 AI task가 비활성이 됐다(UE UBTTaskNode::OnGameplayTaskDeactivated — owner
    // component가 task 표로 찾아 부른다). 기본은 task 상태가 Aborting이면
    // FinishLatentTask(Aborted), 아니면 FinishLatentTask(Succeeded)다(UE).
    virtual void OnGameplayTaskDeactivated(BehaviorTreeComponent& owner, uint8* memory,
                                           GameplayTask& task) const noexcept;

    // AI task T를 만들고 owner의 task 표에 이 노드로 넣는다(UE NewBTAITask). owner는 behavior tree
    // component, controller는 owner의 AiOwner, instance 이름은 "Behavior", 우선순위는
    // AutonomousAi다. memory는 이 노드의 instance memory다. 실행은 부른 쪽이
    // ReadyForActivation한다. 오류: controller 없음 InvalidArgument(계약 위반 Error 로그),
    // 만들기·InitTask 오류, 표 넣기 할당 실패(Error 뒤 task를 EndTask한다).
    //
    // 사용 예:
    //   auto made = NewBtAiTask<AiTaskMoveTo>(owner, memory);
    //   if (!made) { return BtNodeResult::Failed; }
    template <class T>
    Result<SharedPtr<T>> NewBtAiTask(BehaviorTreeComponent& owner,
                                     const uint8* memory) const noexcept {
        BtAiTaskContext context;
        if (auto prepared = PrepareBtAiTask(owner, context); !prepared) {
            return Result<SharedPtr<T>>::Failure(prepared.Error());
        }

        auto made = AiTask::NewAiTask<T>(*context.world, context.controller, context.owner,
                                         Optional<uint8>(), context.instanceName);
        if (!made) {
            return made;
        }

        if (auto attached = AttachBtAiTask(owner, memory, *made.Value()); !attached) {
            return Result<SharedPtr<T>>::Failure(attached.Error());
        }

        return made;
    }

protected:
    BtRuntimeTask() noexcept : BtRuntimeNode(BtRuntimeNodeKind::Task) {
    }

    bool notifyTick_ = false;
    bool notifyTaskFinished_ = false;
    bool tickIntervals_ = false;

private:
    friend class BehaviorTreeTemplateBuilder;

    // NewBtAiTask가 쓰는 owner 정보다.
    struct BtAiTaskContext {
        World* world = nullptr;
        ObjectHandle controller;
        ObjectHandle owner;
        Name instanceName;
    };

    // owner의 World·controller·instance 이름을 채운다. 오류: controller 없음 InvalidArgument(Error
    // 로그). 이름을 pool에 넣지 못하면 이름 없이 잇는다(Warning).
    Result<void> PrepareBtAiTask(BehaviorTreeComponent& owner, BtAiTaskContext& out) const noexcept;
    // 만든 task를 owner 표에 넣는다. 실패(할당·stack 밖)는 Error 뒤 task를 EndTask하고 그 오류다.
    Result<void> AttachBtAiTask(BehaviorTreeComponent& owner, const uint8* memory,
                                GameplayTask& task) const noexcept;

    Span<const BtExecutionIndex> services_;
    bool ignoreRestartSelf_ = false;
};

} // namespace rocks
