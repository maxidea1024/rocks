#include "../AiLog.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Composites/BtSimpleParallel.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeSimpleParallel.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Runtime/BtSearchData.h>
#include <Ai/BehaviorTree/Runtime/BtSearchUpdate.h>

// main task와 배경 트리를 함께 돌리는 composite다(UE UBTComposite_SimpleParallel —
// Docs/Design/AiRuntime 5.6절).
namespace rocks {

Result<UniquePtr<BtRuntimeNode>>
BtSimpleParallel::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return context.MakeNode<BtRuntimeSimpleParallel>(finishMode);
}

BtRuntimeSimpleParallel::BtRuntimeSimpleParallel(BtParallelMode finishMode) noexcept
    : finishMode_(finishMode) {
    // UE INIT_COMPOSITE_NODE_NOTIFY_FLAGS가 켜는 것(덮은 알림)과 병렬 칸이다.
    useChildExecutionNotify_ = true;
    useNodeDeactivationNotify_ = true;
    useDecoratorsDeactivationCheck_ = true;
    usesParallelTask_ = true;
}

void BtRuntimeSimpleParallel::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                               BtMemoryInit reason) const noexcept {
    (void)owner;
    (void)BtNodeMemory<BtParallelMemory>::Initialize(memory, reason);
}

const BtRuntimeTask* BtRuntimeSimpleParallel::MainTask() const noexcept {
    const BtRuntimeNode* child = ChildNode(BtParallelMainTask);
    return child != nullptr && child->Kind() == BtRuntimeNodeKind::Task
               ? static_cast<const BtRuntimeTask*>(child)
               : nullptr;
}

int32 BtRuntimeSimpleParallel::NextChild(BtSearchData& search, int32 previousChild,
                                         BtNodeResult lastResult) const noexcept {
    (void)lastResult;
    BtParallelMemory& memory = BtNodeMemory<BtParallelMemory>::Get(search.NodeMemory(*this));
    int32 nextChild = BtChildReturnToParent;

    if (previousChild == BtChildNotInitialized) {
        nextChild = BtParallelMainTask;
        memory.mainTaskResult = BtNodeResult::Failed;
        memory.repeatMainTask = false;
    } else if ((memory.mainTaskIsActive || memory.forceBackgroundTree) &&
               !search.Owner().IsRestartPending()) {
        // main task가 돌면 배경 트리다. 배경 트리의 중단으로 온 탐색이면 부모로 돌아간다(노드
        // 비활성에서 탐색이 끝난다).
        nextChild = BtParallelBackgroundTree;
        memory.forceBackgroundTree = false;
    } else if (memory.repeatMainTask) {
        nextChild = BtParallelMainTask;
        memory.repeatMainTask = false;
    }

    // 같은 탐색에서 같은 가지를 다시 고르면 무한 반복일 수 있다 — 다음 Tick으로 미룬다.
    if (previousChild == nextChild && memory.lastSearchId == search.state.searchId) {
        search.state.postponeSearch = true;
    }

    memory.lastSearchId = search.state.searchId;
    return nextChild;
}

