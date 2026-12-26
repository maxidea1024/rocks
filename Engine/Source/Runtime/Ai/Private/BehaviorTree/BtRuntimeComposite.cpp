#include "../AiLog.h"
#include "Debugger/BehaviorTreeStepWriter.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeService.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Runtime/BtSearchData.h>

// composite 탐색이다(UE UBTCompositeNode — Docs/Design/AiRuntime 4.5절).
namespace rocks {

namespace {

// decorator 논리 연산 stack 한 칸이다(UE FOperationStackInfo).
struct BtCompositeOperationFrame {
    uint16 numLeft = 0;
    BtDecoratorLogicOp operation = BtDecoratorLogicOp::Invalid;
    bool hasForcedResult = false;
    bool forcedResult = false;
};

// 맨 바깥 연산에서 처음 거짓이 된 묶음을 찾는다(실행 기록용 — UE NodeDecoratorIdx·
// FailedDecoratorIdx). 묶음은 그래프에서 decorator 노드 하나이고, 첫 decorator의 번호로 가리킨다.
struct BtCompositeFailedGroup {
    void OnTest(uint16 decorator) noexcept {
        if (startsGroup) {
            startsGroup = false;
            group = decorator;
        }
    }

    void OnGroupResult(bool passed) noexcept {
        startsGroup = true;
        if (!passed && !hasFailed) {
            hasFailed = true;
            failed = group;
        }
    }

