#pragma once

#include <Ai/BehaviorTree/BtDecoratorLogic.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeChild.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeNode.h>
#include <Core/Containers/Span.h>

namespace rocks {

struct BtSearchData;

// composite 실행 노드 기반이다(UE UBTCompositeNode의 동작 몫 — Docs/Design/AiRuntime 3.5절).
// 가지·decorator·service 목록은 template 만들기가 채운다.
class ROCKS_AI_API BtRuntimeComposite : public BtRuntimeNode {
public:
    // 가지다(우선순위 순 — 빈 참조는 빠진다).
    Span<const BtRuntimeChild> Children() const noexcept {
        return children_;
    }

    usize ChildCount() const noexcept {
        return children_.Size();
    }

    // 모든 가지의 decorator 실행 순번이다(가지마다 BtRuntimeChild 범위).
    Span<const BtExecutionIndex> Decorators() const noexcept {
        return decorators_;
    }

    // 모든 가지의 논리 연산이다(가지마다 BtRuntimeChild 범위).
    Span<const BtDecoratorLogic> DecoratorOps() const noexcept {
        return decoratorOps_;
    }

    // childIndex번 가지의 decorator·연산이다(범위 밖은 빈 span).
    Span<const BtExecutionIndex> ChildDecorators(usize childIndex) const noexcept;
    Span<const BtDecoratorLogic> ChildDecoratorOps(usize childIndex) const noexcept;

    // 이 composite의 service 실행 순번이다(UE Services).
    Span<const BtExecutionIndex> Services() const noexcept {
        return services_;
    }

    // 마지막 자손 실행 순번이다(UE GetLastExecutionIndex).
    BtExecutionIndex LastExecutionIndex() const noexcept {
        return lastExecutionIndex_;
    }

    // 가지를 떠날 때 하위 decorator 관찰을 끝내는지다(UE bApplyDecoratorScope — AI2c).
    bool ApplyDecoratorScope() const noexcept {
        return applyDecoratorScope_;
    }

    // 실행기 알림 표지다(UE bUseChildExecutionNotify 등 — 파생이 생성자에서 정한다, 쓰는 곳은
    // AI2b·AI2c).
    bool UseChildExecutionNotify() const noexcept {
        return useChildExecutionNotify_;
    }

    bool UseNodeActivationNotify() const noexcept {
        return useNodeActivationNotify_;
    }

    bool UseNodeDeactivationNotify() const noexcept {
        return useNodeDeactivationNotify_;
    }

    bool UseDecoratorsActivationCheck() const noexcept {
        return useDecoratorsActivationCheck_;
    }

    bool UseDecoratorsDeactivationCheck() const noexcept {
        return useDecoratorsDeactivationCheck_;
    }

    bool UseDecoratorsFailedActivationCheck() const noexcept {
        return useDecoratorsFailedActivationCheck_;
    }

    // 다음 자식 번호다(UE GetNextChildHandler — previousChild가 BtChildNotInitialized면 처음,
    // BtChildReturnToParent면 부모로 돌아간다). 기본은 부모로 돌아간다(UE).
    virtual int32 NextChild(BtSearchData& search, int32 previousChild,
                            BtNodeResult lastResult) const noexcept {
        (void)search;
        (void)previousChild;
        (void)lastResult;
        return BtChildReturnToParent;
    }

    // 자식 decorator가 낮은 우선순위 가지·자기 가지를 중단할 수 있는지다(UE CanAbortLowerPriority·
    // CanAbortSelf — 못 하는 중단 모드는 template 만들기가 고친다, 3.7절 4).
    virtual bool CanAbortLowerPriority() const noexcept {
        return true;
    }

    virtual bool CanAbortSelf() const noexcept {
        return true;
    }

protected:
    BtRuntimeComposite() noexcept : BtRuntimeNode(BtRuntimeNodeKind::Composite) {
    }

    bool useChildExecutionNotify_ = false;
    bool useNodeActivationNotify_ = false;
    bool useNodeDeactivationNotify_ = false;
    bool useDecoratorsActivationCheck_ = false;
    bool useDecoratorsDeactivationCheck_ = false;
    bool useDecoratorsFailedActivationCheck_ = false;

private:
    friend class BehaviorTreeTemplateBuilder;

    // template이 가진 배열의 view다(만들기 끝에 채운다).
    Span<const BtRuntimeChild> children_;
    Span<const BtExecutionIndex> decorators_;
    Span<const BtDecoratorLogic> decoratorOps_;
    Span<const BtExecutionIndex> services_;
    BtExecutionIndex lastExecutionIndex_ = InvalidBtExecutionIndex;
    bool applyDecoratorScope_ = false;
};

} // namespace rocks
