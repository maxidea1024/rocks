#include "../AiLog.h"
#include "Debugger/BehaviorTreeStepWriter.h"

#include <Ai/AiSystemSwitch.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeAuxiliary.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeService.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Core/Assert.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

// behavior tree 실행기의 시작·정지·Tick·메시지·node memory다(UE UBehaviorTreeComponent —
// Docs/Design/AiRuntime 4.3절·4.4절·4.6절–4.10절). 탐색은 BehaviorTreeComponentSearch.cpp다.
namespace rocks {

namespace {

// 이름 없는 트리의 로그 이름이다.
constexpr StringView BehaviorTreeNoTreeName = "(no behavior tree)";

// template의 보조 노드(decorator·service) 수다(대기열·활성 목록 용량 — 4.11절).
usize BehaviorTreeAuxiliaryCount(const BehaviorTreeTemplate& tree) noexcept {
    usize count = 0;
    for (usize index = 0; index < tree.NodeCount(); ++index) {
        const BtRuntimeNodeKind kind = tree.Node(index)->Kind();
        if (kind == BtRuntimeNodeKind::Decorator || kind == BtRuntimeNodeKind::Service) {
            ++count;
        }
    }

    return count;
}

// template의 병렬 칸(자식 task를 병렬로 등록하는 composite) 수다(5.5절 용량 — AID22).
usize BehaviorTreeParallelSlotCount(const BehaviorTreeTemplate& tree) noexcept {
    usize count = 0;
    for (usize index = 0; index < tree.NodeCount(); ++index) {
        const BtRuntimeNode* node = tree.Node(index);
        if (node->Kind() == BtRuntimeNodeKind::Composite &&
            static_cast<const BtRuntimeComposite*>(node)->UsesParallelTask()) {
            ++count;
        }
    }

    return count;
}

// 병렬 칸마다 instance 목록에 잡는 항목 수다(Active 하나와 끝나기를 기다리는 Aborting 하나).
constexpr usize BehaviorTreeParallelEntriesPerSlot = 2;

const BtRuntimeService& BehaviorTreeServiceAt(const BehaviorTreeTemplate& tree,
                                              BtExecutionIndex index) noexcept {
    return *static_cast<const BtRuntimeService*>(tree.Node(index));
}

} // namespace

BehaviorTreeComponent::BehaviorTreeComponent(Allocator& allocator) noexcept
    : BrainComponent(allocator), defaultBehaviorTreeAsset_(allocator),
      scriptNodeObjects_(allocator), allocator_(&allocator), instanceStack_(allocator),
      knownInstances_(allocator), searchState_(allocator), detachedSearch_(allocator),
      spareUpdates_(allocator), pendingBranchActions_(allocator), taskMessageObservers_(allocator),
      gameplayTasks_(allocator), dynamicSubtrees_(allocator), tagCooldowns_(allocator),
      nodeInstances_(allocator), random_(DefaultBehaviorTreeRandomSeed) {
    // Tick은 ScheduleNextTick이 켜고 끈다(4.3절).
    PrimaryTick().tick = true;
    (void)SetTickEnabled(false);
}

BehaviorTreeComponent::~BehaviorTreeComponent() noexcept = default;

// --- 등록(UE InitializeComponent·UninitializeComponent) ---

Result<void> BehaviorTreeComponent::OnRegister() noexcept {
    // UE UBrainComponent::InitializeComponent: 주인 Actor의 blackboard를 찾아 둔다.
    if (blackboard_.IsNull() && !GetOwner().IsNull()) {
        blackboard_ = GetWorld().FindComponent<BlackboardComponent>(GetOwner());
        if (!blackboard_.IsNull()) {
            // UE도 찾은 blackboard에 자신을 알린다(CacheBrainComponent).
            const ObjectHandle self = Handle();
            auto cached = GetWorld().With<BlackboardComponent>(
                blackboard_,
                [self](BlackboardComponent& value) noexcept { value.CacheBrainComponent(self); });
            (void)cached;
        }
    }

    // UE는 하드 참조라 이미 로드돼 있다. Rocks는 soft 참조라 여기서 로드를 요청한다(6.6절).
    if (!defaultBehaviorTreeAsset_.IsNull()) {
        RequestDefaultTree();
    }

    return Result<void>::Success();
}

void BehaviorTreeComponent::OnUnregister() noexcept {
    ReleaseDefaultTree();
    defaultTemplates_ = SharedPtr<const BehaviorTreeTemplateSet>();
    startWaitsForDefaultTree_ = false;
    stepWriter_.Reset();
    if (IsSuspended(BtBranchAction::UninitializeComponent)) {
        QueueBranchAction(nullptr, BtNodeResult::Succeeded, BtBranchAction::UninitializeComponent);
        return;
    }

    RemoveAllInstances();
}

// --- 시작·정지(4.4절) ---

Result<void> BehaviorTreeComponent::StartTree(SharedPtr<const BehaviorTreeTemplateSet> templates,
                                              BtExecutionMode mode) noexcept {
    const BehaviorTreeTemplate* tree =
        templates && templates->TemplateCount() != 0 ? templates->Template(0) : nullptr;
    if (tree == nullptr) {
        Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) can't be started: {Reason}",
                   BehaviorTreeNoTreeName, StringView("no template"));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!tree->IsRunnable()) {
        Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) can't be started: {Reason}",
                   tree->AssetName(), StringView("the tree has no root node"));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!CanRunInWorld(*tree)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!IsBlackboardCompatible(*tree)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BehaviorTreeTemplate* currentRoot = RootTemplate();
    if (currentRoot != nullptr && currentRoot->Asset() == tree->Asset() && TreeHasBeenStarted()) {
        return Result<void>::Success();
    }

    if (currentRoot != nullptr) {
        Log::Info(LogBehaviorTree, "Behavior tree ({Current}) is replaced by ({Next})",
                  currentRoot->AssetName(), tree->AssetName());
    }

    StopTree(BtStopMode::Safe);

    treeStartInfo_.templates = Move(templates);
    treeStartInfo_.mode = mode;
    treeStartInfo_.pendingInitialize = true;
    return ProcessPendingInitialize();
}

Result<void> BehaviorTreeComponent::ProcessPendingInitialize() noexcept {
    if (IsSuspended(BtBranchAction::ProcessPendingInitialize)) {
        QueueBranchAction(nullptr, BtNodeResult::Succeeded,
                          BtBranchAction::ProcessPendingInitialize);
        return Result<void>::Success();
    }

    StopTree(BtStopMode::Safe);
    if (waitingForLatentAborts_) {
        return Result<void>::Success();
    }

    RemoveAllInstances();

    // 실행 노드는 묶음이 가진다 — 기록을 비운 뒤에 바꾼다.
    templates_ = treeStartInfo_.templates;
    loopExecution_ = treeStartInfo_.mode == BtExecutionMode::Looped;
    isRunning_ = true;
    ++stepRun_;
    UpdateStepWriter();
    if (stepWriter_) {
        stepWriter_->StartRun();
    }

    auto pushed = TryPushInstance(templates_, 0, nullptr);
    treeStartInfo_.pendingInitialize = false;
    if (!pushed) {
        StopTree(BtStopMode::Forced);
        return pushed;
    }

    // 뿌리 service가 탐색 시작에서 트리를 멈췄으면 여기서 한다.
    RunPendingBranchActions();
    return Result<void>::Success();
}