    uint16 group = 0;
    // 거짓이 된 묶음이 없으면 첫 decorator다.
    uint16 failed = 0;
    bool startsGroup = true;
    bool hasFailed = false;
};

// Test 결과를 stack에 올린다(UE UpdateOperationStack — 재귀 대신 반복).
bool BtCompositeUpdateOperationStack(BtCompositeOperationFrame* stack, usize& depth,
                                     bool testResult, BtCompositeFailedGroup& groups) noexcept {
    while (depth > 0) {
        BtCompositeOperationFrame& current = stack[depth - 1];
        --current.numLeft;

        if (current.operation == BtDecoratorLogicOp::And) {
            if (!current.hasForcedResult && !testResult) {
                current.hasForcedResult = true;
                current.forcedResult = testResult;
            }
        } else if (current.operation == BtDecoratorLogicOp::Or) {
            if (!current.hasForcedResult && testResult) {
                current.hasForcedResult = true;
                current.forcedResult = testResult;
            }
        } else if (current.operation == BtDecoratorLogicOp::Not) {
            testResult = !testResult;
        }

        if (depth == 1) {
            groups.OnGroupResult(testResult);
        }

        if (current.hasForcedResult) {
            testResult = current.forcedResult;
        }

        if (current.numLeft != 0) {
            return testResult;
        }

        --depth;
    }

    return testResult;
}

bool BtCompositeIsLogicOp(const BtDecoratorLogic& logic) noexcept {
    return logic.operation != BtDecoratorLogicOp::Test &&
           logic.operation != BtDecoratorLogicOp::Invalid;
}

const BtRuntimeDecorator* BtCompositeDecoratorAt(const BehaviorTreeTemplate& tree,
                                                 BtExecutionIndex index) noexcept {
    return static_cast<const BtRuntimeDecorator*>(tree.Node(index));
}

const BtRuntimeService* BtCompositeServiceAt(const BehaviorTreeTemplate& tree,
                                             BtExecutionIndex index) noexcept {
    return static_cast<const BtRuntimeService*>(tree.Node(index));
}

BtSearchUpdate BtCompositeAuxUpdate(const BtRuntimeAuxiliary& node, uint16 instanceIndex,
                                    BtNodeUpdateMode mode) noexcept {
    BtSearchUpdate update;
    update.auxNode = &node;
    update.instanceIndex = instanceIndex;
    update.mode = mode;
    return update;
}

} // namespace

const BtRuntimeNode* BtRuntimeComposite::ChildNode(int32 index) const noexcept {
    if (index < 0 || static_cast<usize>(index) >= children_.Size()) {
        return nullptr;
    }

    return OwnerTemplate().Node(children_[static_cast<usize>(index)].node);
}

int32 BtRuntimeComposite::GetChildIndex(const BtRuntimeNode& child) const noexcept {
    for (usize index = 0; index < children_.Size(); ++index) {
        if (OwnerTemplate().Node(children_[index].node) == &child) {
            return static_cast<int32>(index);
        }
    }

    return BtChildReturnToParent;
}

int32 BtRuntimeComposite::GetChildIndex(BtSearchData& search,
                                        const BtRuntimeNode& child) const noexcept {
    if (child.ParentNode() != this) {
        return CompositeMemory(search).currentChild;
    }

    return GetChildIndex(child);
}

BtExecutionIndex BtRuntimeComposite::ChildExecutionIndex(int32 index,
                                                         BtChildIndexMode mode) const noexcept {
    const BtRuntimeNode* child = ChildNode(index);
    if (child == nullptr) {
        return static_cast<BtExecutionIndex>(lastExecutionIndex_ + 1);
    }

    usize offset = 0;
    if (mode == BtChildIndexMode::FirstNode) {
        offset += children_[static_cast<usize>(index)].decoratorCount;
        if (child->Kind() == BtRuntimeNodeKind::Task) {
            offset += static_cast<const BtRuntimeTask*>(child)->Services().Size();
        }
    }

    return static_cast<BtExecutionIndex>(child->ExecutionIndex() - offset);
}

int32 BtRuntimeComposite::FindChildToExecute(BtSearchData& search,
                                             BtNodeResult& lastResult) const noexcept {
    int32 result = BtChildReturnToParent;
    if (children_.IsEmpty()) {
        return result;
    }

    BehaviorTreeComponent& owner = search.Owner();
    int32 childIndex = GetNextChild(search, CompositeMemory(search).currentChild, lastResult);
    while (childIndex >= 0 && static_cast<usize>(childIndex) < children_.Size() &&
           !search.state.postponeSearch) {
        if (DoDecoratorsAllowExecution(owner, owner.ActiveInstanceIndex(), childIndex)) {
            OnChildActivation(search, childIndex);
            result = childIndex;
            break;
        }

        lastResult = BtNodeResult::Failed;
        const bool canNotify =
            !useDecoratorsFailedActivationCheck_ ||
            CanNotifyDecoratorsOnFailedActivation(search, childIndex, lastResult);
        if (canNotify) {
            NotifyDecoratorsOnFailedActivation(search, childIndex, lastResult);
        }

        childIndex = GetNextChild(search, childIndex, lastResult);
    }

    return result;
}

int32 BtRuntimeComposite::GetNextChild(BtSearchData& search, int32 lastChild,
                                       BtNodeResult lastResult) const noexcept {
    BtCompositeMemory& memory = CompositeMemory(search);
    const uint16 activeInstance = search.Owner().ActiveInstanceIndex();

    // 막 활성된 노드가 탐색 범위 앞이면 범위가 든 가지를 고른다(decorator 시험용 — UE).
    if (lastChild == BtChildNotInitialized && search.state.searchStart.IsSet() &&
        BtNodeIndex{activeInstance, ExecutionIndex()}.TakesPriorityOver(search.state.searchStart)) {
        return GetMatchingChildIndex(activeInstance, search.state.searchStart);
    }

    if (memory.overrideChild != BtChildNotInitialized && !search.Owner().IsRestartPending()) {
        const int32 next = memory.overrideChild;
        memory.overrideChild = static_cast<int16>(BtChildNotInitialized);
        return next;
    }

    return NextChild(search, lastChild, lastResult);
}

int32 BtRuntimeComposite::GetMatchingChildIndex(uint16 activeInstanceIndex,
                                                const BtNodeIndex& node) const noexcept {
    const int32 unlimitedRange = static_cast<int32>(children_.Size()) - 1;

    // 같은 instance면 실행 순번으로 가지를 찾는다.
    if (activeInstanceIndex == node.instanceIndex) {
        if (ExecutionIndex() > node.executionIndex) {
            return BtChildReturnToParent;
        }

        for (usize index = 0; index < children_.Size(); ++index) {
            const BtExecutionIndex first =
                ChildExecutionIndex(static_cast<int32>(index), BtChildIndexMode::FirstNode);
            if (first > node.executionIndex) {
                return index != 0 ? static_cast<int32>(index) - 1 : 0;
            }
        }

        return unlimitedRange;
    }

    // 위 instance에서 끝나면 모두 허락하고 아래 instance면 범위 밖이다.
    return activeInstanceIndex > node.instanceIndex ? unlimitedRange : BtChildReturnToParent;
}

void BtRuntimeComposite::SetChildOverride(BtSearchData& search, int32 index) const noexcept {
    if ((index >= 0 && static_cast<usize>(index) < children_.Size()) ||
        index == BtChildReturnToParent) {
        CompositeMemory(search).overrideChild = static_cast<int16>(index);
    }
}

void BtRuntimeComposite::OnChildActivation(BtSearchData& search, int32 childIndex) const noexcept {
    // 지금 자식을 바꾸기 전에 decorator에 알린다(앞에 실행한 가지를 볼 수 있게 — UE).
    const bool canNotify =
        !useDecoratorsActivationCheck_ || CanNotifyDecoratorsOnActivation(search, childIndex);
    if (canNotify) {
        NotifyDecoratorsOnActivation(search, childIndex);
    }

    // task service는 여기서 켜지 않는다(중단 전에 적용되므로 — ExecuteTask가 켠다, UE).
    const BtRuntimeNode* child = ChildNode(childIndex);
    if (child != nullptr && child->Kind() == BtRuntimeNodeKind::Composite) {
        static_cast<const BtRuntimeComposite*>(child)->OnNodeActivation(search);
    }

    CompositeMemory(search).currentChild = static_cast<int16>(childIndex);
}

void BtRuntimeComposite::OnChildDeactivation(BtSearchData& search, int32 childIndex,
                                             BtNodeResult& result,
                                             bool requestedFromValidInstance) const noexcept {
    const BtRuntimeNode* child = ChildNode(childIndex);
    const uint16 activeInstance = search.Owner().ActiveInstanceIndex();
    if (child != nullptr && child->Kind() == BtRuntimeNodeKind::Task) {
        for (BtExecutionIndex service : static_cast<const BtRuntimeTask*>(child)->Services()) {
            search.AddUniqueUpdate(
                BtCompositeAuxUpdate(*BtCompositeServiceAt(OwnerTemplate(), service),
                                     activeInstance, BtNodeUpdateMode::Remove));
        }
    } else if (child != nullptr) {
        static_cast<const BtRuntimeComposite*>(child)->OnNodeDeactivation(search, result);
    }

    // 결과를 바꿀 수 있게 composite 뒤에 decorator에 알린다(UE).
    const bool canNotify = !useDecoratorsDeactivationCheck_ ||
                           CanNotifyDecoratorsOnDeactivation(search, childIndex, result);
    if (canNotify) {
        NotifyDecoratorsOnDeactivation(search, childIndex, result, requestedFromValidInstance);
    }
}

void BtRuntimeComposite::OnNodeActivation(BtSearchData& search) const noexcept {
    OnNodeRestart(search);

    if (useNodeActivationNotify_) {
        NotifyNodeActivation(search);
    }

    const uint16 activeInstance = search.Owner().ActiveInstanceIndex();
    for (BtExecutionIndex index : services_) {
        const BtRuntimeService& service = *BtCompositeServiceAt(OwnerTemplate(), index);
        search.AddUniqueUpdate(
            BtCompositeAuxUpdate(service, activeInstance, BtNodeUpdateMode::Add));
        const BehaviorTreeComponent::SearchCallbackScope callback(search.Owner());
        service.NotifyParentActivation(search);
    }
}

void BtRuntimeComposite::OnNodeDeactivation(BtSearchData& search,
                                            BtNodeResult& result) const noexcept {
    if (useNodeDeactivationNotify_) {
        NotifyNodeDeactivation(search, result);
    }

    BehaviorTreeComponent& owner = search.Owner();
    const uint16 activeInstance = owner.ActiveInstanceIndex();
    for (BtExecutionIndex index : services_) {
        search.AddUniqueUpdate(BtCompositeAuxUpdate(*BtCompositeServiceAt(OwnerTemplate(), index),
                                                    activeInstance, BtNodeUpdateMode::Remove));
    }

    if (!applyDecoratorScope_) {
        return;
    }

    // 이 composite 범위의 보조 노드를 빼고 범위 안 Add 대기를 지운다(UE).
    const BtNodeIndex from{activeInstance, ExecutionIndex()};
    const BtNodeIndex to{activeInstance, lastExecutionIndex_};
    owner.UnregisterAuxNodesInRange(from, to);

    for (usize index = search.state.pendingUpdates.Size(); index > 0; --index) {
        const BtSearchUpdate& update = search.state.pendingUpdates[index - 1];
        if (update.mode != BtNodeUpdateMode::Add) {
            continue;
        }

        const BtRuntimeNode* node = update.auxNode != nullptr
                                        ? static_cast<const BtRuntimeNode*>(update.auxNode)
                                        : static_cast<const BtRuntimeNode*>(update.taskNode);
        const BtNodeIndex updateIndex{update.instanceIndex, node->ExecutionIndex()};
        if (from.TakesPriorityOver(updateIndex) && updateIndex.TakesPriorityOver(to)) {
            (void)search.state.pendingUpdates.TryRemoveAt(index - 1, 1);
        }
    }
}

void BtRuntimeComposite::OnNodeRestart(BtSearchData& search) const noexcept {
    BtCompositeMemory& memory = CompositeMemory(search);
    memory.currentChild = static_cast<int16>(BtChildNotInitialized);
    memory.overrideChild = static_cast<int16>(BtChildNotInitialized);
}

void BtRuntimeComposite::ConditionalNotifyChildExecution(BehaviorTreeComponent& owner,
                                                         uint8* memory, const BtRuntimeNode& child,
                                                         BtNodeResult& result) const noexcept {
    if (!useChildExecutionNotify_) {
        return;
    }

    const int32 childIndex = GetChildIndex(child);
    if (childIndex >= 0) {
        NotifyChildExecution(owner, memory, childIndex, result);
    }
}

bool BtRuntimeComposite::DoDecoratorsAllowExecution(BehaviorTreeComponent& owner,
                                                    int32 instanceIndex,
                                                    int32 childIndex) const noexcept {
    if (childIndex < 0 || static_cast<usize>(childIndex) >= children_.Size()) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) composite ({Node}) has no child {Child}",
                   OwnerTemplate().AssetName(), NodeName(), childIndex);
        return false;
    }

    const Span<const BtExecutionIndex> decorators = ChildDecorators(static_cast<usize>(childIndex));
    if (decorators.IsEmpty()) {
        return true;
    }

    const BehaviorTreeComponent::SearchCallbackScope callback(owner);
    const BehaviorTreeTemplate& tree = OwnerTemplate();
    const Span<const BtDecoratorLogic> operations =
        ChildDecoratorOps(static_cast<usize>(childIndex));
    if (operations.IsEmpty()) {
        // 모든 decorator가 허락해야 한다.
        for (BtExecutionIndex index : decorators) {
            const BtRuntimeDecorator& decorator = *BtCompositeDecoratorAt(tree, index);
            if (!decorator.WrappedCanExecute(owner, owner.NodeMemory(decorator, instanceIndex))) {
                if (owner.stepWriter_) {
                    owner.stepWriter_->AddForbidden(decorator, static_cast<usize>(instanceIndex));
                }

                return false;
            }
        }

        return true;
    }

    // 연산 stack을 따른다(깊이는 가지 연산 수 이하 — 만들기가 MaxBtDecoratorOps로 막는다).
    BtCompositeOperationFrame stack[MaxBtDecoratorOps];
    usize depth = 0;
    BtCompositeFailedGroup groups;
    bool result = true;
    for (const BtDecoratorLogic& operation : operations) {
        if (BtCompositeIsLogicOp(operation)) {
            BtCompositeOperationFrame& frame = stack[depth++];
            frame.numLeft = operation.number;
            frame.operation = operation.operation;
            frame.hasForcedResult = false;
            frame.forcedResult = false;
            continue;
        }

        if (operation.operation != BtDecoratorLogicOp::Test) {
            continue;
        }

        groups.OnTest(operation.number);
        const bool hasOverride = depth != 0 && stack[depth - 1].hasForcedResult;
        bool allowed = false;
        if (hasOverride) {
            allowed = stack[depth - 1].forcedResult;
        } else {
            const BtRuntimeDecorator& decorator =
                *BtCompositeDecoratorAt(tree, decorators[operation.number]);
            allowed =
                decorator.WrappedCanExecute(owner, owner.NodeMemory(decorator, instanceIndex));
        }

        result = BtCompositeUpdateOperationStack(stack, depth, allowed, groups);
        if (depth == 0) {
            if (!result && owner.stepWriter_) {
                owner.stepWriter_->AddForbidden(
                    *BtCompositeDecoratorAt(tree, decorators[groups.failed]),
                    static_cast<usize>(instanceIndex));
            }

            break;
        }
    }

    return result;
}

