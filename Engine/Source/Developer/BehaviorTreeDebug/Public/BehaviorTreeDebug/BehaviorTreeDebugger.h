#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeStep.h>
#include <BehaviorTreeDebug/BehaviorTreeNodeState.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class BehaviorTreeRecorder;
class BehaviorTreeTimeline;

// 기록에서 component, 단계, 트리를 하나씩 골라 본다(UE FBehaviorTreeDebugger — Docs/Design/
// AiRuntime 17.4절). 화면 없이 도는 디버거의 모델이다. 단계는 번호로 기억하므로, 보는 동안 기록이
// 늘거나 앞이 버려져도 된다.
//
// 사용 예:
//   BehaviorTreeDebugger view(recorder);
//   view.SelectComponent(brain);          // 마지막 단계를 따라간다
//   if (view.StepBackOver()) {
//       const BehaviorTreeStepTree& shown = *view.Tree();
//       for (const BtExecutionIndex node : shown.activePath) { ... shown.info->NodeName(node) ... }
//   }
class ROCKS_BEHAVIORTREEDEBUG_API BehaviorTreeDebugger {
public:
    // recorder는 이 값보다 오래 살아야 한다.
    explicit BehaviorTreeDebugger(const BehaviorTreeRecorder& recorder) noexcept;

    // --- 고르기 ---

    // 볼 component를 고르고 마지막 단계를 따라간다. null이면 고르지 않는다.
    void SelectComponent(ObjectHandle component) noexcept;

    ObjectHandle Component() const noexcept {
        return component_;
    }

    // 늘 마지막 단계의 가장 안쪽 활성 트리를 본다. 단계나 트리를 고르면 풀린다.
    void FollowLatest() noexcept;

    bool IsFollowingLatest() const noexcept {
        return isFollowing_;
    }

    // 단계를 번호로 고른다. 기록에 없으면 거짓이고 그대로다.
    bool SelectStep(uint64 number) noexcept;
    // World 시각 seconds보다 늦지 않은 마지막 단계를 고른다. 없으면 거짓이고 그대로다.
    bool SelectTime(double seconds) noexcept;
    // 보이는 단계의 trees에서 고른다(UE OpenParentTree·OpenSubtree). 없으면 거짓이고 그대로다.
    bool SelectTree(usize index) noexcept;

    // --- 보이는 것. 포인터는 다음 단계가 기록될 때까지 유효하다 ---

    // 고른 component의 기록이다. 없으면 nullptr이다.
    const BehaviorTreeTimeline* Timeline() const noexcept;
    // 고른 단계가 기록에서 버려졌으면 nullptr이다.
    const BehaviorTreeStep* Step() const noexcept;
    // 보이는 단계가 마지막인지다. 화면은 활성 노드를 다른 색으로 그린다.
    bool IsLatest() const noexcept;
    // BehaviorTreeStep::trees의 번호다. 보이는 단계가 없으면 0이다.
    usize TreeIndex() const noexcept;
    const BehaviorTreeStepTree* Tree() const noexcept;
    // 보이는 트리에서 node의 상태다.
    BehaviorTreeNodeState NodeState(BtExecutionIndex node) const noexcept;
    // 순번이 [first, last]인 노드들을 하나로 본다. 논리 연산으로 묶은 decorator는 화면의 한
    // 칸이다(UE SetCompositeDecoratorFlags).
    BehaviorTreeNodeState NodeState(BtExecutionIndex first, BtExecutionIndex last) const noexcept;
    // 보이는 트리에서 node의 실행 값의 글이다. 없으면 비었다.
    StringView NodeValue(BtExecutionIndex node) const noexcept;

    // --- 옮기기. 갈 데가 없으면 거짓이고 그대로다 ---

    // 바로 앞뒤 단계로 간다.
    bool StepBackInto() noexcept;
    bool StepForwardInto() noexcept;
    // 보이는 트리가 부른 하위 트리 안의 단계는 건너뛴다. 기록의 끝에 닿으면 그 끝이다.
    bool StepBackOver() noexcept;
    bool StepForwardOver() noexcept;
    // 보이는 트리를 떠난 첫 단계로 간다.
    bool StepOut() noexcept;

    // 위 다섯이 갈 수 있는지다(버튼을 켜고 끌 때).
    bool CanStepBackInto() const noexcept;
    bool CanStepForwardInto() const noexcept;
    bool CanStepBackOver() const noexcept;
    bool CanStepForwardOver() const noexcept;
    bool CanStepOut() const noexcept;

private:
    // 보이는 단계의 Timeline 안 자리다.
    Optional<usize> StepIndex() const noexcept;
    Optional<usize> FindOver(bool isForward) const noexcept;
    Optional<usize> FindOut() const noexcept;
    // Timeline의 index번 단계를 고른다. 비었으면 거짓이다.
    bool GoTo(const Optional<usize>& index) noexcept;

    const BehaviorTreeRecorder* recorder_;
    ObjectHandle component_;
    // 따라가는 동안에는 쓰지 않는다.
    uint64 step_ = 0;
    usize tree_ = 0;
    bool isFollowing_ = true;
};

} // namespace rocks