void BehaviorTreeComponent::StopTree(BtStopMode mode) noexcept {
    const bool forced = mode == BtStopMode::Forced;
    if (IsSuspended(BtBranchAction::StopTree)) {
        QueueBranchAction(nullptr, BtNodeResult::Succeeded,
                          forced ? BtBranchAction::StopTreeForced : BtBranchAction::StopTreeSafe);
        return;
    }

    SuspendScope suspend(*this, BtBranchAction::All);
    if (!requestedStop_) {
        requestedStop_ = true;

        for (usize index = instanceStack_.Size(); index > 0; --index) {
            BtInstance& instance = instanceStack_[index - 1];

            // 활성 보조 노드에 알린다.
            instance.iteratingAuxNodes = true;
            for (const BtRuntimeAuxiliary* node : instance.activeAuxNodes) {
                node->WrappedOnCeaseRelevant(*this, instance.NodeMemory(*node));
            }

            instance.iteratingAuxNodes = false;
            instance.ResetActiveAuxNodes();

            // 활성 병렬 task를 중단한다(OnTaskFinished가 항목을 지울 수 있다 — 5.5절).
            instance.ForEachParallelTask([&](const BtParallelTask& item, usize itemIndex) noexcept {
                if (item.status != BtTaskStatus::Active) {
                    return;
                }

                const BtRuntimeTask& task = *item.taskNode;
                UnregisterMessageObserversFrom(task);
                const BtNodeResult result = task.AbortTask(*this, instance.NodeMemory(task));
                if (result == BtNodeResult::InProgress) {
                    const bool stillValid = itemIndex < instance.parallelTasks.Size() &&
                                            instance.parallelTasks[itemIndex].taskNode == &task;
                    if (stillValid) {
                        instance.MarkParallelTaskAsAbortingAt(itemIndex);
                        waitingForLatentAborts_ = true;
                    } else {
                        Log::Warning(LogBehaviorTree,
                                     "Behavior tree ({Asset}) parallel task ({Node}) was "
                                     "unregistered before completing its abort",
                                     CurrentAssetName(), task.NodeName());
                    }
                }

                OnTaskFinished(task, result);
            });

            // 활성 task를 중단한다.
            if (instance.activeNodeType == BtActiveNode::ActiveTask) {
                const BtRuntimeTask& task = *static_cast<const BtRuntimeTask*>(instance.activeNode);
                UnregisterMessageObserversFrom(task);
                instance.activeNodeType = BtActiveNode::AbortingTask;

                const BtNodeResult result = task.AbortTask(*this, instance.NodeMemory(task));

                // FinishLatentAbort가 아직 알리지 않았으면 알린다.
                if (instanceStack_[index - 1].activeNodeType == BtActiveNode::AbortingTask) {
                    OnTaskFinished(task, result);
                }
            }
        }
    }

    if (waitingForLatentAborts_) {
        if (!forced) {
            return;
        }

        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Asset}) stop was forced while tasks were aborting",
                     CurrentAssetName());
    }

    // 모든 노드가 비활성 알림을 받게 한다.
    if (!instanceStack_.IsEmpty()) {
        int32 deactivatedChild = -1;
        BtNodeResult aborted = BtNodeResult::Aborted;
        (void)DeactivateUpTo(*instanceStack_[0].rootNode, 0, aborted, deactivatedChild);
    }

    for (BtInstance& instance : instanceStack_) {
        CleanupInstance(instance, BtMemoryClear::Destroy);
    }

    instanceStack_.Clear();
    ClearTaskMessageObservers();
    EndAllGameplayTasks();
    searchState_.Reset();
    executionRequest_ = ExecutionRequest();
    pendingExecution_ = PendingExecution();
    activeInstanceIndex_ = 0;

    // 새 실행 요청을 받게 한다.
    requestedFlowUpdate_ = false;
    requestedStop_ = false;
    isRunning_ = false;
    waitingForLatentAborts_ = false;

    ScheduleNextTick(BtDisableTick);
}

void BehaviorTreeComponent::RestartTree(BtRestartMode mode) noexcept {
    if (!isRunning_) {
        if (treeStartInfo_.IsSet()) {
            treeStartInfo_.pendingInitialize = true;
            (void)ProcessPendingInitialize();
        } else {
            Log::Warning(LogBehaviorTree, "Behavior tree can't restart: no tree to start");
        }

        return;
    }

    if (requestedStop_) {
        treeStartInfo_.pendingInitialize = true;
        return;
    }

    if (instanceStack_.IsEmpty()) {
        return;
    }

    switch (mode) {
    case BtRestartMode::ForceReevaluateRootNode: {
        const BtRuntimeComposite& root = *instanceStack_[0].rootNode;
        RequestExecution(root, 0, root, -1, BtNodeResult::Aborted);
        break;
    }
    case BtRestartMode::CompleteRestart:
        treeStartInfo_.templates = templates_;
        treeStartInfo_.mode = loopExecution_ ? BtExecutionMode::Looped : BtExecutionMode::SingleRun;
        treeStartInfo_.pendingInitialize = true;
        (void)ProcessPendingInitialize();
        StopTree(BtStopMode::Safe);
        break;
    }
}

void BehaviorTreeComponent::RestartLogic() noexcept {
    RestartTree();
}

void BehaviorTreeComponent::StopLogic(StringView reason) noexcept {
    (void)reason;
    StopTree(BtStopMode::Safe);
}

void BehaviorTreeComponent::Cleanup() noexcept {
    if (IsSuspended(BtBranchAction::Cleanup)) {
        QueueBranchAction(nullptr, BtNodeResult::Succeeded, BtBranchAction::Cleanup);
        return;
    }

    StopTree(BtStopMode::Forced);
    RemoveAllInstances();
    knownInstances_.Clear();
    instanceStack_.Clear();
}

bool BehaviorTreeComponent::IsRunning() const noexcept {
    return !isPaused_ && TreeHasBeenStarted();
}

bool BehaviorTreeComponent::IsPaused() const noexcept {
    return isPaused_;
}

void BehaviorTreeComponent::OnTreeFinished() noexcept {
    BeginStep(false);
    if (stepWriter_) {
        stepWriter_->Publish(*this);
    }

    activeInstanceIndex_ = 0;

    if (!loopExecution_ || instanceStack_.IsEmpty()) {
        StopTree(BtStopMode::Safe);
        return;
    }

    // 뿌리 활성으로 되돌린다(뿌리 service는 대기열 적용이 지킨다).
    BtInstance& top = instanceStack_[0];
    top.activeNode = nullptr;
    top.activeNodeType = BtActiveNode::Composite;
    UnregisterAuxNodesUpTo(BtNodeIndex{0, 0});

    // 결과는 쓰이지 않지만 Aborted(높은 우선순위로 바꿈)는 아니어야 한다(UE).
    RequestExecution(*top.rootNode, 0, *top.rootNode, 0, BtNodeResult::InProgress);
}

// --- instance(4.4절·4.7절) ---

bool BehaviorTreeComponent::CanRunInWorld(const BehaviorTreeTemplate& tree) const noexcept {
    if (!HasWorld() || IsAiSystemEnabled(GetWorld())) {
        return true;
    }

    Log::Info(LogBehaviorTree,
              "Behavior tree ({Asset}) is not run: the AI system is disabled in World Settings",
              tree.AssetName());
    return false;
}

bool BehaviorTreeComponent::IsBlackboardCompatible(const BehaviorTreeTemplate& tree) noexcept {
    if (!tree.Blackboard() || blackboard_.IsNull() || !HasWorld()) {
        return true;
    }

    const BlackboardLayout& treeLayout = *tree.Blackboard();
    auto compatible = GetWorld().With<BlackboardComponent>(
        blackboard_, [&](BlackboardComponent& blackboard) noexcept {
            if (blackboard.IsCompatibleWith(treeLayout)) {
                return true;
            }

            Log::Error(LogBehaviorTree,
                       "Behavior tree ({Asset}) uses blackboard ({Tree}) that isn't compatible "
                       "with ({Component})",
                       tree.AssetName(), treeLayout.AssetName(),
                       blackboard.Layout() ? blackboard.Layout()->AssetName()
                                           : StringView("no blackboard"));
            return false;
        });
    if (!compatible) {
        // 캐시한 blackboard가 없어졌다(UE 약한 참조 — 검사를 건너뛴다).
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Asset}) can't read its blackboard component: {Error}",
                     tree.AssetName(), ErrorCodeName(compatible.Error()));
        blackboard_ = ObjectHandle();
        return true;
    }

    return compatible.Value();
}

