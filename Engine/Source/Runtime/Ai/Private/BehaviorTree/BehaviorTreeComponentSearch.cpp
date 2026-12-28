#include "../AiLog.h"
#include "Debugger/BehaviorTreeStepWriter.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeAuxiliary.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>

#include <string.h>

// behavior tree 실행 요청과 탐색이다(UE UBehaviorTreeComponent::RequestExecution·
// ProcessExecutionRequest·ApplySearchData 등 — Docs/Design/AiRuntime 4.5절).
namespace rocks {

namespace {

BtSearchUpdate BehaviorTreeRemoveUpdate(const BtRuntimeAuxiliary& node,
                                        uint16 instanceIndex) noexcept {
    BtSearchUpdate update;
    update.auxNode = &node;
    update.instanceIndex = instanceIndex;
    update.mode = BtNodeUpdateMode::Remove;
    return update;
}

// 활성 instance에서 탐색을 이어 갈 composite다(UE: 활성 노드 없음 = 뿌리, composite = 그것,
// task = 그 부모).
const BtRuntimeComposite* BehaviorTreeExecuteParent(const BtInstance& instance) noexcept {
    if (instance.activeNode == nullptr) {
        return instance.rootNode;
    }

    if (instance.activeNodeType == BtActiveNode::Composite) {
        return static_cast<const BtRuntimeComposite*>(instance.activeNode);
    }

    return instance.activeNode->ParentNode();
}

} // namespace

// --- 요청(4.5절) ---

void BehaviorTreeComponent::RequestExecution(BtNodeResult continueWithResult) noexcept {
    // task 도우미는 InProgress·Aborted로 잇지 않는다(UE RequestBranchEvaluation).
    if (continueWithResult == BtNodeResult::Aborted ||
        continueWithResult == BtNodeResult::InProgress) {
        return;
    }

    if (IsSuspended(BtBranchAction::ActiveNodeEvaluate)) {
        QueueBranchAction(ActiveNode(), continueWithResult, BtBranchAction::ActiveNodeEvaluate);
        return;
    }

    EvaluateBranch(continueWithResult);
}

void BehaviorTreeComponent::EvaluateBranch(BtNodeResult continueWithResult) noexcept {
    if (activeInstanceIndex_ >= instanceStack_.Size()) {
        return;
    }

    const BtInstance& active = instanceStack_[activeInstanceIndex_];
    const BtRuntimeComposite* parent = BehaviorTreeExecuteParent(active);
    const BtRuntimeNode& requestedBy =
        active.activeNode != nullptr ? *active.activeNode : *active.rootNode;
    // 끝난 task는 결과로만 남긴다(UE).
    constexpr bool IsRecorded = false;
    RequestExecution(*parent, static_cast<int32>(instanceStack_.Size()) - 1, requestedBy, -1,
                     continueWithResult, IsRecorded);
}

// --- decorator 중단 요청(5.3절) ---

void BehaviorTreeComponent::RequestBranchEvaluation(const BtRuntimeDecorator& decorator) noexcept {
    if (IsSuspended(BtBranchAction::DecoratorEvaluate)) {
        QueueBranchAction(&decorator, BtNodeResult::Succeeded, BtBranchAction::DecoratorEvaluate);
        return;
    }

    EvaluateBranch(decorator);
}

void BehaviorTreeComponent::EvaluateBranch(const BtRuntimeDecorator& decorator) noexcept {
    // 범위는 중단 모드로 정한다: LowerPriority는 decorator 가지 안만(들어가기), Self는 가지 안
    // 노드부터 트리 끝까지(떠나기), Both는 실행 중인지로 고른다(UE).
    BtFlowAbortMode mode = decorator.FlowAbortMode();
    if (mode == BtFlowAbortMode::None) {
        return;
    }

    const BtRuntimeComposite* parent = decorator.ParentNode();
    const int32 instanceIndex = parent != nullptr ? FindInstanceContainingNode(*parent) : -1;
    if (instanceIndex < 0) {
        return;
    }

    // 지금 task보다 낮은 우선순위 decorator의 다시 시작 요청은 흐름이 깨진 것이다(UE ensure).
    const BtInstance& last = instanceStack_[instanceStack_.Size() - 1];
    if (last.activeNodeType == BtActiveNode::ActiveTask &&
        CalculateRelativePriority(decorator, *last.activeNode) == BtNodeRelativePriority::Lower) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) decorator ({Node}) requesting restart has lower "
                   "priority than current task ({Task})",
                   CurrentAssetName(), decorator.NodeName(), last.activeNode->NodeName());
    }

    const int32 childIndex = decorator.ChildIndex();
    if (mode == BtFlowAbortMode::Both) {
        mode = IsExecutingBranch(decorator, childIndex) ? BtFlowAbortMode::Self
                                                        : BtFlowAbortMode::LowerPriority;
    }

    RequestExecution(*parent, instanceIndex, decorator, childIndex,
                     mode == BtFlowAbortMode::Self ? BtNodeResult::Failed : BtNodeResult::Aborted);
}

void BehaviorTreeComponent::RequestBranchActivation(const BtRuntimeDecorator& decorator,
                                                    bool requestEvenIfExecuting) noexcept {
    if (IsSuspended(BtBranchAction::DecoratorActivate)) {
        QueueBranchAction(&decorator, BtNodeResult::Succeeded,
                          requestEvenIfExecuting ? BtBranchAction::DecoratorActivateEvenIfExecuting
                                                 : BtBranchAction::DecoratorActivateIfNotExecuting);
        return;
    }

    ActivateBranch(decorator, requestEvenIfExecuting);
}

