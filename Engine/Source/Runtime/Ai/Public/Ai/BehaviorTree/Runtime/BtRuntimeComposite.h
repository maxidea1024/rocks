#pragma once

#include <Ai/BehaviorTree/BtDecoratorLogic.h>
#include <Ai/BehaviorTree/Runtime/BtCompositeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtNodeIndex.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeChild.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeNode.h>
#include <Core/Containers/Span.h>

namespace rocks {

struct BtSearchData;

// 가지 실행 순번을 고르는 방식이다(UE EBTChildIndex).
enum class BtChildIndexMode : uint8 {
    // 가지의 첫 노드(decorator·task service 포함)다.
    FirstNode,
    // 가지의 자식 노드(composite 또는 task)다.
    TaskNode
};

// composite 실행 노드 기반이다(UE UBTCompositeNode의 동작 몫 — Docs/Design/AiRuntime 3.5절·4.5절).
// 가지·decorator·service 목록은 template 만들기가 채운다. 탐색 함수(자식 고르기·활성 알림·
// decorator 조건)는 실행기가 부른다. 파생은 NextChild와 알림 virtual을 정한다.
//
// 사용 예(파생 — 첫 성공에서 멈추는 Selector):
//   int32 NextChild(BtSearchData&, int32 previous, BtNodeResult last) const noexcept override {
//       if (previous == BtChildNotInitialized) return 0;
//       return last == BtNodeResult::Failed && previous + 1 < int32(ChildCount())
//                  ? previous + 1 : BtChildReturnToParent;
//   }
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

    // 가지를 떠날 때 하위 decorator 관찰을 끝내는지다(UE bApplyDecoratorScope).
    bool ApplyDecoratorScope() const noexcept {
        return applyDecoratorScope_;
    }

    // 실행기 알림 표지다(UE bUseChildExecutionNotify 등 — 파생이 생성자에서 정한다).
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

    // 자식 task를 병렬 task로 등록하는지다(병렬 칸 — 실행기가 instance 병렬 목록 용량을 센다,
    // Docs/Design/AiRuntime 5.5절).
    bool UsesParallelTask() const noexcept {
        return usesParallelTask_;
    }

    // composite 기반 memory(BtCompositeMemory — AID17)는 special memory다.
    usize SpecialMemorySize() const noexcept override {
        return sizeof(BtCompositeMemory);
    }

    usize SpecialMemoryAlignment() const noexcept override {
        return alignof(BtCompositeMemory);
    }

    // --- 탐색(UE UBTCompositeNode — 4.5절, 실행기가 부른다) ---

    // index번 가지의 자식 노드다(범위 밖 null — UE GetChildNode).
    const BtRuntimeNode* ChildNode(int32 index) const noexcept;

    // child가 몇 번 가지인지다(없으면 BtChildReturnToParent — UE GetChildIndex). search판은 child의
    // 부모가 이 노드가 아니면(아래 instance의 뿌리) 지금 가지다.
    int32 GetChildIndex(const BtRuntimeNode& child) const noexcept;
    int32 GetChildIndex(BtSearchData& search, const BtRuntimeNode& child) const noexcept;

    // index번 가지의 실행 순번이다(범위 밖은 LastExecutionIndex + 1 — UE GetChildExecutionIndex).
    BtExecutionIndex
    ChildExecutionIndex(int32 index,
                        BtChildIndexMode mode = BtChildIndexMode::TaskNode) const noexcept;

    // 다음에 실행할 가지를 고르고 활성 알림을 한다(UE FindChildToExecute). 없으면 부모로 돌아간다.
    int32 FindChildToExecute(BtSearchData& search, BtNodeResult& lastResult) const noexcept;

    // 다음 가지 후보다(UE GetNextChild — 탐색 시작 위치·override·NextChild 순).
    int32 GetNextChild(BtSearchData& search, int32 lastChild,
                       BtNodeResult lastResult) const noexcept;

    // 탐색 시작 위치가 든 가지다(UE GetMatchingChildIndex).
    int32 GetMatchingChildIndex(uint16 activeInstanceIndex, const BtNodeIndex& node) const noexcept;

    // 다음 고르기를 index로 정한다(UE SetChildOverride — 범위 안 또는 BtChildReturnToParent).
    // 파생이 덮을 수 있다(BtSimpleParallel은 main task 반복 표지로 쓴다).
    virtual void SetChildOverride(BtSearchData& search, int32 index) const noexcept;

    // 가지 활성·비활성, 노드 활성·비활성·다시 시작 알림이다(UE 같은 이름).
    void OnChildActivation(BtSearchData& search, int32 childIndex) const noexcept;
    void OnChildDeactivation(BtSearchData& search, int32 childIndex, BtNodeResult& result,
                             bool requestedFromValidInstance) const noexcept;
    void OnNodeActivation(BtSearchData& search) const noexcept;
    void OnNodeDeactivation(BtSearchData& search, BtNodeResult& result) const noexcept;
    void OnNodeRestart(BtSearchData& search) const noexcept;

    // 표지면 자식 실행 결과를 알린다(UE ConditionalNotifyChildExecution).
    void ConditionalNotifyChildExecution(BehaviorTreeComponent& owner, uint8* memory,
                                         const BtRuntimeNode& child,
                                         BtNodeResult& result) const noexcept;