Result<void>
BehaviorTreeComponent::ReserveInstanceCapacity(const BehaviorTreeTemplate& tree) noexcept {
    // 대기열은 노드마다 한 항목이다(AddUniqueUpdate) — stack 트리 보조 노드 수와 병렬 칸 수의
    // 합이 상한이다(5.5절).
    usize auxiliaries = BehaviorTreeAuxiliaryCount(tree) + BehaviorTreeParallelSlotCount(tree);
    for (const BtInstance& instance : instanceStack_) {
        auxiliaries += BehaviorTreeAuxiliaryCount(*instance.tree) +
                       BehaviorTreeParallelSlotCount(*instance.tree);
    }

    const usize instances = instanceStack_.Size() + 1;
    if (auto reserved = instanceStack_.TryEnsureCapacity(instances); !reserved) {
        return reserved;
    }

    if (auto reserved = knownInstances_.TryEnsureCapacity(knownInstances_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = searchState_.pendingUpdates.TryEnsureCapacity(auxiliaries); !reserved) {
        return reserved;
    }

    if (auto reserved = spareUpdates_.TryEnsureCapacity(auxiliaries); !reserved) {
        return reserved;
    }

    return searchState_.pendingNotifies.TryEnsureCapacity(instances);
}

Result<uint16> BehaviorTreeComponent::UpdateInstanceId(
    const SharedPtr<const BehaviorTreeTemplateSet>& templates, const BehaviorTreeTemplate& tree,
    const BtRuntimeNode* originNode, int32 originInstance) noexcept {
    BtInstanceId id(*allocator_);
    id.tree = &tree;
    id.templates = templates;

    // 출발 노드부터 뿌리까지의 경로다.
    if (auto reserved = id.path.TryReserve(static_cast<usize>(originInstance) + 1); !reserved) {
        return Result<uint16>::Failure(reserved.Error());
    }

    (void)id.path.TryPushBack(originNode != nullptr ? originNode->ExecutionIndex()
                                                    : InvalidBtExecutionIndex);
    for (int32 index = originInstance - 1; index >= 0; --index) {
        const BtRuntimeNode* active = instanceStack_[static_cast<usize>(index)].activeNode;
        (void)id.path.TryPushBack(active != nullptr ? active->ExecutionIndex()
                                                    : InvalidBtExecutionIndex);
    }

    for (usize index = 0; index < knownInstances_.Size(); ++index) {
        const BtInstanceId& known = knownInstances_[index];
        if (known.tree != id.tree || known.path.Size() != id.path.Size()) {
            continue;
        }

        bool same = true;
        for (usize step = 0; step < id.path.Size(); ++step) {
            if (known.path[step] != id.path[step]) {
                same = false;
                break;
            }
        }

        if (same) {
            return Result<uint16>::Success(static_cast<uint16>(index));
        }
    }

    if (knownInstances_.Size() >= MaxKnownInstances) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) can't run subtree ({Subtree}): known instance limit "
                   "({Limit}) reached",
                   CurrentAssetName(), tree.AssetName(), MaxKnownInstances);
        return Result<uint16>::Failure(ErrorCode::CapacityExceeded);
    }

    // 용량은 ReserveInstanceCapacity가 잡았다.
    if (auto pushed = knownInstances_.TryPushBack(Move(id)); !pushed) {
        return Result<uint16>::Failure(pushed.Error());
    }

    return Result<uint16>::Success(static_cast<uint16>(knownInstances_.Size() - 1));
}

bool BehaviorTreeComponent::PushInstance(SharedPtr<const BehaviorTreeTemplateSet> templates,
                                         BtTemplateIndex index,
                                         const BtRuntimeTask* deactivationNotify) noexcept {
    return static_cast<bool>(TryPushInstance(templates, index, deactivationNotify));
}

const SharedPtr<const BehaviorTreeTemplateSet>&
BehaviorTreeComponent::InstanceTemplates(int32 instanceIndex) const noexcept {
    if (instanceIndex < 0 || static_cast<usize>(instanceIndex) >= instanceStack_.Size()) {
        return noTemplates_;
    }

    return knownInstances_[instanceStack_[static_cast<usize>(instanceIndex)].instanceIdIndex]
        .templates;
}

Result<void>
BehaviorTreeComponent::TryPushInstance(const SharedPtr<const BehaviorTreeTemplateSet>& templates,
                                       BtTemplateIndex index,
                                       const BtRuntimeTask* deactivationNotify) noexcept {
    const BehaviorTreeTemplate* subtree = templates ? templates->Template(index) : nullptr;
    if (subtree == nullptr) {
        Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) can't push subtree: {Reason}",
                   CurrentAssetName(),
                   templates ? StringView("template index out of range")
                             : StringView("no template set"));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BehaviorTreeTemplate& tree = *subtree;
    if (!CanRunInWorld(tree)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!IsBlackboardCompatible(tree)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // UE LoadTree false — 뿌리 없는 하위 트리(3.7절 5).
    if (!tree.IsRunnable()) {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Asset}) can't run subtree ({Subtree}): the tree has no root "
                     "node",
                     CurrentAssetName(), tree.AssetName());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 부모가 허락하는지 본다(UE CanPushSubtree — 병렬 main 가지, 5.6절).
    const BtRuntimeNode* activeNode = ActiveNode();
    const BtRuntimeComposite* activeParent =
        activeNode != nullptr ? activeNode->ParentNode() : nullptr;
    if (activeParent != nullptr) {
        uint8* parentMemory =
            NodeMemory(*activeParent, static_cast<int32>(instanceStack_.Size()) - 1);
        if (!activeParent->CanPushSubtree(*this, parentMemory,
                                          activeParent->GetChildIndex(*activeNode))) {
            Log::Warning(LogBehaviorTree,
                         "Behavior tree ({Asset}) can't run subtree ({Subtree}): parent of active "
                         "node does not allow it ({Node})",
                         CurrentAssetName(), tree.AssetName(), activeParent->NodeName());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (instanceStack_.Size() >= MaxInstanceStackSize) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) can't run subtree ({Subtree}): instance stack limit "
                   "({Limit}) reached",
                   CurrentAssetName(), tree.AssetName(), MaxInstanceStackSize);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto failed = [&](ErrorCode error) noexcept {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) can't allocate instance memory: {Error}",
                   tree.AssetName(), ErrorCodeName(error));
        return Result<void>::Failure(error);
    };

    if (auto reserved = ReserveInstanceCapacity(tree); !reserved) {
        return failed(reserved.Error());
    }

    auto idIndex =
        UpdateInstanceId(templates, tree, activeNode, static_cast<int32>(instanceStack_.Size()));
    if (!idIndex) {
        // 상한 초과는 UpdateInstanceId가 로그했다.
        return idIndex.Error() == ErrorCode::CapacityExceeded
                   ? Result<void>::Failure(idIndex.Error())
                   : failed(idIndex.Error());
    }

    BtInstanceId& info = knownInstances_[idIndex.Value()];
    const bool firstTime = info.persistentMemory.Size() != tree.InstanceMemorySize();
    if (firstTime) {
        auto persistent = BtMemoryBlock::TryMake(*allocator_, tree.InstanceMemorySize(),
                                                 tree.InstanceMemoryAlignment());
        if (!persistent) {
            return failed(persistent.Error());
        }

        info.persistentMemory = Move(persistent.Value());
    }

    BtInstance instance(*allocator_);
    instance.tree = &tree;
    instance.rootNode = tree.Root();
    instance.instanceIdIndex = idIndex.Value();
    if (auto reserved = instance.activeAuxNodes.TryReserve(BehaviorTreeAuxiliaryCount(tree));
        !reserved) {
        return failed(reserved.Error());
    }

    if (auto reserved = instance.parallelTasks.TryReserve(BehaviorTreeParallelSlotCount(tree) *
                                                          BehaviorTreeParallelEntriesPerSlot);
        !reserved) {
        return failed(reserved.Error());
    }

    auto memory = BtMemoryBlock::TryMake(*allocator_, tree.InstanceMemorySize(),
                                         tree.InstanceMemoryAlignment());
    if (!memory) {
        return failed(memory.Error());
    }

    instance.instanceMemory = Move(memory.Value());
    instance.instanceMemory.CopyFrom(info.persistentMemory);

    // 용량은 위에서 잡았다 — 여기부터는 실패하지 않는다.
    (void)instanceStack_.TryPushBack(Move(instance));
    BtInstance& pushed = instanceStack_[instanceStack_.Size() - 1];
    pushed.deactivationNotify = deactivationNotify;
    InitializeNodes(*pushed.rootNode, pushed.instanceMemory.Data(),
                    firstTime ? BtMemoryInit::Initialize : BtMemoryInit::RestoreSubtree);

    activeInstanceIndex_ = static_cast<uint16>(instanceStack_.Size() - 1);

    // 뿌리 service를 바로 켠다(반복 실행에서도 빼지 않는다).
    BtSearchData search = SearchView();
    for (BtExecutionIndex index : pushed.rootNode->Services()) {
        const BtRuntimeService& service = BehaviorTreeServiceAt(tree, index);
        {
            SearchCallbackScope callback(*this);
            service.NotifyParentActivation(search);
        }

        BtInstance& active = instanceStack_[activeInstanceIndex_];
        active.AddToActiveAuxNodes(service);
        service.WrappedOnBecomeRelevant(*this, active.NodeMemory(service));
    }

    const BtRuntimeComposite& root = *instanceStack_[activeInstanceIndex_].rootNode;
    if (IsSuspended(BtBranchAction::SubTreeEvaluate)) {
        QueueBranchAction(&root, BtNodeResult::InProgress, BtBranchAction::SubTreeEvaluate);
        return Result<void>::Success();
    }

    RequestExecution(root, activeInstanceIndex_, root, 0, BtNodeResult::InProgress);
    return Result<void>::Success();
}