void BehaviorTreeComponent::ActivateBranch(const BtRuntimeDecorator& decorator,
                                           bool forceEvenIfExecuting) noexcept {
    const int32 instanceIndex = FindInstanceContainingNode(decorator);
    const BtRuntimeComposite* parent = decorator.ParentNode();
    if (instanceIndex < 0 || parent == nullptr) {
        return;
    }

    const int32 childIndex = decorator.ChildIndex();
    if (!IsExecutingBranch(decorator, childIndex)) {
        // 가지 활성으로 이어진다.
        EvaluateBranch(decorator);
        return;
    }

    // 지금 요청이 이 가지 뿌리를 비활성으로 하는 것인지다(UE bIsDeactivatingBranchRoot).
    const BtNodeIndex decoratorIndex{static_cast<uint16>(instanceIndex),
                                     decorator.ExecutionIndex()};
    const bool deactivatingBranchRoot =
        executionRequest_.continueWithResult == BtNodeResult::Failed &&
        executionRequest_.searchStart == decoratorIndex;
    if (forceEvenIfExecuting || IsAbortPending() || deactivatingBranchRoot) {
        // Aborted로 이 가지를 처음부터 다시 한다.
        RequestExecution(*parent, instanceIndex, decorator, childIndex, BtNodeResult::Aborted);
    }
}

void BehaviorTreeComponent::RequestBranchDeactivation(
    const BtRuntimeDecorator& decorator) noexcept {
    if (IsSuspended(BtBranchAction::DecoratorDeactivate)) {
        QueueBranchAction(&decorator, BtNodeResult::Succeeded, BtBranchAction::DecoratorDeactivate);
        return;
    }

    DeactivateBranch(decorator);
}

void BehaviorTreeComponent::DeactivateBranch(const BtRuntimeDecorator& decorator) noexcept {
    const int32 childIndex = decorator.ChildIndex();
    if (IsExecutingBranch(decorator, childIndex)) {
        EvaluateBranch(decorator);
        return;
    }

    const BtRuntimeComposite* parent = decorator.ParentNode();
    if (parent == nullptr || static_cast<usize>(childIndex) >= parent->ChildCount()) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) decorator ({Node}) has no parent or is not a valid "
                   "child",
                   CurrentAssetName(), decorator.NodeName());
        return;
    }

    // latent 중단을 기다리는 가지의 decorator가 다시 바뀌면 부모의 모든 자식을 다시 본다(UE).
    if (IsAbortPending()) {
        RequestExecution(*parent, FindInstanceContainingNode(decorator), decorator, -1,
                         BtNodeResult::Aborted);
    }

    const BtRuntimeNode* branchNode = parent->ChildNode(childIndex);
    if (branchNode == nullptr || branchNode->Kind() != BtRuntimeNodeKind::Composite) {
        return;
    }

    RequestUnregisterAuxNodesInBranch(*static_cast<const BtRuntimeComposite*>(branchNode));
}

void BehaviorTreeComponent::RequestUnregisterAuxNodesInBranch(
    const BtRuntimeComposite& node) noexcept {
    if (IsSuspended(BtBranchAction::UnregisterAuxNodes)) {
        QueueBranchAction(&node, BtNodeResult::Succeeded, BtBranchAction::UnregisterAuxNodes);
        return;
    }

    UnregisterAuxNodesInBranch(node, true);
}

BtNodeRelativePriority
BehaviorTreeComponent::CalculateRelativePriority(const BtRuntimeNode& a,
                                                 const BtRuntimeNode& b) const noexcept {
    if (&a == &b) {
        return BtNodeRelativePriority::Same;
    }

    const int32 instanceA = FindInstanceContainingNode(a);
    const int32 instanceB = FindInstanceContainingNode(b);
    if (instanceA == instanceB) {
        return a.ExecutionIndex() < b.ExecutionIndex() ? BtNodeRelativePriority::Higher
                                                       : BtNodeRelativePriority::Lower;
    }

    if (instanceA >= 0 && instanceB >= 0) {
        return instanceA < instanceB ? BtNodeRelativePriority::Higher
                                     : BtNodeRelativePriority::Lower;
    }

    return instanceA >= 0 ? BtNodeRelativePriority::Higher : BtNodeRelativePriority::Lower;
}

bool BehaviorTreeComponent::IsExecutingBranch(const BtRuntimeNode& node,
                                              int32 childIndex) const noexcept {
    const int32 instanceIndex = FindInstanceContainingNode(node);
    if (instanceIndex < 0 ||
        instanceStack_[static_cast<usize>(instanceIndex)].activeNode == nullptr) {
        return false;
    }

    const BtInstance& instance = instanceStack_[static_cast<usize>(instanceIndex)];
    if (&node == instance.rootNode || &node == instance.activeNode) {
        return true;
    }

    const BtRuntimeComposite* parent = node.ParentNode();
    if (parent == nullptr) {
        return false;
    }

    // 다음 가지 순번과 비교한다.
    const BtExecutionIndex activeIndex = instance.activeNode->ExecutionIndex();
    const BtExecutionIndex nextChildIndex = parent->ChildExecutionIndex(childIndex + 1);
    return activeIndex >= node.ExecutionIndex() && activeIndex < nextChildIndex;
}

bool BehaviorTreeComponent::FindCommonParent(const BtRuntimeComposite& nodeA, uint16 instanceA,
                                             const BtRuntimeComposite& nodeB, uint16 instanceB,
                                             const BtRuntimeComposite*& commonParent,
                                             uint16& commonInstance) const noexcept {
    // 같은 instance(뿌리에 가까운 쪽)의 두 노드를 구한다.
    commonInstance = instanceA <= instanceB ? instanceA : instanceB;
    const BtInstance& common = instanceStack_[commonInstance];

    const BtRuntimeComposite* a =
        commonInstance == instanceA ? &nodeA : common.activeNode->ParentNode();
    const BtRuntimeComposite* b =
        commonInstance == instanceB ? &nodeB : common.activeNode->ParentNode();

    // 활성 노드가 뿌리였으면(부모 없음) 뿌리다.
    if (a == nullptr && commonInstance != instanceA) {
        a = common.rootNode;
    }

    if (b == nullptr && commonInstance != instanceB) {
        b = common.rootNode;
    }

    if (a == nullptr || b == nullptr) {
        // 실행 흐름이 깨졌다(UE Fatal).
        platform::Fatal(
            "BehaviorTreeComponent::FindCommonParent has no node in the common instance");
    }

    while (a->TreeDepth() > b->TreeDepth()) {
        a = a->ParentNode();
    }

    while (b->TreeDepth() > a->TreeDepth()) {
        b = b->ParentNode();
    }

    while (a != b) {
        a = a->ParentNode();
        b = b->ParentNode();
    }

    commonParent = a;
    return true;
}

