#pragma once

#include <Ai/BehaviorTree/Debugger/BehaviorTreeStepBlackboard.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeStepTree.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {

// behavior tree가 멈춰 선 순간의 사본이다(UE FBehaviorTreeExecutionStep — Docs/Design/AiRuntime
// 17.1절). task를 실행할 때, 고를 노드가 없을 때, 논리를 멈출 때 하나씩 생긴다.
struct BehaviorTreeStep {
    explicit BehaviorTreeStep(Allocator& allocator) noexcept : trees(allocator) {
    }

    // 떠난 하위 트리를 뺀, 쌓여 있는 트리의 수다.
    usize StackSize() const noexcept {
        usize size = trees.Size();
        while (size > 0 && trees[size - 1].hasLeft) {
            --size;
        }

        return size;
    }

    // component마다 1부터 는다. 모으지 못한 단계의 번호는 빠진다.
    uint64 number = 0;
    // 트리를 시작할 때마다 는다.
    uint64 run = 0;
    // 게임 시간(초)이다.
    double worldTime = 0.0;
    // 논리가 멈춰 있다(PauseLogic).
    bool isPaused = false;
    // 뿌리부터 쌓인 트리다. 뒤에 이 단계에서 떠난 하위 트리가 뿌리 쪽부터 붙는다.
    Array<BehaviorTreeStepTree> trees;
    // 마지막 탐색을 시작할 때의 값이다. blackboard가 없거나 아직 탐색하지 않았으면 null이다.
    SharedPtr<const BehaviorTreeStepBlackboard> blackboard;
};

} // namespace rocks