void BehaviorTreeComponent::InitializeNode(const BtRuntimeNode& node, uint8* base,
                                           BtMemoryInit reason) noexcept {
    uint8* memory = base + node.MemoryOffset();
    if (node.Kind() == BtRuntimeNodeKind::Composite) {
        (void)BtNodeMemory<BtCompositeMemory>::Initialize(node.SpecialMemoryFrom(memory), reason);
    } else if (node.SpecialMemorySize() != 0) {
        (void)BtNodeMemory<BtTickIntervalMemory>::Initialize(node.SpecialMemoryFrom(memory),
                                                             reason);
    }

    node.InitializeMemory(*this, memory, reason);
}

void BehaviorTreeComponent::InitializeNodes(const BtRuntimeComposite& node, uint8* base,
                                            BtMemoryInit reason) noexcept {
    const BehaviorTreeTemplate& tree = node.OwnerTemplate();
    for (BtExecutionIndex service : node.Services()) {
        InitializeNode(*tree.Node(service), base, reason);
    }

    InitializeNode(node, base, reason);

    for (usize childIndex = 0; childIndex < node.ChildCount(); ++childIndex) {
        for (BtExecutionIndex decorator : node.ChildDecorators(childIndex)) {
            InitializeNode(*tree.Node(decorator), base, reason);
        }

        const BtRuntimeNode& child = *node.ChildNode(static_cast<int32>(childIndex));
        if (child.Kind() == BtRuntimeNodeKind::Composite) {
            InitializeNodes(static_cast<const BtRuntimeComposite&>(child), base, reason);
        } else {
            const BtRuntimeTask& task = static_cast<const BtRuntimeTask&>(child);
            for (BtExecutionIndex service : task.Services()) {
                InitializeNode(*tree.Node(service), base, reason);
            }

            InitializeNode(task, base, reason);
        }
    }
}

void BehaviorTreeComponent::CleanupNodes(const BtRuntimeComposite& node, uint8* base,
                                         BtMemoryClear reason) noexcept {
    const BehaviorTreeTemplate& tree = node.OwnerTemplate();
    for (BtExecutionIndex service : node.Services()) {
        const BtRuntimeNode& serviceNode = *tree.Node(service);
        serviceNode.CleanupMemory(*this, base + serviceNode.MemoryOffset(), reason);
    }

    node.CleanupMemory(*this, base + node.MemoryOffset(), reason);

    for (usize childIndex = 0; childIndex < node.ChildCount(); ++childIndex) {
        for (BtExecutionIndex decorator : node.ChildDecorators(childIndex)) {
            const BtRuntimeNode& decoratorNode = *tree.Node(decorator);
            decoratorNode.CleanupMemory(*this, base + decoratorNode.MemoryOffset(), reason);
        }

        const BtRuntimeNode& child = *node.ChildNode(static_cast<int32>(childIndex));
        if (child.Kind() == BtRuntimeNodeKind::Composite) {
            CleanupNodes(static_cast<const BtRuntimeComposite&>(child), base, reason);
        } else {
            const BtRuntimeTask& task = static_cast<const BtRuntimeTask&>(child);
            for (BtExecutionIndex service : task.Services()) {
                const BtRuntimeNode& serviceNode = *tree.Node(service);
                serviceNode.CleanupMemory(*this, base + serviceNode.MemoryOffset(), reason);
            }

            task.CleanupMemory(*this, base + task.MemoryOffset(), reason);
        }
    }
}

void BehaviorTreeComponent::CleanupInstance(BtInstance& instance, BtMemoryClear reason) noexcept {
    ROCKS_ASSERT(instance.instanceIdIndex < knownInstances_.Size());
    BtInstanceId& info = knownInstances_[instance.instanceIdIndex];
    CleanupNodes(*instance.rootNode, instance.instanceMemory.Data(), reason);

    // 없애면 다음에 처음부터 초기화하므로 보관 사본도 놓는다(UE).
    if (reason == BtMemoryClear::Destroy) {
        info.persistentMemory.Release();
    } else {
        info.persistentMemory.CopyFrom(instance.instanceMemory);
    }
}

void BehaviorTreeComponent::RemoveAllInstances() noexcept {
    ROCKS_ASSERT(suspendedBranchActions_ == BtBranchAction::None);

    if (!instanceStack_.IsEmpty()) {
        StopTree(BtStopMode::Forced);
    }

    if (!instanceStack_.IsEmpty()) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) stop could not clean up the instance stack",
                   CurrentAssetName());
        instanceStack_.Clear();
    }

    // 보관한 하위 트리 memory도 정리한다(StopTree는 stack의 instance만 정리했다).
    for (BtInstanceId& info : knownInstances_) {
        if (info.persistentMemory.Size() != 0 && info.tree != nullptr) {
            CleanupNodes(*info.tree->Root(), info.persistentMemory.Data(), BtMemoryClear::Destroy);
            info.persistentMemory.Release();
        }
    }

    knownInstances_.Clear();

    // 동적 하위 트리 할당은 instance 기록마다다 — 기록과 함께 기본값으로 돌아간다(6.3절).
    dynamicSubtrees_.Clear();
    EndAllGameplayTasks();
}

void BehaviorTreeComponent::CopyInstanceMemoryToPersistent() noexcept {
    for (const BtInstance& instance : instanceStack_) {
        knownInstances_[instance.instanceIdIndex].persistentMemory.CopyFrom(
            instance.instanceMemory);
    }
}

