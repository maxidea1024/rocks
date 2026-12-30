#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/BehaviorTree/BtDecoratorLogic.h>
#include <Ai/BehaviorTree/BtNode.h>
#include <Ai/BehaviorTree/BtService.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectRefArray.h>

namespace rocks {

// composite 에셋 기반이다(UE UBTCompositeNode — Docs/Design/AiRuntime 3.4절). 자식은 composite
// 또는 task다. 이 노드로 들어가는 가지의 decorator는 decorators·decoratorOps다(UE
// FBTCompositeChild를 자식 쪽에 둔다 — AID14). 뿌리 composite의 decorator는 root decorator다.
ROCKS_CLASS(Abstract)
class ROCKS_AI_API BtCompositeNode : public BtNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtCompositeNode(Allocator& allocator) noexcept
        : BtNode(allocator), children(allocator), services(allocator), decorators(allocator),
          decoratorOps(allocator) {
    }

    const BtCompositeNode* AsComposite() const noexcept override {
        return this;
    }

    // 자식 노드다(composite 또는 task, 우선순위 순 — UE Children).
    ROCKS_PROPERTY(Edit, Category = "Composite") ObjectRefArray<BtNode> children;
    // 이 composite의 service다(UE Services).
    ROCKS_PROPERTY(Edit, Category = "Composite") ObjectRefArray<BtService> services;
    // 가지를 떠날 때 하위 decorator 관찰을 끝낸다(UE bApplyDecoratorScope — AI2c).
    ROCKS_PROPERTY(Edit, Category = "Composite") bool applyDecoratorScope = false;
    // 이 노드로 들어가는 가지의 decorator다(UE FBTCompositeChild::Decorators).
    ROCKS_PROPERTY(Edit, Category = "Branch") ObjectRefArray<BtDecorator> decorators;
    // 가지 decorator 논리 연산이다(비면 모두 And — UE DecoratorOps).
    ROCKS_PROPERTY(Edit, Category = "Branch") Array<BtDecoratorLogic> decoratorOps;
};

} // namespace rocks