void BehaviorTreeComponent::RequestExecution(const BtRuntimeComposite& requestedOn,
                                             int32 instanceIndex, const BtRuntimeNode& requestedBy,
                                             int32 requestedByChildIndex,
                                             BtNodeResult continueWithResult,
                                             bool isRecorded) noexcept {
    if (!isRunning_ || activeInstanceIndex_ >= instanceStack_.Size()) {
        return;
    }

    // UE BehaviorTreeComponent.cpp:1163: 주인 Actor가 파괴 대기면 탐색하지 않는다.
    if (HasWorld() && GetWorld().IsPendingDestroy(GetOwner())) {
        return;
    }

    // 노드가 다 떨어진 대기를 먼저 처리해야 한다.
    if (pendingExecution_.IsSet() && pendingExecution_.outOfNodes) {
        return;
    }

    const uint16 instance = static_cast<uint16>(instanceIndex);
    const bool switchToHigherPriority = continueWithResult == BtNodeResult::Aborted;
    const bool alreadyHasRequest = executionRequest_.executeNode != nullptr;

    BtNodeIndex executionIndex{instance, requestedBy.ExecutionIndex()};
    BtExecutionIndex lastExecutionIndex = InvalidBtExecutionIndex;

    // 미룬 branch action이 지울 가지 안의 요청은 버린다.
    if (suspendedBranchActions_ != BtBranchAction::None) {
        for (const BranchActionInfo& info : pendingBranchActions_) {
            const BtRuntimeComposite* branchRoot = nullptr;
            if (info.action == BtBranchAction::DecoratorDeactivate && info.node != nullptr) {
                const auto* decorator = static_cast<const BtRuntimeAuxiliary*>(info.node);
                const BtRuntimeNode* myNode = decorator->MyNode();
                if (myNode != nullptr && myNode->Kind() == BtRuntimeNodeKind::Composite) {
                    branchRoot = static_cast<const BtRuntimeComposite*>(myNode);
                }
            } else if (info.action == BtBranchAction::UnregisterAuxNodes) {
                branchRoot = static_cast<const BtRuntimeComposite*>(info.node);
            }

            if (branchRoot == nullptr) {
                continue;
            }

            const int32 branchInstance = FindInstanceContainingNode(*branchRoot);
            if (branchInstance < 0) {
                continue;
            }

            const BtNodeIndex from{static_cast<uint16>(branchInstance),
                                   branchRoot->ExecutionIndex()};
            const BtNodeIndex to{static_cast<uint16>(branchInstance),
                                 branchRoot->LastExecutionIndex()};
            // 범위 [from, to] 안이다(UE FBTNodeIndexRange::Contains).
            if (!executionIndex.TakesPriorityOver(from) && !to.TakesPriorityOver(executionIndex)) {
                return;
            }
        }
    }

    if (switchToHigherPriority && requestedByChildIndex >= 0) {
        executionIndex.executionIndex =
            requestedOn.ChildExecutionIndex(requestedByChildIndex, BtChildIndexMode::FirstNode);
        // 허락 범위 밖 첫 순번이다.
        lastExecutionIndex =
            requestedOn.ChildExecutionIndex(requestedByChildIndex + 1, BtChildIndexMode::FirstNode);
    }

    const BtNodeIndex searchEnd{instance, lastExecutionIndex};
    const auto addRequestStep = [&](bool isAccepted) noexcept {
        if (stepWriter_ && isRecorded) {
            stepWriter_->AddRequest(requestedBy, instance, isAccepted);
        }
    };

    // 이미 더 앞선 요청이 있으면 끝 범위만 고친다.
    if (alreadyHasRequest && executionRequest_.searchStart.TakesPriorityOver(executionIndex)) {
        if (switchToHigherPriority) {
            if (executionRequest_.searchEnd.IsSet() &&
                executionRequest_.searchEnd.TakesPriorityOver(searchEnd)) {
                executionRequest_.searchEnd = searchEnd;
            }
        } else if (executionRequest_.searchEnd.IsSet()) {
            executionRequest_.searchEnd = BtNodeIndex();
        }

        addRequestStep(true);
        return;
    }

    // 탐색 결과 적용·latent 중단 대기 중에는 비활성 가지의 요청을 버린다.
    if (searchState_.filterOutRequestFromDeactivatedBranch || waitingForLatentAborts_) {
        if (searchState_.searchRootNode != executionIndex &&
            searchState_.searchRootNode.TakesPriorityOver(executionIndex) &&
            searchState_.deactivatedBranchStart.IsSet()) {
            if (executionIndex.instanceIndex > searchState_.deactivatedBranchStart.instanceIndex) {
                addRequestStep(false);
                return;
            }

            if (executionIndex.instanceIndex == searchState_.deactivatedBranchStart.instanceIndex &&
                executionIndex.executionIndex >=
                    searchState_.deactivatedBranchStart.executionIndex &&
                executionIndex.executionIndex < searchState_.deactivatedBranchEnd.executionIndex) {
                addRequestStep(false);
                return;
            }
        }
    }

    if (switchToHigherPriority) {
        // 요청 가지의 decorator를 본다(지금 실행 중인 가지의 다시 시작이면 보지 않는다).
        const bool checkDecorators =
            requestedByChildIndex >= 0 && !IsExecutingBranch(requestedBy, requestedByChildIndex);
        if (checkDecorators &&
            !requestedOn.DoDecoratorsAllowExecution(*this, instanceIndex, requestedByChildIndex)) {
            addRequestStep(false);
            return;
        }

        // 요청 노드와 앞 공통·활성 노드의 공통 부모를 구한다.
        const BtRuntimeComposite* currentNode = executionRequest_.executeNode;
        uint16 currentInstance = executionRequest_.executeInstanceIndex;
        if (currentNode == nullptr) {
            currentNode = BehaviorTreeExecuteParent(instanceStack_[activeInstanceIndex_]);
            currentInstance = activeInstanceIndex_;
        }

        if (executionRequest_.executeNode != &requestedOn) {
            const BtRuntimeComposite* commonParent = nullptr;
            uint16 commonInstance = InvalidBtExecutionIndex;
            (void)FindCommonParent(requestedOn, instance, *currentNode, currentInstance,
                                   commonParent, commonInstance);

            // 공통 부모와 요청 부모 사이 decorator를 본다.
            int32 iteratorInstance = instanceIndex;
            for (const BtRuntimeComposite* it = &requestedOn;
                 it != nullptr && it != commonParent;) {
                const BtRuntimeComposite* parent = it->ParentNode();
                int32 childIndex = -1;
                if (parent == nullptr) {
                    // instance stack을 올라간다.
                    if (iteratorInstance <= 0) {
                        break;
                    }

                    --iteratorInstance;
                    const BtRuntimeNode* subtreeTask =
                        instanceStack_[static_cast<usize>(iteratorInstance)].activeNode;
                    parent = subtreeTask->ParentNode();
                    childIndex = parent->GetChildIndex(*subtreeTask);
                } else {
                    childIndex = parent->GetChildIndex(*it);
                }

                if (!parent->DoDecoratorsAllowExecution(*this, iteratorInstance, childIndex)) {
                    addRequestStep(false);
                    return;
                }

                it = parent;
            }

            executionRequest_.executeNode = commonParent;
            executionRequest_.executeInstanceIndex = commonInstance;
        }
    } else {
        // 논리 연산이 있는 가지 decorator의 요청이면 아직 허락할 때 무시한다.
        const bool checkDecorators =
            requestedByChildIndex >= 0 &&
            static_cast<usize>(requestedByChildIndex) < requestedOn.ChildCount() &&
            !requestedOn.ChildDecoratorOps(static_cast<usize>(requestedByChildIndex)).IsEmpty() &&
            requestedBy.Kind() == BtRuntimeNodeKind::Decorator;
        if (checkDecorators &&
            requestedOn.DoDecoratorsAllowExecution(*this, instanceIndex, requestedByChildIndex)) {
            addRequestStep(false);
            return;
        }

        executionRequest_.executeNode = &requestedOn;
        executionRequest_.executeInstanceIndex = instance;
    }

    addRequestStep(true);

    // 끝 범위는 높은 우선순위로 바꿀 때나 앞 범위가 더 좁을 때만 둔다.
    if ((!alreadyHasRequest && switchToHigherPriority) ||
        (executionRequest_.searchEnd.IsSet() &&
         executionRequest_.searchEnd.TakesPriorityOver(searchEnd))) {
        executionRequest_.searchEnd = searchEnd;
    }

    executionRequest_.searchStart = executionIndex;
    executionRequest_.continueWithResult = continueWithResult;
    executionRequest_.tryNextChild = !switchToHigherPriority;
    executionRequest_.isRestart = &requestedBy != ActiveNode();
    pendingExecution_.Lock();

    // 더 중요한 요청이면 지금 탐색을 멈춘다.
    if (searchState_.searchInProgress) {
        searchState_.postponeSearch = true;
    }

    // latent 중단 중에는 요청만 모으고 그 탐색의 변경을 되돌린다.
    const bool activeNodeAborting =
        !instanceStack_.IsEmpty() &&
        instanceStack_[instanceStack_.Size() - 1].activeNodeType == BtActiveNode::AbortingTask;
    if (waitingForLatentAborts_ || activeNodeAborting) {
        executionRequest_.searchEnd = BtNodeIndex();
        RollbackSearchChanges();
    }

    if (!waitingForLatentAborts_) {
        ScheduleExecutionUpdate();
    }
}

