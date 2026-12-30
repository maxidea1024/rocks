#pragma once

#include <Ai/BehaviorTree/BtCompositeNode.h>

namespace rocks {

// 자식을 차례로 실행해 하나가 실패하면 멈추는 composite다(UE UBTComposite_Sequence — Docs/Design/
// AiRuntime 3.4절). 낮은 우선순위 중단을 못 한다(UE CanAbortLowerPriority 거짓). 실행 노드는
// BtRuntimeSequence다.
ROCKS_CLASS()
class ROCKS_AI_API BtSequence final : public BtCompositeNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtSequence(Allocator& allocator) noexcept : BtCompositeNode(allocator) {
    }

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;
};

} // namespace rocks
