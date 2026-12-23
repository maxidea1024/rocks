#pragma once

#include <StateTree/Execution/StateTreeActiveStates.h>
#include <StateTree/Execution/StateTreeTransitionResult.h>
#include <StateTree/Runtime/StateTreeRuntimeNode.h>

namespace rocks {

class StateTreeExecutionContext;

// task 실행 노드 기반이다(UE FStateTreeTaskBase의 실행 몫 — Docs/Design/StateTree 3.6절). 에셋
// 값(켜기·전환 우선순위)은 컴파일이 옮기고, 노드 형식이 정하는 동작 마커는 파생 생성자가 protected
// 칸을 바꾼다(UE 기본값 그대로). 완료에 드는지는 상태의 완료 mask가 가진다. 실행 함수는 실행
// 문맥과 UE 인자를 받는다(4.2절). instance는 context.InstanceDataAs<T>(*this)로 읽는다.
//
// 사용 예:
//   class MyWaitRuntime final : public StateTreeRuntimeTask {
//   public:
//       explicit MyWaitRuntime(float duration) noexcept : duration_(duration) {
//           shouldCallTick_ = true;
//       }
//   };
class ROCKS_STATETREE_API StateTreeRuntimeTask : public StateTreeRuntimeNode {
public:
    ~StateTreeRuntimeTask() noexcept override;

    // 에셋 taskEnabled다(UE bTaskEnabled).
    bool TaskEnabled() const noexcept {
        return taskEnabled_;
    }

    // 에셋 transitionHandlingPriority다(UE TransitionHandlingPriority).
    StateTreeTransitionPriority TransitionHandlingPriority() const noexcept {
        return transitionHandlingPriority_;
    }

    // 같은 상태로 다시 선택될 때 상태 변화(Changed)로 보는지다(UE bShouldStateChangeOnReselect).
    bool ShouldStateChangeOnReselect() const noexcept {
        return shouldStateChangeOnReselect_;
    }

    // Tick을 부르는지다(UE bShouldCallTick).
    bool ShouldCallTick() const noexcept {
        return shouldCallTick_;
    }

    // event가 있을 때만 Tick을 부르는지다(UE bShouldCallTickOnlyOnEvents).
    bool ShouldCallTickOnlyOnEvents() const noexcept {
        return shouldCallTickOnlyOnEvents_;
    }

    // Tick 전에 binding을 복사하는지다(UE bShouldCopyBoundPropertiesOnTick).
    bool ShouldCopyBoundPropertiesOnTick() const noexcept {
        return shouldCopyBoundPropertiesOnTick_;
    }

    // 나가기 전에 binding을 복사하는지다(UE bShouldCopyBoundPropertiesOnExitState).
    bool ShouldCopyBoundPropertiesOnExitState() const noexcept {
        return shouldCopyBoundPropertiesOnExitState_;
    }

    // TriggerTransitions를 부르는지다(UE bShouldAffectTransitions).
    bool ShouldAffectTransitions() const noexcept {
        return shouldAffectTransitions_;
    }

    // 일정 tick 판단에 드는지다(UE bConsideredForScheduling).
    bool ConsideredForScheduling() const noexcept {
        return consideredForScheduling_;
    }

    // 끝날 때 알릴 dispatcher가 있는지다(UE bHasTaskCompletionDelegateDispatcher — template
    // CompletionDispatchers, 9.12절).
    bool HasCompletionDispatcher() const noexcept {
        return hasCompletionDispatcher_;
    }

    // 상태에 들어갈 때다(UE EnterState — 기본 Running). Succeeded·Failed면 상태가 바로 끝난다.
    virtual StateTreeRunStatus
    EnterState(StateTreeExecutionContext& context,
               const StateTreeTransitionResult& transition) const noexcept;

    // 상태에서 나갈 때다(UE ExitState — 기본 아무것도 하지 않는다).
    virtual void ExitState(StateTreeExecutionContext& context,
                           const StateTreeTransitionResult& transition) const noexcept;

    // 상태가 완료된 뒤 새 상태를 고르기 전이다(UE StateCompleted — 잎에서 뿌리로 역순. 기본
    // 아무것도 하지 않는다).
    virtual void StateCompleted(StateTreeExecutionContext& context,
                                StateTreeRunStatus completionStatus,
                                const StateTreeActiveStates& completedActiveStates) const noexcept;

    // tick이다(UE Tick — ShouldCallTick일 때만 부른다. 기본 Running).
    virtual StateTreeRunStatus Tick(StateTreeExecutionContext& context,
                                    float deltaTime) const noexcept;

    // 전환 판정 때다(UE TriggerTransitions — ShouldAffectTransitions일 때만 부른다. 기본 아무것도
    // 하지 않는다).
    virtual void TriggerTransitions(StateTreeExecutionContext& context) const noexcept;

protected:
    StateTreeRuntimeTask() noexcept : StateTreeRuntimeNode(StateTreeNodeKind::Task) {
    }

    bool shouldStateChangeOnReselect_ = true;
    bool shouldCallTick_ = true;
    bool shouldCallTickOnlyOnEvents_ = false;
    bool shouldCopyBoundPropertiesOnTick_ = true;
    bool shouldCopyBoundPropertiesOnExitState_ = true;
    bool shouldAffectTransitions_ = false;
    bool consideredForScheduling_ = true;

private:
    friend class StateTreeCompiler;
    friend class StateTreeBindingCompiler;

    bool taskEnabled_ = true;
    bool hasCompletionDispatcher_ = false;
    StateTreeTransitionPriority transitionHandlingPriority_ = StateTreeTransitionPriority::Normal;
};

} // namespace rocks