// --- 탐색(4.5절) ---

void BehaviorTreeComponent::ProcessExecutionRequest() noexcept {
    requestedFlowUpdate_ = false;
    BtSearchData search = SearchView();
    if (!IsRegistered() || activeInstanceIndex_ >= instanceStack_.Size()) {
        return;
    }

    if (isPaused_ || waitingForLatentAborts_) {
        return;
    }

    if (pendingExecution_.IsSet()) {
        ProcessPendingExecution();
        return;
    }

    if (executionRequest_.executeNode == nullptr) {
        return;
    }

    bool searchValid = true;
    searchState_.rollbackInstanceIndex = activeInstanceIndex_;
    searchState_.rollbackDeactivatedBranchStart = searchState_.deactivatedBranchStart;
    searchState_.rollbackDeactivatedBranchEnd = searchState_.deactivatedBranchEnd;
    searchState_.searchRootNode = BtNodeIndex{executionRequest_.executeInstanceIndex,
                                              executionRequest_.executeNode->ExecutionIndex()};

    BtNodeResult nodeResult = executionRequest_.continueWithResult;
    const BtRuntimeTask* nextTask = nullptr;

    // 탐색 되돌림용 사본이다.
    CopyInstanceMemoryToPersistent();

    // 실행 노드까지 비활성으로 만든다.
    if (instanceStack_[activeInstanceIndex_].activeNode != executionRequest_.executeNode) {
        int32 lastDeactivatedChild = -1;
        const bool deactivated =
            DeactivateUpTo(*executionRequest_.executeNode, executionRequest_.executeInstanceIndex,
                           nodeResult, lastDeactivatedChild);
        if (!deactivated) {
            // 트리를 다시 시작했다 — 대기 갱신은 버린다.
            searchState_.pendingUpdates.Clear();
            return;
        }

        if (lastDeactivatedChild != -1) {
            // 결과 적용 중 요청을 거를 비활성 가지다.
            const uint16 executeInstance = executionRequest_.executeInstanceIndex;
            searchState_.deactivatedBranchStart = BtNodeIndex{
                executeInstance, executionRequest_.executeNode->ChildExecutionIndex(
                                     lastDeactivatedChild, BtChildIndexMode::FirstNode)};
            searchState_.deactivatedBranchEnd = BtNodeIndex{
                executeInstance, executionRequest_.executeNode->ChildExecutionIndex(
                                     lastDeactivatedChild + 1, BtChildIndexMode::FirstNode)};
        }
    }

    const BtRuntimeComposite* testNode = executionRequest_.executeNode;
    searchState_.AssignSearchId();
    searchState_.postponeSearch = false;
    searchState_.searchInProgress = true;

    // 뿌리 활성은 부모 composite가 할 수 없다.
    {
        BtInstance& active = instanceStack_[activeInstanceIndex_];
        if (active.activeNode == nullptr) {
            active.activeNode = active.rootNode;
            active.rootNode->OnNodeActivation(search);
        }
    }

    if (!executionRequest_.tryNextChild) {
        // 다시 시작: 탐색 시작보다 덜 중요한 보조 노드를 뺀다.
        const BtNodeIndex start = executionRequest_.searchStart;
        const BtNodeIndex deactivate{start.instanceIndex,
                                     static_cast<BtExecutionIndex>(start.executionIndex - 1)};
        UnregisterAuxNodesUpTo(start.executionIndex != 0 ? deactivate : start);

        // 탐색 범위를 쓰도록 실행 노드를 다시 활성한다.
        executionRequest_.executeNode->OnNodeRestart(search);
        searchState_.searchStart = executionRequest_.searchStart;
        searchState_.searchEnd = executionRequest_.searchEnd;
    } else {
        // 요청 노드의 보조 노드는 우선순위가 높으므로 남긴다.
        if (executionRequest_.continueWithResult == BtNodeResult::Failed) {
            UnregisterAuxNodesUpTo(executionRequest_.searchStart);
        }

        searchState_.searchStart = BtNodeIndex();
        searchState_.searchEnd = BtNodeIndex();
    }

    if (stepWriter_) {
        stepWriter_->ReadBlackboard(*this);
    }

    // 다음 task를 찾는다.
    while (testNode != nullptr && nextTask == nullptr) {
        const int32 childBranch = testNode->FindChildToExecute(search, nodeResult);
        const BtRuntimeNode& tested = *testNode;
        const uint16 testedInstance = activeInstanceIndex_;
        if (searchState_.postponeSearch) {
            testNode = nullptr;
            searchValid = false;
        } else if (childBranch == BtChildReturnToParent) {
            const BtRuntimeNode* childNode = testNode;
            const BtRuntimeComposite* previous = testNode;
            testNode = testNode->ParentNode();

            if (testNode == nullptr) {
                // instance를 떠난다: 뿌리를 직접 비활성한다.
                previous->OnNodeDeactivation(search, nodeResult);

                // 맨 위 instance는 반복할 수 있게 stack에 남긴다.
                if (activeInstanceIndex_ > 0) {
                    if (stepWriter_) {
                        const BtInstance& left = instanceStack_[activeInstanceIndex_];
                        stepWriter_->AddResult(*left.activeNode, activeInstanceIndex_, nodeResult);
                        stepWriter_->AddResult(tested, activeInstanceIndex_, nodeResult);
                        stepWriter_->LeaveTree(*this, activeInstanceIndex_);
                    }

                    instanceStack_[activeInstanceIndex_].DeactivateNodes(search,
                                                                         activeInstanceIndex_);
                    (void)searchState_.pendingNotifies.TryPushBack(
                        BtSearchUpdateNotify{activeInstanceIndex_, nodeResult});
                    --activeInstanceIndex_;

                    childNode = instanceStack_[activeInstanceIndex_].activeNode;
                    testNode = childNode->ParentNode();
                    if (stepWriter_) {
                        stepWriter_->AddResult(*childNode, activeInstanceIndex_, nodeResult);
                    }
                }
            }

            if (testNode != nullptr) {
                const bool requestedFromValidInstance =
                    activeInstanceIndex_ <= executionRequest_.executeInstanceIndex;
                testNode->OnChildDeactivation(search, testNode->GetChildIndex(search, *childNode),
                                              nodeResult, requestedFromValidInstance);
            }
        } else if (childBranch >= 0 && static_cast<usize>(childBranch) < testNode->ChildCount()) {
            const BtRuntimeNode* child = testNode->ChildNode(childBranch);
            if (child->Kind() == BtRuntimeNodeKind::Task) {
                nextTask = static_cast<const BtRuntimeTask*>(child);
                testNode = nullptr;
            } else {
                testNode = static_cast<const BtRuntimeComposite*>(child);
            }
        }

        // 비활성 알림이 결과를 바꾼 뒤다. 떠난 트리의 뿌리는 위에서 적었다.
        if (stepWriter_ && testedInstance == activeInstanceIndex_) {
            stepWriter_->AddResult(tested, activeInstanceIndex_, nodeResult);
        }
    }

    // 찾은 task가 요청 범위 안인지 본다.
    if (nextTask != nullptr) {
        const BtNodeIndex nextTaskIndex{activeInstanceIndex_, nextTask->ExecutionIndex()};
        searchValid = nextTaskIndex.TakesPriorityOver(executionRequest_.searchEnd);

        // 자신을 다시 시작하지 않는 task가 이미 실행 중이면 탐색을 버린다.
        if (searchValid && nextTask->IgnoreRestartSelf() &&
            instanceStack_[activeInstanceIndex_].HasActiveNode(nextTaskIndex.executionIndex)) {
            searchValid = false;
        }
    }

    // latent 중단이 끝날 때까지 탐색 전 상태를 지키려면 변경을 되돌린다(UE).
    if (!searchValid || searchState_.postponeSearch) {
        RollbackSearchChanges();
    }

    searchState_.searchInProgress = false;

    if (searchState_.postponeSearch) {
        // 더 중요한 요청이 왔다 — 다음 Tick에 다시 탐색한다.
        ScheduleExecutionUpdate();
        return;
    }

    executionRequest_ = ExecutionRequest();

    // AbortCurrentTask가 새 요청을 하면 다시 잠긴다.
    pendingExecution_.Unlock();

    if (searchValid) {
        if (instanceStack_[instanceStack_.Size() - 1].activeNodeType == BtActiveNode::ActiveTask) {
            // task가 자기 중단 안에서 트리를 멈추거나 바꿔도 중단이 끝난 뒤에 한다(AID102).
            SuspendScope suspend(*this, BtBranchAction::ChangingTopologyActions);

            // 중단한 task가 비활성 가지 안에서 하는 요청을 막는다.
            searchState_.filterOutRequestFromDeactivatedBranch = true;
            AbortCurrentTask();
            searchState_.filterOutRequestFromDeactivatedBranch = false;
        }

        // 그 중단이 트리를 멈췄으면 이을 것이 없다.
        if (instanceStack_.IsEmpty()) {
            return;
        }

        // 모두 되돌렸으면 잠겨 있다.
        if (!pendingExecution_.IsLocked()) {
            pendingExecution_.nextTask = nextTask;
            pendingExecution_.outOfNodes = nextTask == nullptr;
        }
    }

    ProcessPendingExecution();
}