void BehaviorTreeComponent::CopyInstanceMemoryFromPersistent() noexcept {
    for (BtInstance& instance : instanceStack_) {
        instance.instanceMemory.CopyFrom(
            knownInstances_[instance.instanceIdIndex].persistentMemory);
    }
}

// --- task(4.6절) ---

void BehaviorTreeComponent::OnTaskFinished(const BtRuntimeTask& task,
                                           BtNodeResult result) noexcept {
    if (instanceStack_.IsEmpty()) {
        return;
    }

    const int32 taskInstance = FindInstanceContainingNode(task);
    if (taskInstance < 0) {
        return;
    }

    BtInstance& instance = instanceStack_[static_cast<usize>(taskInstance)];
    if (const BtRuntimeComposite* parent = task.ParentNode(); parent != nullptr) {
        parent->ConditionalNotifyChildExecution(*this, instance.NodeMemory(*parent), task, result);
    }

    if (result != BtNodeResult::InProgress) {
        if (stepWriter_) {
            stepWriter_->AddResult(task, static_cast<usize>(taskInstance), result);
        }

        UnregisterMessageObserversFrom(task);
        task.WrappedOnTaskFinished(
            *this, instanceStack_[static_cast<usize>(taskInstance)].NodeMemory(task), result);

        // 활성 task가 끝나면 실행을 잇는다.
        if (activeInstanceIndex_ < instanceStack_.Size() &&
            instanceStack_[activeInstanceIndex_].activeNode == &task) {
            BtInstance& active = instanceStack_[activeInstanceIndex_];
            const bool wasAborting = active.activeNodeType == BtActiveNode::AbortingTask;
            active.activeNodeType = BtActiveNode::InactiveTask;

            if (!wasAborting) {
                RequestExecution(result);
            } else if (pendingExecution_.IsSet()) {
                // 중단이 끝났으니 대기 실행을 처리한다.
                ScheduleExecutionUpdate();
            }
        } else if (result == BtNodeResult::Aborted &&
                   static_cast<usize>(taskInstance) < instanceStack_.Size() &&
                   instanceStack_[static_cast<usize>(taskInstance)].activeNode == &task) {
            // AbortCurrentTask에서 돌아올 때 활성 instance가 이미 바뀌었을 수 있다(UE).
            instanceStack_[static_cast<usize>(taskInstance)].activeNodeType =
                BtActiveNode::InactiveTask;
        }
    }

    TrackNewLatentAborts();

    if (treeStartInfo_.HasPendingInitialize()) {
        (void)ProcessPendingInitialize();
    }
}

void BehaviorTreeComponent::ExecuteTask(const BtRuntimeTask& task) noexcept {
    if (activeInstanceIndex_ >= instanceStack_.Size()) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) has no active instance for task ({Node})",
                   CurrentAssetName(), task.NodeName());
        ResumeBranchActions();
        return;
    }

    const BehaviorTreeTemplate& tree = task.OwnerTemplate();

    // task service는 탐색 대기열 밖에서 켠다(비활성은 DeactivateUpTo가 한다 — UE).
    for (BtExecutionIndex index : task.Services()) {
        const BtRuntimeService& service = BehaviorTreeServiceAt(tree, index);
        BtInstance& active = instanceStack_[activeInstanceIndex_];
        active.AddToActiveAuxNodes(service);
        service.WrappedOnBecomeRelevant(*this, active.NodeMemory(service));
    }

    // 이번 frame의 service Tick은 지났으므로 새 service를 Tick한다(다음 필요 시간은 버린다).
    for (BtExecutionIndex index : task.Services()) {
        const BtRuntimeService& service = BehaviorTreeServiceAt(tree, index);
        float ignored = 0.0f;
        (void)service.WrappedTickNode(*this,
                                      instanceStack_[activeInstanceIndex_].NodeMemory(service),
                                      currentFrameDeltaTime_, ignored);
    }

    BtInstance& active = instanceStack_[activeInstanceIndex_];
    active.activeNode = &task;
    active.activeNodeType = BtActiveNode::ActiveTask;

    const usize taskInstance = activeInstanceIndex_;
    BeginStep(true);
    const BtNodeResult result = task.WrappedExecuteTask(*this, active.NodeMemory(task));
    if (stepWriter_) {
        if (ActiveNode() == &task) {
            stepWriter_->UpdateValues(*this, task, taskInstance);
        }

        stepWriter_->Publish(*this);
    }

    // FinishLatentTask가 아직 알리지 않았으면 알린다.
    if (ActiveNode() == &task) {
        OnTaskFinished(task, result);
    }

    // 활성 task를 둔 뒤에 branch action을 잇는다(UE).
    ResumeBranchActions();
}

void BehaviorTreeComponent::AbortCurrentTask() noexcept {
    const usize currentIndex = instanceStack_.Size() - 1;
    BtInstance& current = instanceStack_[currentIndex];
    current.activeNodeType = BtActiveNode::AbortingTask;

    const BtRuntimeTask& task = *static_cast<const BtRuntimeTask*>(current.activeNode);
    UnregisterMessageObserversFrom(task);

    // 중단 중 task memory는 되돌림에서 지킨다(UE).
    searchState_.preserveActiveNodeMemoryOnRollback = true;

    const BtNodeResult result = task.AbortTask(*this, current.NodeMemory(task));

    // FinishLatentAbort가 아직 알리지 않았으면 알린다.
    if (currentIndex == instanceStack_.Size() - 1 &&
        instanceStack_[currentIndex].activeNodeType == BtActiveNode::AbortingTask) {
        OnTaskFinished(task, result);
    }
}

bool BehaviorTreeComponent::TrackPendingLatentAborts() noexcept {
    if (!waitingForLatentAborts_) {
        return false;
    }

    waitingForLatentAborts_ = HasActiveLatentAborts();
    return !waitingForLatentAborts_;
}

void BehaviorTreeComponent::TrackNewLatentAborts() noexcept {
    if (!waitingForLatentAborts_) {
        waitingForLatentAborts_ = HasActiveLatentAborts();
    }
}

bool BehaviorTreeComponent::HasActiveLatentAborts() const noexcept {
    if (!instanceStack_.IsEmpty() &&
        instanceStack_[instanceStack_.Size() - 1].activeNodeType == BtActiveNode::AbortingTask) {
        return true;
    }

    // 중단 중인 병렬 task도 기다린다(5.5절).
    for (const BtInstance& instance : instanceStack_) {
        for (const BtParallelTask& item : instance.parallelTasks) {
            if (item.status == BtTaskStatus::Aborting) {
                return true;
            }
        }
    }

    return false;
}

// --- 병렬 task(5.5절) ---

void BehaviorTreeComponent::RegisterParallelTask(const BtRuntimeTask& task) noexcept {
    if (activeInstanceIndex_ >= instanceStack_.Size()) {
        return;
    }

    BtInstance& instance = instanceStack_[activeInstanceIndex_];
    if (!instance.AddToParallelTasks(task, BtTaskStatus::Active)) {
        Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) parallel task list is full ({Node})",
                   CurrentAssetName(), task.NodeName());
        return;
    }

    // 배경 트리를 시작할 수 있게 비활성 task로 둔다.
    if (instance.activeNode == &task) {
        instance.activeNodeType = BtActiveNode::InactiveTask;
    }
}

void BehaviorTreeComponent::UnregisterParallelTask(const BtRuntimeTask& task,
                                                   uint16 instanceIndex) noexcept {
    if (instanceIndex >= instanceStack_.Size()) {
        return;
    }

    BtInstance& instance = instanceStack_[instanceIndex];
    for (usize index = instance.parallelTasks.Size(); index > 0; --index) {
        if (instance.parallelTasks[index - 1].taskNode == &task) {
            instance.RemoveParallelTaskAt(index - 1);
            return;
        }
    }
}

// --- 메시지(4.10절) ---

