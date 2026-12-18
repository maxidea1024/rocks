#pragma once

#include <StateTree/Runtime/StateTreeRuntimeNode.h>

namespace rocks {

// task 실행 노드 기반이다(UE FStateTreeTaskBase의 실행 몫 — Docs/Design/StateTree 3.6절). 에셋
// 값(켜기·전환 우선순위)은 컴파일이 옮기고, 노드 형식이 정하는 동작 표지는 파생 생성자가 protected
// 칸을 바꾼다(UE 기본값 그대로). 완료에 드는지는 상태의 완료 mask가 가진다. 실행 함수의 인자와
// 기본 동작은 SR1b가 정한다 — SR1a는 UE 기본 구현 값만 둔다.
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

    // 상태에 들어갈 때다(UE EnterState — 기본 Running).
    virtual StateTreeRunStatus EnterState() const noexcept;

    // 상태에서 나갈 때다(UE ExitState — 기본 아무것도 하지 않는다).
    virtual void ExitState() const noexcept;

    // 상태가 완료됐을 때다(UE StateCompleted — 기본 아무것도 하지 않는다).
    virtual void StateCompleted() const noexcept;

    // tick이다(UE Tick — 기본 Running).
    virtual StateTreeRunStatus Tick() const noexcept;

    // 전환 판단 때다(UE TriggerTransitions — 기본 아무것도 하지 않는다).
    virtual void TriggerTransitions() const noexcept;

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

    bool taskEnabled_ = true;
    StateTreeTransitionPriority transitionHandlingPriority_ = StateTreeTransitionPriority::Normal;
};

} // namespace rocks