void BehaviorTreeComponent::ProcessPendingExecution() noexcept {
    // 지금 task가 아직 중단 중이면 잇지 못한다.
    if (waitingForLatentAborts_ || !pendingExecution_.IsSet()) {
        return;
    }

    const PendingExecution saved = pendingExecution_;
    pendingExecution_ = PendingExecution();

    // 새 task보다 덜 중요한 보조 노드를 모은다(반복 decorator 등).
    const BtNodeIndex nextTaskIndex =
        saved.nextTask != nullptr
            ? BtNodeIndex{activeInstanceIndex_, saved.nextTask->ExecutionIndex()}
            : BtNodeIndex{0, 0};
    UnregisterAuxNodesUpTo(nextTaskIndex);

    // 실행 가지 판정이 맞지 않는 동안 모든 branch action을 미룬다.
    SuspendBranchActions(BtBranchAction::All);

    ApplySearchData(saved.nextTask);

    // 활성 instance 위 instance를 보관하고 뺀다(AI2d).
    if (instanceStack_.Size() > static_cast<usize>(activeInstanceIndex_) + 1) {
        for (usize index = static_cast<usize>(activeInstanceIndex_) + 1;
             index < instanceStack_.Size(); ++index) {
            CleanupInstance(instanceStack_[index], BtMemoryClear::StoreSubtree);
        }

        const usize keep = static_cast<usize>(activeInstanceIndex_) + 1;
        const Result<void> removed = instanceStack_.TryRemoveAt(keep, instanceStack_.Size() - keep);
        ROCKS_ASSERT(removed);
    }

    if (saved.nextTask != nullptr && activeInstanceIndex_ < instanceStack_.Size()) {
        // ExecuteTask가 활성 task를 둔 뒤 resume한다.
        ExecuteTask(*saved.nextTask);
        return;
    }

    ResumeBranchActions();
    OnTreeFinished();
}