void BehaviorTreeComponent::HandleMessage(const AiMessage& message) noexcept {
    BrainComponent::HandleMessage(message);
    ScheduleNextTick(0.0f);
}

Result<void> BehaviorTreeComponent::RegisterMessageObserver(const BtRuntimeTask& task, Name message,
                                                            AiRequestId requestId) noexcept {
    if (instanceStack_.IsEmpty()) {
        Log::Error(
            LogBehaviorTree,
            "Behavior tree task ({Node}) can't wait for a message outside the instance stack",
            task.NodeName());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = taskMessageObservers_.TryEnsureCapacity(taskMessageObservers_.Size() + 1);
        !reserved) {
        return reserved;
    }

    const BtRuntimeTask* observed = &task;
    auto observer = AiMessageObserver::CreateLambda(
        [observed](BrainComponent& brain, const AiMessage& received) noexcept {
            static_cast<BehaviorTreeComponent&>(brain).ReceivedTaskMessage(*observed, received);
        });
    auto handle = BrainComponent::RegisterMessageObserver(message, requestId, Move(observer));
    if (!handle) {
        return Result<void>::Failure(handle.Error());
    }

    TaskMessageObserver entry;
    entry.task = BtNodeIndex{static_cast<uint16>(instanceStack_.Size() - 1), task.ExecutionIndex()};
    entry.handle = handle.Value();
    (void)taskMessageObservers_.TryPushBack(entry);
    return Result<void>::Success();
}

void BehaviorTreeComponent::UnregisterMessageObserversFrom(const BtNodeIndex& taskIndex) noexcept {
    for (usize index = taskMessageObservers_.Size(); index > 0; --index) {
        if (taskMessageObservers_[index - 1].task == taskIndex) {
            UnregisterMessageObserver(taskMessageObservers_[index - 1].handle);
            (void)taskMessageObservers_.TryRemoveAt(index - 1, 1);
        }
    }
}

void BehaviorTreeComponent::UnregisterMessageObserversFrom(const BtRuntimeTask& task) noexcept {
    if (instanceStack_.IsEmpty()) {
        return;
    }

    // 없는 instance는 무효 번호다(UE와 같이 맞는 관찰자가 없다).
    const int32 instance = FindInstanceContainingNode(task);
    UnregisterMessageObserversFrom(
        BtNodeIndex{static_cast<uint16>(instance), task.ExecutionIndex()});
}

void BehaviorTreeComponent::ClearTaskMessageObservers() noexcept {
    for (const TaskMessageObserver& entry : taskMessageObservers_) {
        UnregisterMessageObserver(entry.handle);
    }

    taskMessageObservers_.Clear();
}

void BehaviorTreeComponent::ReceivedTaskMessage(const BtRuntimeTask& task,
                                                const AiMessage& message) noexcept {
    const int32 instance = FindInstanceContainingNode(task);
    if (instance < 0) {
        Log::Warning(
            LogBehaviorTree,
            "Behavior tree ({Asset}) task ({Node}) got a message outside the instance stack",
            CurrentAssetName(), task.NodeName());
        return;
    }

    task.OnMessage(*this, NodeMemory(task, instance), message.messageName, message.requestId,
                   message.status == AiMessageStatus::Success);
}

// --- Tick(4.8절) ---

void BehaviorTreeComponent::OnTick(const TickContext& context) noexcept {
    float deltaSeconds = static_cast<float>(context.deltaSeconds);
    // Rocks World에는 frame delta 조회가 없어 이번 Tick delta를 쓴다(UE GetDeltaSeconds).
    currentFrameDeltaTime_ = deltaSeconds;

    // 요청한 시간이 아직이면 모아 두고 다시 잡는다.
    nextTickDeltaTime_ -= deltaSeconds;
    if (nextTickDeltaTime_ > 0.0f) {
        accumulatedTickDeltaTime_ += deltaSeconds;
        ScheduleNextTick(nextTickDeltaTime_);
        return;
    }

    accumulatedTickDeltaTime_ += deltaSeconds;
    deltaSeconds = accumulatedTickDeltaTime_;
    tickedOnce_ = true;
    UpdateStepWriter();

    (void)ProcessMessages();

    float nextNeeded = BtDisableTick;

    // 활성 보조 노드를 실행 순서대로 Tick한다(task 전, 요청 처리 전 — UE).
    {
        SuspendScope suspend(*this, BtBranchAction::ChangingTopologyActions);
        for (BtInstance& instance : instanceStack_) {
            instance.iteratingAuxNodes = true;
            for (const BtRuntimeAuxiliary* node : instance.activeAuxNodes) {
                (void)node->WrappedTickNode(*this, instance.NodeMemory(*node), deltaSeconds,
                                            nextNeeded);
            }

            instance.iteratingAuxNodes = false;
        }
    }

    // 기다리던 latent 중단이 끝났으면 실행을 잇는다.
    if (TrackPendingLatentAborts()) {
        if (requestedStop_) {
            StopTree(BtStopMode::Safe);
        } else {
            // 기다리는 동안 들어온 요청이 있으면 새로 탐색한다.
            if (executionRequest_.executeNode != nullptr) {
                pendingExecution_.Lock();
                executionRequest_.searchEnd = BtNodeIndex();
            }

            ScheduleExecutionUpdate();
        }
    }

    bool auxiliaryTimeDirty = false;
    if (requestedFlowUpdate_) {
        ProcessExecutionRequest();
        RunPendingBranchActions();

        // 활성 보조 노드가 바뀌었을 수 있어 다시 모은다.
        auxiliaryTimeDirty = true;
        nextNeeded = BtDisableTick;
    }

    if (!instanceStack_.IsEmpty() && isRunning_ && !isPaused_) {
        SuspendScope suspend(*this, BtBranchAction::ChangingTopologyActions);

        // 병렬 task를 instance 순서대로 Tick한다(활성 task 전, 상태와 상관없이 — UE, 5.5절).
        for (usize index = 0; index < instanceStack_.Size(); ++index) {
            BtInstance& instance = instanceStack_[index];
            instance.ForEachParallelTask([&](const BtParallelTask& item, usize) noexcept {
                const BtRuntimeTask& task = *item.taskNode;
                (void)task.WrappedTickTask(*this, instance.NodeMemory(task), deltaSeconds,
                                           nextNeeded);
            });
        }

        // 활성 task(실행·중단 중)를 Tick한다.
        if (activeInstanceIndex_ < instanceStack_.Size()) {
            BtInstance& active = instanceStack_[activeInstanceIndex_];
            if (active.activeNodeType == BtActiveNode::ActiveTask ||
                active.activeNodeType == BtActiveNode::AbortingTask) {
                const BtRuntimeTask& task = *static_cast<const BtRuntimeTask*>(active.activeNode);
                (void)task.WrappedTickTask(*this, active.NodeMemory(task), deltaSeconds,
                                           nextNeeded);
            }
        }

        // 버린 하위 트리의 중단 중 task도 Tick한다(AI2d).
        if (static_cast<usize>(activeInstanceIndex_) + 1 < instanceStack_.Size()) {
            BtInstance& last = instanceStack_[instanceStack_.Size() - 1];
            if (last.activeNodeType == BtActiveNode::AbortingTask) {
                const BtRuntimeTask& task = *static_cast<const BtRuntimeTask*>(last.activeNode);
                (void)task.WrappedTickTask(*this, last.NodeMemory(task), deltaSeconds, nextNeeded);
            }
        }
    }

    if (auxiliaryTimeDirty) {
        for (usize index = 0; index < instanceStack_.Size() && nextNeeded > 0.0f; ++index) {
            BtInstance& instance = instanceStack_[index];
            for (const BtRuntimeAuxiliary* node : instance.activeAuxNodes) {
                const float needed = node->NextNeededDeltaTime(instance.NodeMemory(*node));
                if (needed < nextNeeded) {
                    nextNeeded = needed;
                }
            }
        }
    }

    ScheduleNextTick(nextNeeded);
    accumulatedTickDeltaTime_ = 0.0f;
}