    // childIndex번 가지의 decorator 조건이 통과하는지다(UE DoDecoratorsAllowExecution — 연산이
    // 없으면 모두 And, 있으면 연산 stack).
    bool DoDecoratorsAllowExecution(BehaviorTreeComponent& owner, int32 instanceIndex,
                                    int32 childIndex) const noexcept;

    // 활성 instance의 composite memory다.
    BtCompositeMemory& CompositeMemory(BtSearchData& search) const noexcept;

    // --- 파생이 정하는 동작 ---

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

    // 하위 트리를 이 composite 아래에서 push할 수 있는지다(UE CanPushSubtree — AI2d).
    virtual bool CanPushSubtree(BehaviorTreeComponent& owner, uint8* memory,
                                int32 childIndex) const noexcept {
        (void)owner;
        (void)memory;
        (void)childIndex;
        return true;
    }

    // template 만들기가 자식을 이은 뒤 모양을 검사한다(Docs/Design/AiRuntime 5.6절, AID21).
    // 맞지 않으면 원인을 Error 로그로 남기고 InvalidArgument를 돌려준다. 기본은 성공이다.
    virtual Result<void> CheckChildren(StringView assetName) const noexcept {
        (void)assetName;
        return Result<void>::Success();
    }

protected:
    BtRuntimeComposite() noexcept : BtRuntimeNode(BtRuntimeNodeKind::Composite) {
    }

    // 다음 Tick 탐색을 요청한다(UE RequestDelayedExecution = owner.RequestExecution(lastResult)).
    void RequestDelayedExecution(BehaviorTreeComponent& owner,
                                 BtNodeResult lastResult) const noexcept;

    // 탐색 밖에서 childIndex번 가지 decorator에 비활성 알림을 한다(UE FakeSearchData — component의
    // 용량 0 search data를 쓴다, 5.6절·AID23). 갱신을 넣을 수 있는 중단 모드면 계약 위반이다.
    void NotifyDecoratorsOnDeactivationOutsideSearch(BehaviorTreeComponent& owner, int32 childIndex,
                                                     BtNodeResult& result) const noexcept;

    // 표지 useChildExecutionNotify면 자식 task 결과를 받는다(UE NotifyChildExecution).
    virtual void NotifyChildExecution(BehaviorTreeComponent& owner, uint8* memory, int32 childIndex,
                                      BtNodeResult& result) const noexcept {
        (void)owner;
        (void)memory;
        (void)childIndex;
        (void)result;
    }

    // 표지면 활성·비활성을 받는다(UE NotifyNodeActivation·NotifyNodeDeactivation).
    virtual void NotifyNodeActivation(BtSearchData& search) const noexcept {
        (void)search;
    }

    virtual void NotifyNodeDeactivation(BtSearchData& search, BtNodeResult& result) const noexcept {
        (void)search;
        (void)result;
    }

    // 표지면 decorator 알림을 할지 묻는다(UE CanNotifyDecoratorsOn* — 기본 참).
    virtual bool CanNotifyDecoratorsOnActivation(BtSearchData& search,
                                                 int32 childIndex) const noexcept {
        (void)search;
        (void)childIndex;
        return true;
    }

    virtual bool CanNotifyDecoratorsOnDeactivation(BtSearchData& search, int32 childIndex,
                                                   BtNodeResult& result) const noexcept {
        (void)search;
        (void)childIndex;
        (void)result;
        return true;
    }

    virtual bool CanNotifyDecoratorsOnFailedActivation(BtSearchData& search, int32 childIndex,
                                                       BtNodeResult& result) const noexcept {
        (void)search;
        (void)childIndex;
        (void)result;
        return true;
    }

    bool useChildExecutionNotify_ = false;
    bool useNodeActivationNotify_ = false;
    bool useNodeDeactivationNotify_ = false;
    bool useDecoratorsActivationCheck_ = false;
    bool useDecoratorsDeactivationCheck_ = false;
    bool useDecoratorsFailedActivationCheck_ = false;
    bool usesParallelTask_ = false;

    // childIndex번 가지 decorator에 비활성 알림을 하고 관찰 갱신을 넣는다(UE
    // NotifyDecoratorsOnDeactivation).
    void NotifyDecoratorsOnDeactivation(BtSearchData& search, int32 childIndex,
                                        BtNodeResult& result,
                                        bool requestedFromValidInstance) const noexcept;

private:
    friend class BehaviorTreeTemplateBuilder;

    void NotifyDecoratorsOnActivation(BtSearchData& search, int32 childIndex) const noexcept;
    void NotifyDecoratorsOnFailedActivation(BtSearchData& search, int32 childIndex,
                                            BtNodeResult& result) const noexcept;

    // template이 가진 배열의 view다(만들기 끝에 채운다).
    Span<const BtRuntimeChild> children_;
    Span<const BtExecutionIndex> decorators_;
    Span<const BtDecoratorLogic> decoratorOps_;
    Span<const BtExecutionIndex> services_;
    BtExecutionIndex lastExecutionIndex_ = InvalidBtExecutionIndex;
    bool applyDecoratorScope_ = false;
};

} // namespace rocks
