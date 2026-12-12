#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/BtCompositeNode.h>

namespace rocks {

// main task 하나(0번 자식, task)와 배경 트리(1번 자식, composite 또는 task)를 함께 돌리는
// composite다(UE UBTComposite_SimpleParallel — Docs/Design/AiRuntime 5.6절). main task가 latent로
// 도는 동안 배경 트리를 반복하고, main task가 끝나면 finishMode대로 배경 트리를 중단하거나
// 기다린다. 결과는 main task 결과다. 자식 decorator는 흐름 중단을 못 한다(template 만들기가
// None으로 고친다). 실행 노드는 BtRuntimeSimpleParallel이다.
//
// 사용 예(이동하면서 주변을 살피기):
//   parallel.children = [moveTo task, Sequence[look around ...]]
//   parallel.finishMode = BtParallelMode::AbortBackground
ROCKS_CLASS()
class ROCKS_AI_API BtSimpleParallel final : public BtCompositeNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtSimpleParallel(Allocator& allocator) noexcept : BtCompositeNode(allocator) {
        // UE 생성자처럼 가지를 떠나면 하위 관찰을 끝낸다(5.7절 4).
        applyDecoratorScope = true;
    }

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // main task가 끝났을 때 배경 트리를 다루는 방식이다(UE FinishMode).
    ROCKS_PROPERTY(Edit, Category = "Parallel")
    BtParallelMode finishMode = BtParallelMode::AbortBackground;
};

} // namespace rocks
