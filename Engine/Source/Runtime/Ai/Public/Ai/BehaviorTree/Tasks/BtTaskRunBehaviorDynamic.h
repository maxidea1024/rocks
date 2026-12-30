#pragma once

#include <Ai/BehaviorTree/BtTaskNode.h>
#include <Tags/Tag.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class BehaviorTree;

// 실행 중에 바꿀 수 있는 하위 트리를 실행하는 task다(UE UBTTask_RunBehaviorDynamic — Docs/Design/
// AiRuntime 3.4절). 기본 하위 트리는 같은 template 묶음에 든다(3.6절). root decorator는 주입하지
// 않는다(UE). 실행 노드는 BtRuntimeRunBehaviorDynamic이다(태그 교체·실행 — 6.3절).
ROCKS_CLASS()
class ROCKS_AI_API BtTaskRunBehaviorDynamic final : public BtTaskNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskRunBehaviorDynamic(Allocator& allocator) noexcept : BtTaskNode(allocator) {
    }

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    ObjectHandle StaticSubtree() const noexcept override {
        return defaultBehaviorAsset.Handle();
    }

    // 하위 트리를 바꿀 때 찾는 태그다(UE InjectionTag — 안정 id 태그, 6.3절). SetDynamicSubtree의
    // 태그가 이 태그이거나 그 부모면 맞는다.
    ROCKS_PROPERTY(Edit, Category = "Node") tags::Tag injectionTag;
    // 기본 하위 트리다(UE DefaultBehaviorAsset — 다른 패키지면 Hard 의존).
    ROCKS_PROPERTY(Edit, Category = "Node") ObjectRef<BehaviorTree> defaultBehaviorAsset;
};

} // namespace rocks