void BehaviorTreeComponent::RollbackSearchChanges() noexcept {
    if (searchState_.rollbackInstanceIndex < 0) {
        return;
    }

    activeInstanceIndex_ = static_cast<uint16>(searchState_.rollbackInstanceIndex);
    searchState_.deactivatedBranchStart = searchState_.rollbackDeactivatedBranchStart;
    searchState_.deactivatedBranchEnd = searchState_.rollbackDeactivatedBranchEnd;

    searchState_.rollbackInstanceIndex = -1;
    searchState_.rollbackDeactivatedBranchStart = BtNodeIndex();
    searchState_.rollbackDeactivatedBranchEnd = BtNodeIndex();
    if (stepWriter_) {
        stepWriter_->ForgetLeftTrees();
    }

    if (searchState_.preserveActiveNodeMemoryOnRollback) {
        for (BtInstance& instance : instanceStack_) {
            BtInstanceId& info = knownInstances_[instance.instanceIdIndex];
            const usize size =
                instance.activeNode != nullptr ? instance.activeNode->InstanceMemorySize() : 0;
            if (size != 0) {
                // 중단 중 활성 노드 memory는 지금 값을 보관 사본에 먼저 옮긴다.
                const uint32 offset = instance.activeNode->MemoryOffset();
                memcpy(info.persistentMemory.Data() + offset,
                       instance.instanceMemory.Data() + offset, size);
            }

            instance.instanceMemory.CopyFrom(info.persistentMemory);
        }
    } else {
        CopyInstanceMemoryFromPersistent();
    }

    ApplyDiscardedSearch();
}

bool BehaviorTreeComponent::DeactivateUpTo(const BtRuntimeComposite& node, uint16 nodeInstanceIndex,
                                           BtNodeResult& nodeResult,
                                           int32& lastDeactivatedChildIndex) noexcept {
    BtSearchData search = SearchView();
    const BtRuntimeNode* deactivatedChild = instanceStack_[activeInstanceIndex_].activeNode;
    bool deactivateRoot = true;

    if (deactivatedChild == nullptr && activeInstanceIndex_ > nodeInstanceIndex) {
        // 아직 활성하지 않은 instance는 뿌리부터다.
        deactivatedChild = instanceStack_[activeInstanceIndex_].rootNode;
        deactivateRoot = false;
    }

    while (deactivatedChild != nullptr) {
        const BtRuntimeComposite* notifyParent = deactivatedChild->ParentNode();
        if (notifyParent != nullptr) {
            lastDeactivatedChildIndex = notifyParent->GetChildIndex(search, *deactivatedChild);
            const bool requestedFromValidInstance = activeInstanceIndex_ <= nodeInstanceIndex;
            notifyParent->OnChildDeactivation(search, lastDeactivatedChildIndex, nodeResult,
                                              requestedFromValidInstance);
            if (stepWriter_) {
                stepWriter_->AddResult(*deactivatedChild, activeInstanceIndex_, nodeResult);
            }

            deactivatedChild = notifyParent;
        } else {
            // instance를 떠난다: 뿌리를 직접 비활성한다.
            if (deactivateRoot) {
                instanceStack_[activeInstanceIndex_].rootNode->OnNodeDeactivation(search,
                                                                                  nodeResult);
            }

            deactivateRoot = true;

            if (activeInstanceIndex_ == 0) {
                Log::Warning(LogBehaviorTree,
                             "Behavior tree ({Asset}) can't find the node to deactivate up to, "
                             "restarting",
                             CurrentAssetName());
                RestartTree();
                return false;
            }

            (void)searchState_.pendingNotifies.TryPushBack(
                BtSearchUpdateNotify{activeInstanceIndex_, nodeResult});
            --activeInstanceIndex_;
            deactivatedChild = instanceStack_[activeInstanceIndex_].activeNode;
        }

        if (deactivatedChild == &node) {
            break;
        }
    }

    return true;
}