void BtRuntimeSimpleParallel::NotifyChildExecution(BehaviorTreeComponent& owner, uint8* memory,
                                                   int32 childIndex,
                                                   BtNodeResult& result) const noexcept {
    if (childIndex != BtParallelMainTask) {
        return;
    }

    const BtRuntimeTask* mainTask = MainTask();
    if (mainTask == nullptr) {
        return;
    }

    BtParallelMemory& parallel = BtNodeMemory<BtParallelMemory>::Get(memory);
    parallel.mainTaskResult = result;

    if (result == BtNodeResult::InProgress) {
        // latent 중단이 InProgress를 돌려준 경우(Aborting)는 등록하지 않는다.
        if (owner.TaskStatus(*mainTask) == BtTaskStatus::Active) {
            parallel.mainTaskIsActive = true;
            parallel.forceBackgroundTree = false;
            owner.RegisterParallelTask(*mainTask);
            RequestDelayedExecution(owner, BtNodeResult::Succeeded);
        }

        return;
    }

    if (parallel.mainTaskIsActive) {
        parallel.mainTaskIsActive = false;

        // main 가지 decorator에 알린다(관찰 갱신은 병렬 composite 아래에서 없다 — 5.6절).
        NotifyDecoratorsOnDeactivationOutsideSearch(owner, childIndex, result);

        const int32 instanceIndex = owner.FindInstanceContainingNode(*this);
        if (instanceIndex < 0) {
            return;
        }

        owner.UnregisterParallelTask(*mainTask, static_cast<uint16>(instanceIndex));

        // 끝난 결과면 배경 트리를 중단하고 이 composite를 끝낸다(AbortBackground).
        if (result != BtNodeResult::Aborted && !parallel.repeatMainTask &&
            finishMode_ == BtParallelMode::AbortBackground) {
            owner.RequestExecution(*this, instanceIndex, *mainTask, BtParallelMainTask, result);
        }

        return;
    }

    // main이 바로 성공했어도 WaitForBackground면 배경 트리를 한 번 돌린다(UE).
    if (result == BtNodeResult::Succeeded && finishMode_ == BtParallelMode::WaitForBackground) {
        parallel.forceBackgroundTree = true;
        RequestDelayedExecution(owner, BtNodeResult::Succeeded);
    }
}

void BtRuntimeSimpleParallel::NotifyNodeDeactivation(BtSearchData& search,
                                                     BtNodeResult& result) const noexcept {
    const BtParallelMemory& memory = BtNodeMemory<BtParallelMemory>::Get(search.NodeMemory(*this));

    // main task가 끝났으면 composite 결과는 main 결과다.
    if (!memory.mainTaskIsActive) {
        result = memory.mainTaskResult;
    }

    // main task를 뺀다(돌고 있으면 대기열 적용이 중단한다).
    if (const BtRuntimeTask* mainTask = MainTask(); mainTask != nullptr) {
        BtSearchUpdate update;
        update.taskNode = mainTask;
        update.instanceIndex = search.Owner().ActiveInstanceIndex();
        update.mode = BtNodeUpdateMode::Remove;
        search.AddUniqueUpdate(update);
    }
}

bool BtRuntimeSimpleParallel::CanNotifyDecoratorsOnDeactivation(
    BtSearchData& search, int32 childIndex, BtNodeResult& result) const noexcept {
    (void)result;
    // 배경 트리로 넘어갈 뿐이면 main decorator에 알리지 않는다(task가 끝날 때 알린다).
    if (childIndex == BtParallelMainTask) {
        const BtParallelMemory& memory =
            BtNodeMemory<BtParallelMemory>::Get(search.NodeMemory(*this));
        if (memory.mainTaskIsActive) {
            return false;
        }
    }

    return true;
}

void BtRuntimeSimpleParallel::SetChildOverride(BtSearchData& search, int32 index) const noexcept {
    // 배경 트리는 이미 반복된다 — main task 반복만 기억한다(UE).
    if (index == BtParallelMainTask) {
        BtNodeMemory<BtParallelMemory>::Get(search.NodeMemory(*this)).repeatMainTask = true;
    }
}

Result<void> BtRuntimeSimpleParallel::CheckChildren(StringView assetName) const noexcept {
    if (MainTask() == nullptr) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) simple parallel ({Node}) needs a task as its main "
                   "child",
                   assetName, NodeName());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (ChildCount() > BtParallelMaxChildren) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) simple parallel ({Node}) has more than {Limit} "
                   "children",
                   assetName, NodeName(), BtParallelMaxChildren);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> BtRuntimeSimpleParallel::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                            const uint8* memory,
                                                            String& out) const noexcept {
    (void)owner;
    const BtParallelMemory& parallel = BtNodeMemory<BtParallelMemory>::Get(memory);
    if (auto appended =
            out.TryAppend(parallel.mainTaskIsActive ? StringView("main task: active")
                                                    : StringView("main task: not active"));
        !appended) {
        return appended;
    }

    if (parallel.forceBackgroundTree) {
        return out.TryAppend(StringView(", force background tree"));
    }

    return Result<void>::Success();
}

} // namespace rocks