BtCompositeMemory& BtRuntimeComposite::CompositeMemory(BtSearchData& search) const noexcept {
    return *static_cast<BtCompositeMemory*>(static_cast<void*>(search.SpecialMemory(*this)));
}

void BtRuntimeComposite::NotifyDecoratorsOnActivation(BtSearchData& search,
                                                      int32 childIndex) const noexcept {
    const BehaviorTreeComponent::SearchCallbackScope callback(search.Owner());
    const BehaviorTreeTemplate& tree = OwnerTemplate();
    const uint16 activeInstance = search.Owner().ActiveInstanceIndex();
    for (BtExecutionIndex index : ChildDecorators(static_cast<usize>(childIndex))) {
        const BtRuntimeDecorator& decorator = *BtCompositeDecoratorAt(tree, index);
        decorator.WrappedOnNodeActivation(search);

        switch (decorator.FlowAbortMode()) {
        case BtFlowAbortMode::LowerPriority:
            search.AddUniqueUpdate(
                BtCompositeAuxUpdate(decorator, activeInstance, BtNodeUpdateMode::Remove));
            break;
        case BtFlowAbortMode::Self:
        case BtFlowAbortMode::Both:
            search.AddUniqueUpdate(
                BtCompositeAuxUpdate(decorator, activeInstance, BtNodeUpdateMode::Add));
            break;
        case BtFlowAbortMode::None:
            break;
        }
    }
}

