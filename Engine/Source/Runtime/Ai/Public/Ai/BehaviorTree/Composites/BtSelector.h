#pragma once

#include <Ai/BehaviorTree/BtCompositeNode.h>

namespace rocks {

// 자식을 차례로 실행해 하나가 성공하면 멈추는 composite다(UE UBTComposite_Selector — Docs/Design/
// AiRuntime 3.4절). 실행 노드는 BtRuntimeSelector다.
ROCKS_CLASS()
class ROCKS_AI_API BtSelector final : public BtCompositeNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtSelector(Allocator& allocator) noexcept : BtCompositeNode(allocator) {
    }

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;
};

} // namespace rocks
