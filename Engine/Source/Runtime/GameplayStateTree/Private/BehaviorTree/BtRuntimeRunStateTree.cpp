#include "../GameplayStateTreeLog.h"
#include "BtRuntimeRunStateTree.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Core/Move.h>

// StateTree를 돌리는 behavior tree task의 실행 노드다(UE BTTask_RunStateTree.cpp·
// BTTask_RunDynamicStateTree.cpp — Docs/Design/StateTree 12.9절).
namespace rocks {

namespace {

// UE StateTreeRunStatusToBTNodeResult다.
BtNodeResult ToNodeResult(StateTreeRunStatus status) noexcept {
    switch (status) {
    case StateTreeRunStatus::Running:
        return BtNodeResult::InProgress;
    case StateTreeRunStatus::Succeeded:
        return BtNodeResult::Succeeded;
    case StateTreeRunStatus::Failed:
    case StateTreeRunStatus::Stopped:
    case StateTreeRunStatus::Unset:
        break;
    }

    return BtNodeResult::Failed;
}

} // namespace

BtRuntimeRunStateTree::BtRuntimeRunStateTree(Allocator& allocator,
                                             SharedPtr<const BtStateTreeSetup> setup,
                                             const tags::Tag& injectionTag) noexcept
    : allocator_(allocator), setup_(Move(setup)), injectionTag_(injectionTag) {
    notifyTick_ = true;
    notifyTaskFinished_ = true;
    tickIntervals_ = true;
}

SharedPtr<BtStateTreeRun> BtRuntimeRunStateTree::RunOf(const BehaviorTreeComponent& owner,
                                                       const uint8* memory) noexcept {
    const SharedPtr<BtNodeInstance> found =
        owner.FindNodeInstance(BtNodeMemory<BtRunStateTreeMemory>::Get(memory).run);
    return SharedPtr<BtStateTreeRun>(found, static_cast<BtStateTreeRun*>(found.Get()));
}

void BtRuntimeRunStateTree::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                             BtMemoryInit reason) const noexcept {
    auto& state = BtNodeMemory<BtRunStateTreeMemory>::Initialize(memory, reason);
    if (reason != BtMemoryInit::Initialize) {
        return;
    }

    ErrorCode error = ErrorCode::None;
    auto made = SharedPtr<BtStateTreeRun>::TryMake(allocator_, allocator_);
    if (made) {
        made.Value()->SetNext(setup_);
        auto added = owner.AddNodeInstance(made.Value());
        error = added.Error();
        state.run = added ? added.Value() : InvalidBtNodeInstanceKey;
    } else {
        error = made.Error();
    }

    if (error != ErrorCode::None) {
        Log::Error(LogGameplayStateTree,
                   "Behavior tree ({Asset}) task ({Node}) can't prepare its state tree run: "
                   "{Error}",
                   OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(error));
    }
}

void BtRuntimeRunStateTree::CleanupMemory(BehaviorTreeComponent& owner, uint8* memory,
                                          BtMemoryClear reason) const noexcept {
    if (reason != BtMemoryClear::Destroy) {
        return;
    }

    // 보관한 memory 사본이 같은 번호를 가질 수 있어, 이미 뺀 것이어도 된다.
    auto& state = BtNodeMemory<BtRunStateTreeMemory>::Get(memory);
    static_cast<void>(owner.RemoveNodeInstance(state.run));
    state.run = InvalidBtNodeInstanceKey;
}

BtNodeResult BtRuntimeRunStateTree::ExecuteTask(BehaviorTreeComponent& owner,
                                                uint8* memory) const noexcept {
    const SharedPtr<BtStateTreeRun> run = RunOf(owner, memory);
    if (!run) {
        return BtNodeResult::Failed;
    }

    if (!run->HasTree()) {
        WarnNoTree();
        return BtNodeResult::Failed;
    }

    auto& state = BtNodeMemory<BtRunStateTreeMemory>::Get(memory);
    state.result = BtNodeResult::InProgress;
    const StateTreeRunStatus status = run->Start(owner, injectionTag_);
    // tree의 노드가 이 task를 끝냈으면 그 결과를 그대로 다시 알린다.
    return status == StateTreeRunStatus::Unset ? state.result : ToNodeResult(status);
}

void BtRuntimeRunStateTree::WarnNoTree() const noexcept {
    Log::Warning(LogGameplayStateTree,
                 "Behavior tree ({Asset}) task ({Node}) has no state tree to run",
                 OwnerTemplate().AssetName(), NodeName());
}

void BtRuntimeRunStateTree::RestartRun(BehaviorTreeComponent& owner, uint8* memory) const noexcept {
    if (const SharedPtr<BtStateTreeRun> run = RunOf(owner, memory)) {
        run->RestartOnTick();
        SetNextTickTime(memory, 0.0f);
        owner.ScheduleNextTick(0.0f);
    }
}

void BtRuntimeRunStateTree::TickTask(BehaviorTreeComponent& owner, uint8* memory,
                                     float deltaSeconds) const noexcept {
    const SharedPtr<BtStateTreeRun> run = RunOf(owner, memory);
    const bool restarts = run && run->RestartsOnTick();
    const StateTreeRunStatus status =
        run ? run->Tick(owner, deltaSeconds) : StateTreeRunStatus::Failed;
    // Unset이면 tree의 노드가 이 task를 이미 끝냈다.
    if (status == StateTreeRunStatus::Unset) {
        return;
    }

    if (status == StateTreeRunStatus::Running) {
        SetNextTickTime(memory, run->NextInterval(owner));
        return;
    }

    if (restarts && !run->HasTree()) {
        WarnNoTree();
    }

    FinishLatentTask(owner, ToNodeResult(status));
}

void BtRuntimeRunStateTree::OnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                                           BtNodeResult result) const noexcept {
    BtNodeMemory<BtRunStateTreeMemory>::Get(memory).result = result;
    if (const SharedPtr<BtStateTreeRun> run = RunOf(owner, memory)) {
        run->Stop(owner, run);
    }
}

Result<void> BtRuntimeRunStateTree::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                          const uint8* memory,
                                                          String& out) const noexcept {
    const SharedPtr<BtStateTreeRun> run = RunOf(owner, memory);
    if (auto added = out.TryAppend("state tree: "); !added || !run) {
        return added;
    }

    return out.TryAppend(run->TreeName());
}

} // namespace rocks