void BtRuntimeComposite::NotifyDecoratorsOnDeactivation(
    BtSearchData& search, int32 childIndex, BtNodeResult& result,
    bool requestedFromValidInstance) const noexcept {
    const BehaviorTreeComponent::SearchCallbackScope callback(search.Owner());
    const BehaviorTreeTemplate& tree = OwnerTemplate();
    const uint16 activeInstance = search.Owner().ActiveInstanceIndex();
    const Span<const BtExecutionIndex> decorators = ChildDecorators(static_cast<usize>(childIndex));
    if (result == BtNodeResult::Aborted) {
        // 중단은 알림만 한다(대기열은 UnregisterAuxNodesUpTo가 모은다 — UE).
        for (BtExecutionIndex index : decorators) {
            BtCompositeDecoratorAt(tree, index)->WrappedOnNodeDeactivation(search, result);
        }

        return;
    }

    for (BtExecutionIndex index : decorators) {
        const BtRuntimeDecorator& decorator = *BtCompositeDecoratorAt(tree, index);
        decorator.WrappedOnNodeProcessed(search, result);
        decorator.WrappedOnNodeDeactivation(search, result);

        if (!requestedFromValidInstance) {
            search.AddUniqueUpdate(
                BtCompositeAuxUpdate(decorator, activeInstance, BtNodeUpdateMode::Remove));
        } else if (decorator.FlowAbortMode() == BtFlowAbortMode::Self) {
            // Self 관찰자는 범위를 벗어났다.
            search.AddUniqueUpdate(
                BtCompositeAuxUpdate(decorator, activeInstance, BtNodeUpdateMode::Remove));
        } else if (decorator.FlowAbortMode() == BtFlowAbortMode::LowerPriority) {
            // LowerPriority 관찰자는 다시 켠다.
            search.AddUniqueUpdate(
                BtCompositeAuxUpdate(decorator, activeInstance, BtNodeUpdateMode::Add));
        }
    }
}