void BehaviorTreeComponent::ScheduleNextTick(float nextNeededDeltaTime) noexcept {
    nextTickDeltaTime_ = nextNeededDeltaTime;
    if (requestedFlowUpdate_) {
        nextTickDeltaTime_ = 0.0f;
    }

    if (nextTickDeltaTime_ == BtDisableTick) {
        if (IsTickEnabled()) {
            (void)SetTickEnabled(false);
        }

        return;
    }

    if (!IsTickEnabled()) {
        (void)SetTickEnabled(true);
        // 새로 켜면 처음 Tick처럼 다룬다(UE SetComponentTickEnabled override).
        tickedOnce_ = false;
        nextTickDeltaTime_ = 0.0f;
    }

    // 처음 Tick 전 0은 아주 작은 간격으로 둔다(UE FORCE_TICK_INTERVAL_DT).
    const float interval = !tickedOnce_ && nextTickDeltaTime_ < BtForceTickInterval
                               ? BtForceTickInterval
                               : nextTickDeltaTime_;
    if (!HasWorld()) {
        PrimaryTick().intervalSeconds = interval;
        return;
    }

    if (auto applied = GetWorld().SetTickInterval(Handle(), interval); !applied) {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Asset}) can't set its tick interval: {Error}",
                     CurrentAssetName(), ErrorCodeName(applied.Error()));
    }
}

void BehaviorTreeComponent::ScheduleExecutionUpdate() noexcept {
    ScheduleNextTick(0.0f);
    requestedFlowUpdate_ = true;
}

// --- branch action(4.9절) ---

void BehaviorTreeComponent::SuspendBranchActions(BtBranchAction actions) noexcept {
    // 다시 들어갈 수 없다(UE checkf).
    ROCKS_ASSERT(suspendedBranchActions_ == BtBranchAction::None);
    suspendedBranchActions_ = actions;
}

void BehaviorTreeComponent::ResumeBranchActions() noexcept {
    ROCKS_ASSERT(suspendedBranchActions_ != BtBranchAction::None);
    suspendedBranchActions_ = BtBranchAction::None;
    RunPendingBranchActions();
}

void BehaviorTreeComponent::RunPendingBranchActions() noexcept {
    if (suspendedBranchActions_ != BtBranchAction::None || searchCallbackDepth_ != 0) {
        return;
    }

    // 처리 중 새로 쌓인 것도 처리한다.
    while (!pendingBranchActions_.IsEmpty()) {
        Array<BranchActionInfo> process = Move(pendingBranchActions_);
        pendingBranchActions_ = Array<BranchActionInfo>(*allocator_);
        for (const BranchActionInfo& info : process) {
            const BtBranchAction action = info.action;
            const bool decoratorAction =
                action == BtBranchAction::DecoratorEvaluate ||
                action == BtBranchAction::DecoratorActivateIfNotExecuting ||
                action == BtBranchAction::DecoratorActivateEvenIfExecuting ||
                action == BtBranchAction::DecoratorDeactivate;
            if (decoratorAction) {
                // 대기하는 사이 활성 보조 노드에서 빠졌으면 건너뛴다(UE).
                const auto& decorator = *static_cast<const BtRuntimeDecorator*>(info.node);
                if (!IsAuxNodeActive(decorator)) {
                    continue;
                }

                if (action == BtBranchAction::DecoratorEvaluate) {
                    EvaluateBranch(decorator);
                } else if (action == BtBranchAction::DecoratorDeactivate) {
                    DeactivateBranch(decorator);
                } else {
                    ActivateBranch(decorator,
                                   action == BtBranchAction::DecoratorActivateEvenIfExecuting);
                }
            } else if (action == BtBranchAction::UnregisterAuxNodes) {
                UnregisterAuxNodesInBranch(*static_cast<const BtRuntimeComposite*>(info.node),
                                           true);
            } else if (action == BtBranchAction::StopTreeSafe ||
                       action == BtBranchAction::StopTreeForced) {
                StopTree(action == BtBranchAction::StopTreeForced ? BtStopMode::Forced
                                                                  : BtStopMode::Safe);
            } else if (action == BtBranchAction::ActiveNodeEvaluate) {
                if (ActiveNode() == info.node) {
                    EvaluateBranch(info.continueWithResult);
                }
            } else if (action == BtBranchAction::SubTreeEvaluate) {
                const BtRuntimeComposite* root = activeInstanceIndex_ < instanceStack_.Size()
                                                     ? instanceStack_[activeInstanceIndex_].rootNode
                                                     : nullptr;
                if (root != nullptr && root == info.node) {
                    RequestExecution(*root, activeInstanceIndex_, *root, 0,
                                     BtNodeResult::InProgress);
                }
            } else if (action == BtBranchAction::ProcessPendingInitialize) {
                // 멈추는 동안 task가 끝나면 시작이 한 번 더 쌓인다. 이미 시작했으면 다시 하지
                // 않는다.
                if (treeStartInfo_.HasPendingInitialize()) {
                    (void)ProcessPendingInitialize();
                }
            } else if (action == BtBranchAction::Cleanup) {
                Cleanup();
            } else if (action == BtBranchAction::UninitializeComponent) {
                // 해제의 나머지는 이미 끝났다(UE).
                RemoveAllInstances();
            }
        }
    }
}

bool BehaviorTreeComponent::IsSuspended(BtBranchAction action) const noexcept {
    BtBranchAction suspended = suspendedBranchActions_;
    if (searchCallbackDepth_ != 0) {
        suspended = suspended | BtBranchAction::ChangingTopologyActions;
    }

    return (suspended & action) != BtBranchAction::None;
}

void BehaviorTreeComponent::QueueBranchAction(const BtRuntimeNode* node, BtNodeResult result,
                                              BtBranchAction action) noexcept {
    BranchActionInfo info;
    info.node = node;
    info.continueWithResult = result;
    info.action = action;
    if (auto pushed = pendingBranchActions_.TryPushBack(info); !pushed) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) can't queue branch action {Action}: {Error}",
                   CurrentAssetName(), static_cast<uint32>(action), ErrorCodeName(pushed.Error()));
    }

    // Tick 밖의 탐색 콜백이면 다음 Tick이 처리한다.
    if (suspendedBranchActions_ == BtBranchAction::None) {
        ScheduleNextTick(0.0f);
    }
}

// --- 조회 ---

