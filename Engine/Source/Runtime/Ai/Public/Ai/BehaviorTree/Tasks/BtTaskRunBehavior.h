#pragma once

#include <Ai/BehaviorTree/BtTaskNode.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class BehaviorTree;

// 정적 하위 트리를 실행하는 task다(UE UBTTask_RunBehavior — Docs/Design/AiRuntime 3.4절). 하위
// 트리는 같은 template 묶음에 들고(3.6절), 그 root decorator는 이 가지에 주입된다(3.7절 6). 실행
// 노드는 BtRuntimeRunBehavior다(실행 동작은 AI2d).
ROCKS_CLASS()
class ROCKS_AI_API BtTaskRunBehavior final : public BtTaskNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskRunBehavior(Allocator& allocator) noexcept : BtTaskNode(allocator) {
    }

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    ObjectHandle StaticSubtree() const noexcept override {
        return behaviorAsset.Handle();
    }

    bool InjectsSubtreeDecorators() const noexcept override {
        return true;
    }

    // 실행할 하위 트리다(UE BehaviorAsset — 다른 패키지면 Hard 의존).
    ROCKS_PROPERTY(Edit, Category = "Node") ObjectRef<BehaviorTree> behaviorAsset;
};

} // namespace rocks