// --- 대기열 적용(4.5절) ---

void BehaviorTreeComponent::ApplySearchData(const BtRuntimeNode* newActiveNode) noexcept {
    // 탐색이 확정됐다 — 더는 되돌리지 않는다.
    searchState_.rollbackInstanceIndex = -1;
    searchState_.rollbackDeactivatedBranchStart = BtNodeIndex();
    searchState_.rollbackDeactivatedBranchEnd = BtNodeIndex();

    // instance 비활성 알림을 보낸다(UE DeactivationNotify — 6.2절). 하위 트리를 올린 task의
    // OnTaskFinished hook이다. 결과 전달은 탐색이 부모 composite로 이미 했다.
    for (const BtSearchUpdateNotify& notify : searchState_.pendingNotifies) {
        if (notify.instanceIndex >= instanceStack_.Size()) {
            continue;
        }

        const BtRuntimeTask* task = instanceStack_[notify.instanceIndex].deactivationNotify;
        if (task != nullptr) {
            task->OnTaskFinished(*this, NodeMemory(*task, FindInstanceContainingNode(*task)),
                                 notify.result);
        }
    }

    const int32 newNodeExecutionIndex =
        newActiveNode != nullptr ? newActiveNode->ExecutionIndex() : 0;

    searchState_.filterOutRequestFromDeactivatedBranch = true;
    ApplyAllSearchUpdates(newNodeExecutionIndex, true);
    searchState_.filterOutRequestFromDeactivatedBranch = false;

    // 탐색·Tick 순서 차이를 메우려고 새로 더한 보조 노드를 Tick한다.
    TickNewlyAddedAuxNodes();

    searchState_.pendingUpdates.Clear();
    searchState_.pendingNotifies.Clear();
    searchState_.deactivatedBranchStart = BtNodeIndex();
    searchState_.deactivatedBranchEnd = BtNodeIndex();
}

void BehaviorTreeComponent::ApplyDiscardedSearch() noexcept {
    // UE bApplyAuxNodesFromFailedSearches 기본값(거짓)이다 — 대기열·알림만 버린다.
    searchState_.pendingUpdates.Clear();
    searchState_.pendingNotifies.Clear();
}

void BehaviorTreeComponent::ApplyAllSearchUpdates(int32 newNodeExecutionIndex,
                                                  bool doPostUpdate) noexcept {
    ApplySearchUpdates(newNodeExecutionIndex, false);
    if (doPostUpdate) {
        ApplySearchUpdates(newNodeExecutionIndex, true);
    }
}

void BehaviorTreeComponent::ApplySearchUpdates(int32 newNodeExecutionIndex,
                                               bool postUpdate) noexcept {
    // 적용 중에는 대기열에 더하지 않는다(UE) — 번호로 돈다. 전제: 아래 update·instance 참조는 보조
    // 노드 콜백(BecomeRelevant·CeaseRelevant) 너머로 쥔다. 콜백 중 branch action은 미뤄지고(4.9절)
    // 목록 용량은 미리 잡으므로 instance stack·대기열이 옮겨지지 않는다. 콜백이 이것을 바로 바꾸는
    // 길을 더하면 참조를 다시 얻어야 한다.
    for (usize index = 0; index < searchState_.pendingUpdates.Size(); ++index) {
        BtSearchUpdate& update = searchState_.pendingUpdates[index];
        if (update.postUpdate != postUpdate || update.instanceIndex >= instanceStack_.Size()) {
            continue;
        }

        if (update.auxNode == nullptr) {
            if (update.taskNode != nullptr) {
                ApplyParallelTaskUpdate(update, newNodeExecutionIndex);
            }

            continue;
        }

        // 뒤 처리가 그 instance를 활성으로 보게 한다.
        const uint16 savedActiveInstance = activeInstanceIndex_;
        activeInstanceIndex_ = update.instanceIndex;

        BtInstance& instance = instanceStack_[update.instanceIndex];
        const BtRuntimeAuxiliary& node = *update.auxNode;
        const bool active = instance.IsAuxNodeActive(node);

        if ((update.mode == BtNodeUpdateMode::Remove && !active) ||
            (update.mode == BtNodeUpdateMode::Add &&
             (active || static_cast<int32>(node.ExecutionIndex()) > newNodeExecutionIndex))) {
            update.applySkipped = true;
            activeInstanceIndex_ = savedActiveInstance;
            continue;
        }

        // 반복 실행에서 맨 위 뿌리의 service는 빼고 다시 넣지 않는다(UE).
        if (loopExecution_ && node.Kind() == BtRuntimeNodeKind::Service &&
            node.MyNode() == instanceStack_[0].rootNode &&
            (update.mode == BtNodeUpdateMode::Remove || instanceStack_[0].IsAuxNodeActive(node))) {
            activeInstanceIndex_ = savedActiveInstance;
            continue;
        }

        uint8* memory = instance.NodeMemory(node);
        if (update.mode == BtNodeUpdateMode::Remove) {
            instance.RemoveFromActiveAuxNodes(node);
            node.WrappedOnCeaseRelevant(*this, memory);
        } else {
            instance.AddToActiveAuxNodes(node);
            node.WrappedOnBecomeRelevant(*this, memory);
        }

        activeInstanceIndex_ = savedActiveInstance;
    }
}

