#pragma once

#include <Ai/BehaviorTree/BtNode.h>

namespace rocks {

// 보조 노드(decorator·service) 에셋 기반이다(UE UBTAuxiliaryNode — Docs/Design/AiRuntime 3.4절).
// 설정 필드가 없다.
ROCKS_CLASS(Abstract)
class ROCKS_AI_API BtAuxiliaryNode : public BtNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtAuxiliaryNode(Allocator& allocator) noexcept : BtNode(allocator) {
    }
};

} // namespace rocks