void BtRuntimeComposite::RequestDelayedExecution(BehaviorTreeComponent& owner,
                                                 BtNodeResult lastResult) const noexcept {
    owner.RequestExecution(lastResult);
}

void BtRuntimeComposite::NotifyDecoratorsOnDeactivationOutsideSearch(
    BehaviorTreeComponent& owner, int32 childIndex, BtNodeResult& result) const noexcept {
    BtSearchData detached(owner, owner.detachedSearch_);
    detached.state.Reset();
    NotifyDecoratorsOnDeactivation(detached, childIndex, result, true);
    detached.state.Reset();
}

void BtRuntimeComposite::NotifyDecoratorsOnFailedActivation(BtSearchData& search, int32 childIndex,
                                                            BtNodeResult& result) const noexcept {
    const BehaviorTreeComponent::SearchCallbackScope callback(search.Owner());
    const BehaviorTreeTemplate& tree = OwnerTemplate();
    const uint16 activeInstance = search.Owner().ActiveInstanceIndex();
    for (BtExecutionIndex index : ChildDecorators(static_cast<usize>(childIndex))) {
        const BtRuntimeDecorator& decorator = *BtCompositeDecoratorAt(tree, index);
        decorator.WrappedOnNodeProcessed(search, result);

        if (decorator.FlowAbortMode() == BtFlowAbortMode::LowerPriority ||
            decorator.FlowAbortMode() == BtFlowAbortMode::Both) {
            search.AddUniqueUpdate(
                BtCompositeAuxUpdate(decorator, activeInstance, BtNodeUpdateMode::Add));
        }
    }

    // 알림이 결과를 바꾼 뒤다.
    const BtRuntimeNode* const child = ChildNode(childIndex);
    if (search.Owner().stepWriter_ && child != nullptr) {
        search.Owner().stepWriter_->AddResult(*child, activeInstance, result);
    }
}

} // namespace rocks