void BehaviorTreeComponent::ApplyParallelTaskUpdate(BtSearchUpdate& update,
                                                    int32 newNodeExecutionIndex) noexcept {
    const BtRuntimeTask& task = *update.taskNode;
    const uint16 instanceIndex = update.instanceIndex;

    usize itemIndex = 0;
    bool active = false;
    {
        const BtInstance& instance = instanceStack_[instanceIndex];
        for (; itemIndex < instance.parallelTasks.Size(); ++itemIndex) {
            if (instance.parallelTasks[itemIndex].taskNode == &task) {
                active = instance.parallelTasks[itemIndex].status == BtTaskStatus::Active;
                break;
            }
        }
    }

    if ((update.mode == BtNodeUpdateMode::Remove && !active) ||
        (update.mode == BtNodeUpdateMode::Add &&
         (active || static_cast<int32>(task.ExecutionIndex()) > newNodeExecutionIndex))) {
        update.applySkipped = true;
        return;
    }

    // 뒤 처리가 그 instance를 활성으로 보게 한다.
    const uint16 savedActiveInstance = activeInstanceIndex_;
    activeInstanceIndex_ = instanceIndex;

    if (update.mode == BtNodeUpdateMode::Remove) {
        // AbortTask가 OnTaskFinished를 부르지 않게 메시지 관찰을 먼저 푼다(UE).
        UnregisterMessageObserversFrom(task);
        const BtNodeResult result =
            task.AbortTask(*this, instanceStack_[instanceIndex].NodeMemory(task));

        // AbortTask 안에서 FinishLatentAbort로 지워졌을 수 있다.
        const bool stillValid =
            instanceIndex < instanceStack_.Size() &&
            itemIndex < instanceStack_[instanceIndex].parallelTasks.Size() &&
            instanceStack_[instanceIndex].parallelTasks[itemIndex].taskNode == &task;
        if (stillValid) {
            if (result == BtNodeResult::InProgress) {
                instanceStack_[instanceIndex].MarkParallelTaskAsAbortingAt(itemIndex);
                waitingForLatentAborts_ = true;
            }

            OnTaskFinished(task, result);
        }
    } else if (!instanceStack_[instanceIndex].AddToParallelTasks(task, BtTaskStatus::Active)) {
        Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) parallel task list is full ({Node})",
                   CurrentAssetName(), task.NodeName());
    }

    activeInstanceIndex_ = savedActiveInstance;
}

void BehaviorTreeComponent::TickNewlyAddedAuxNodes() noexcept {
    for (const BtSearchUpdate& update : searchState_.pendingUpdates) {
        if (update.applySkipped || update.mode != BtNodeUpdateMode::Add ||
            update.auxNode == nullptr || update.instanceIndex >= instanceStack_.Size()) {
            continue;
        }

        // 다음 필요 시간은 다음 Tick이 다시 구한다.
        float ignored = 0.0f;
        BtInstance& instance = instanceStack_[update.instanceIndex];
        (void)update.auxNode->WrappedTickNode(*this, instance.NodeMemory(*update.auxNode),
                                              currentFrameDeltaTime_, ignored);
    }
}

// --- 보조 노드 빼기(4.5절) ---

void BehaviorTreeComponent::UnregisterAuxNodesUpTo(const BtNodeIndex& index) noexcept {
    for (usize instanceIndex = 0; instanceIndex < instanceStack_.Size(); ++instanceIndex) {
        const BtInstance& instance = instanceStack_[instanceIndex];
        const uint16 instanceNumber = static_cast<uint16>(instanceIndex);
        for (const BtRuntimeAuxiliary* node : instance.activeAuxNodes) {
            const BtNodeIndex auxIndex{instanceNumber, node->ExecutionIndex()};
            if (index.TakesPriorityOver(auxIndex)) {
                SearchView().AddUniqueUpdate(BehaviorTreeRemoveUpdate(*node, instanceNumber));
            }
        }
    }
}

void BehaviorTreeComponent::UnregisterAuxNodesInRange(const BtNodeIndex& from,
                                                      const BtNodeIndex& to) noexcept {
    for (usize instanceIndex = 0; instanceIndex < instanceStack_.Size(); ++instanceIndex) {
        const BtInstance& instance = instanceStack_[instanceIndex];
        const uint16 instanceNumber = static_cast<uint16>(instanceIndex);
        for (const BtRuntimeAuxiliary* node : instance.activeAuxNodes) {
            const BtNodeIndex auxIndex{instanceNumber, node->ExecutionIndex()};
            if (from.TakesPriorityOver(auxIndex) && auxIndex.TakesPriorityOver(to)) {
                SearchView().AddUniqueUpdate(BehaviorTreeRemoveUpdate(*node, instanceNumber));
            }
        }
    }
}

void BehaviorTreeComponent::UnregisterAuxNodesInBranch(const BtRuntimeComposite& node,
                                                       bool applyImmediately) noexcept {
    const int32 instanceIndex = FindInstanceContainingNode(node);
    if (instanceIndex < 0) {
        return;
    }

    // 바로 적용하면 지금 대기열을 옮겨 두고 같은 용량의 빈 대기열을 쓴다.
    Array<BtSearchUpdate> saved(*allocator_);
    if (applyImmediately) {
        saved = Move(searchState_.pendingUpdates);
        searchState_.pendingUpdates = Move(spareUpdates_);
        searchState_.pendingUpdates.Clear();
    }

    const uint16 instance = static_cast<uint16>(instanceIndex);
    UnregisterAuxNodesInRange(BtNodeIndex{instance, node.ExecutionIndex()},
                              BtNodeIndex{instance, node.LastExecutionIndex()});

    if (applyImmediately) {
        {
            SuspendScope suspend(*this, BtBranchAction::All);
            ApplyAllSearchUpdates(0, false);
        }

        spareUpdates_ = Move(searchState_.pendingUpdates);
        spareUpdates_.Clear();
        searchState_.pendingUpdates = Move(saved);
    }
}

} // namespace rocks