int32 BehaviorTreeComponent::FindInstanceContainingNode(const BtRuntimeNode& node) const noexcept {
    if (instanceStack_.IsEmpty()) {
        return -1;
    }

    if (activeInstanceIndex_ < instanceStack_.Size() &&
        instanceStack_[activeInstanceIndex_].activeNode == &node) {
        return activeInstanceIndex_;
    }

    const BehaviorTreeTemplate* tree = &node.OwnerTemplate();
    for (usize index = 0; index < instanceStack_.Size(); ++index) {
        if (instanceStack_[index].tree == tree) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

uint8* BehaviorTreeComponent::NodeMemory(const BtRuntimeNode& node,
                                         int32 instanceIndex) const noexcept {
    if (instanceIndex < 0 || static_cast<usize>(instanceIndex) >= instanceStack_.Size()) {
        return nullptr;
    }

    return instanceStack_[static_cast<usize>(instanceIndex)].NodeMemory(node);
}

BtTaskStatus BehaviorTreeComponent::TaskStatus(const BtRuntimeTask& task) const noexcept {
    return TaskStatus(task, FindInstanceContainingNode(task));
}

BtTaskStatus BehaviorTreeComponent::TaskStatus(const BtRuntimeTask& task,
                                               int32 instance) const noexcept {
    if (instance < 0 || static_cast<usize>(instance) >= instanceStack_.Size()) {
        return BtTaskStatus::Inactive;
    }

    const BtInstance& info = instanceStack_[static_cast<usize>(instance)];

    // 병렬 목록이 활성 노드 종류보다 먼저다(UE).
    for (const BtParallelTask& item : info.parallelTasks) {
        if (item.taskNode == &task && item.status != BtTaskStatus::Inactive) {
            return item.status;
        }
    }

    if (info.activeNode != &task) {
        return BtTaskStatus::Inactive;
    }

    if (info.activeNodeType == BtActiveNode::ActiveTask) {
        return BtTaskStatus::Active;
    }

    return info.activeNodeType == BtActiveNode::AbortingTask ? BtTaskStatus::Aborting
                                                             : BtTaskStatus::Inactive;
}

int32 BehaviorTreeComponent::FindInstanceByIdIndex(uint16 idIndex) const noexcept {
    for (usize index = 0; index < instanceStack_.Size(); ++index) {
        if (instanceStack_[index].instanceIdIndex == idIndex) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

Result<void> BehaviorTreeComponent::AddScriptNodeObject(ObjectHandle object) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    World& world = GetWorld();
    return world.Objects().AddReference(world.Access(), Handle(), scriptNodeObjects_, object);
}

bool BehaviorTreeComponent::RemoveScriptNodeObject(ObjectHandle object) noexcept {
    if (!HasWorld() || object.IsNull()) {
        return false;
    }

    bool found = false;
    for (ObjectHandle held : scriptNodeObjects_.View()) {
        found = found || held == object;
    }

    if (!found) {
        return false;
    }

    World& world = GetWorld();
    auto removed =
        world.Objects().RemoveReference(world.Access(), Handle(), scriptNodeObjects_, object);
    if (!removed) {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Asset}) could not release a script node object: {Error}",
                     CurrentAssetName(), ErrorCodeName(removed.Error()));
    }

    return true;
}

bool BehaviorTreeComponent::IsAuxNodeActive(const BtRuntimeAuxiliary& node) const noexcept {
    for (const BtInstance& instance : instanceStack_) {
        if (instance.IsAuxNodeActive(node)) {
            return true;
        }
    }

    return false;
}

bool BehaviorTreeComponent::IsAuxNodeActive(const BtRuntimeAuxiliary& node,
                                            int32 instanceIndex) const noexcept {
    return instanceIndex >= 0 && static_cast<usize>(instanceIndex) < instanceStack_.Size() &&
           instanceStack_[static_cast<usize>(instanceIndex)].IsAuxNodeActive(node);
}

const BtRuntimeNode* BehaviorTreeComponent::ActiveNode() const noexcept {
    return activeInstanceIndex_ < instanceStack_.Size()
               ? instanceStack_[activeInstanceIndex_].activeNode
               : nullptr;
}

bool BehaviorTreeComponent::IsRestartPending() const noexcept {
    return executionRequest_.executeNode != nullptr && !executionRequest_.tryNextChild;
}

bool BehaviorTreeComponent::IsAbortPending() const noexcept {
    return waitingForLatentAborts_ || pendingExecution_.IsSet();
}

const BehaviorTreeTemplate* BehaviorTreeComponent::RootTemplate() const noexcept {
    return instanceStack_.IsEmpty() ? nullptr : instanceStack_[0].tree;
}

const BehaviorTreeTemplate* BehaviorTreeComponent::CurrentTemplate() const noexcept {
    return activeInstanceIndex_ < instanceStack_.Size() ? instanceStack_[activeInstanceIndex_].tree
                                                        : nullptr;
}

StringView BehaviorTreeComponent::CurrentAssetName() const noexcept {
    if (const BehaviorTreeTemplate* tree = CurrentTemplate(); tree != nullptr) {
        return tree->AssetName();
    }

    if (templates_ && templates_->TemplateCount() != 0) {
        return templates_->Template(0)->AssetName();
    }

    return BehaviorTreeNoTreeName;
}

Result<void> BehaviorTreeComponent::DescribeActiveTasks(String& out) const noexcept {
    StringView activeTask = "None";
    if (!instanceStack_.IsEmpty()) {
        const BtInstance& last = instanceStack_[instanceStack_.Size() - 1];
        if (last.activeNodeType == BtActiveNode::ActiveTask) {
            activeTask = last.activeNode->NodeName();
        }
    }

    if (auto appended = out.TryAppend(activeTask); !appended) {
        return appended;
    }

    // Active 병렬 task를 " (A, B)"로 붙인다(UE).
    bool first = true;
    for (const BtInstance& instance : instanceStack_) {
        for (const BtParallelTask& item : instance.parallelTasks) {
            if (item.status != BtTaskStatus::Active) {
                continue;
            }

            if (auto appended = out.TryAppend(first ? StringView(" (") : StringView(", "));
                !appended) {
                return appended;
            }

            if (auto appended = out.TryAppend(item.taskNode->NodeName()); !appended) {
                return appended;
            }

            first = false;
        }
    }

    return first ? Result<void>::Success() : out.TryAppend(StringView(")"));
}

Result<void> BehaviorTreeComponent::DescribeActiveTrees(String& out) const noexcept {
    if (instanceStack_.IsEmpty()) {
        return out.TryAppend(StringView("None"));
    }

    for (usize index = 0; index < instanceStack_.Size(); ++index) {
        if (index != 0) {
            if (auto appended = out.TryAppend(StringView(", ")); !appended) {
                return appended;
            }
        }

        if (auto appended = out.TryAppend(instanceStack_[index].tree->AssetName()); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> BehaviorTreeComponent::DescribeLogic(String& out) const noexcept {
    for (const BtInstance& instance : instanceStack_) {
        auto described = out.TryAppend("Behavior tree: ");
        if (described) {
            described = out.TryAppend(instance.tree->AssetName());
        }

        if (described) {
            described = out.TryAppend("\n");
        }

        if (described && instance.activeNode != nullptr) {
            described = DescribeNodesFromRoot(instance, *instance.activeNode, out);
        }

        for (usize index = 0; described && index < instance.activeAuxNodes.Size(); ++index) {
            described = DescribeNode(instance, *instance.activeAuxNodes[index], "  * ", out);
        }

        if (!described) {
            return described;
        }
    }

    return Result<void>::Success();
}

Result<void> BehaviorTreeComponent::DescribeNodesFromRoot(const BtInstance& instance,
                                                          const BtRuntimeNode& node,
                                                          String& out) const noexcept {
    // 트리의 깊이는 uint8이므로 재귀의 깊이가 정해져 있다.
    if (const BtRuntimeComposite* const parent = node.ParentNode(); parent != nullptr) {
        if (auto described = DescribeNodesFromRoot(instance, *parent, out); !described) {
            return described;
        }
    }

    return DescribeNode(instance, node, "  ", out);
}

Result<void> BehaviorTreeComponent::DescribeNode(const BtInstance& instance,
                                                 const BtRuntimeNode& node, StringView indent,
                                                 String& out) const noexcept {
    // UE UBTNode::GetRuntimeDescription(BTNode.cpp:178).
    StringBuilder<> line(*allocator_);
    line.AppendFormat("{}{}. {} [", indent, node.ExecutionIndex(), node.NodeName());
    auto described = out.TryAppend(line.View());
    if (described) {
        described = node.StaticDescription(out);
    }

    if (described) {
        described = out.TryAppend("]");
    }

    String values(*allocator_);
    if (described) {
        described = node.DescribeRuntimeValues(*this, instance.NodeMemory(node), values);
    }

    if (described && !values.IsEmpty()) {
        described = out.TryAppend(", ");
        if (described) {
            described = out.TryAppend(values.View());
        }
    }

    if (!described) {
        return described;
    }

    return out.TryAppend("\n");
}

} // namespace rocks
