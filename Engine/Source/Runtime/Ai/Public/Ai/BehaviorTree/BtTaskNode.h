#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/BehaviorTree/BtDecoratorLogic.h>
#include <Ai/BehaviorTree/BtNode.h>
#include <Ai/BehaviorTree/BtService.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefArray.h>

namespace rocks {

// task 에셋 기반이다(UE UBTTaskNode — Docs/Design/AiRuntime 3.4절). 트리의 잎이다. 이 노드로
// 들어가는 가지의 decorator는 decorators·decoratorOps다(AID14). 실행 노드는 BtRuntimeTask 파생이다.
ROCKS_CLASS(Abstract)
class ROCKS_AI_API BtTaskNode : public BtNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskNode(Allocator& allocator) noexcept
        : BtNode(allocator), services(allocator), decorators(allocator), decoratorOps(allocator) {
    }

    const BtTaskNode* AsTask() const noexcept override {
        return this;
    }

    // 정적 하위 트리다(같은 묶음에 template을 만든다 — 3.6절). 하위 트리 task가 아니면 null이다.
    virtual ObjectHandle StaticSubtree() const noexcept {
        return {};
    }

    // 하위 트리 root decorator를 이 가지에 주입하는지다(UE UBTTask_RunBehavior만 — 3.7절 6).
    virtual bool InjectsSubtreeDecorators() const noexcept {
        return false;
    }

    // 이 task의 service다(UE Services).
    ROCKS_PROPERTY(Edit, Category = "Task") ObjectRefArray<BtService> services;
    // 실행 중인 자신을 다시 고를 때 다시 시작하지 않는다(UE bIgnoreRestartSelf — AI2c).
    ROCKS_PROPERTY(Edit, Category = "Task") bool ignoreRestartSelf = false;
    // 이 노드로 들어가는 가지의 decorator다(UE FBTCompositeChild::Decorators).
    ROCKS_PROPERTY(Edit, Category = "Branch") ObjectRefArray<BtDecorator> decorators;
    // 가지 decorator 논리 연산이다(비면 모두 And — UE DecoratorOps).
    ROCKS_PROPERTY(Edit, Category = "Branch") Array<BtDecoratorLogic> decoratorOps;
};

} // namespace rocks
