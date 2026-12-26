#include "BehaviorTreeStepWriter.h"

#include "../../AiLog.h"
#include "../../Blackboard/BlackboardKeyRules.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeDebugSubsystem.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeAuxiliary.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/GameClock.h>
#include <World/ObjectName.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

constexpr StringView MissingKeyText = "n/a";

} // namespace

BehaviorTreeStepWriter::BehaviorTreeStepWriter(Allocator& allocator) noexcept
    : allocator_(&allocator), flows_(allocator), knownTrees_(allocator), leftTrees_(allocator) {
}

void BehaviorTreeStepWriter::StartRun() noexcept {
    flows_.Clear();
    knownTrees_.Clear();
    leftTrees_.Clear();
    blackboard_.Reset();
    pending_.Reset();
    isIncomplete_ = false;
}

Result<BehaviorTreeStepWriter::TreeFlow*> BehaviorTreeStepWriter::FlowOf(usize tree) noexcept {
    while (flows_.Size() <= tree) {
        if (auto added = flows_.TryPushBack(TreeFlow(*allocator_)); !added) {
            return Result<TreeFlow*>::Failure(added.Error());
        }
    }

    return Result<TreeFlow*>::Success(&flows_[tree]);
}

void BehaviorTreeStepWriter::AddResult(const BtRuntimeNode& node, usize tree,
                                       BtNodeResult result) noexcept {
    if (result == BtNodeResult::InProgress || result == BtNodeResult::Aborted) {
        return;
    }

    const BehaviorTreeStepFlow flow{node.ExecutionIndex(), result == BtNodeResult::Succeeded
                                                               ? BehaviorTreeStepFlowKind::Passed
                                                               : BehaviorTreeStepFlowKind::Failed};
    auto found = FlowOf(tree);
    if (!found) {
        Collect(Result<void>::Failure(found.Error()));
        return;
    }

    // 같은 노드가 이어서 끝나면 처음 것만 남긴다.
    Array<BehaviorTreeStepFlow>& search = found.Value()->search;
    if (search.IsEmpty() || search.Last().node != flow.node) {
        Collect(search.TryPushBack(flow));
    }
}

void BehaviorTreeStepWriter::AddForbidden(const BtRuntimeNode& decorator, usize tree) noexcept {
    auto found = FlowOf(tree);
    Collect(found ? found.Value()->search.TryPushBack(BehaviorTreeStepFlow{
                        decorator.ExecutionIndex(), BehaviorTreeStepFlowKind::Failed})
                  : Result<void>::Failure(found.Error()));
}

void BehaviorTreeStepWriter::AddRequest(const BtRuntimeNode& node, usize tree,
                                        bool isAccepted) noexcept {
    auto found = FlowOf(tree);
    Collect(
        found ? found.Value()->requests.TryPushBack(BehaviorTreeStepFlow{
                    node.ExecutionIndex(), isAccepted ? BehaviorTreeStepFlowKind::Trigger
                                                      : BehaviorTreeStepFlowKind::DiscardedTrigger})
              : Result<void>::Failure(found.Error()));
}

void BehaviorTreeStepWriter::ReadBlackboard(const BehaviorTreeComponent& owner) noexcept {
    blackboard_.Reset();
    Collect(TryReadBlackboard(owner));
}

Result<void>
BehaviorTreeStepWriter::TryReadBlackboard(const BehaviorTreeComponent& owner) noexcept {
    auto made = SharedPtr<BehaviorTreeStepBlackboard>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    BehaviorTreeStepBlackboard& values = *made.Value();
    ErrorCode error = ErrorCode::None;
    bool hasKeys = false;
    // blackboard가 없는 트리면 부르지 않는다.
    (void)owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        hasKeys = blackboard.HasValidAsset();
        const uint32 count = hasKeys ? blackboard.NumKeys() : 0;
        for (uint32 index = 0; index < count && error == ErrorCode::None; ++index) {
            const BlackboardKey key(static_cast<uint16>(index));
            BehaviorTreeStepKey value(*allocator_);
            // key의 이름은 에셋의 이름 풀에 있다.
            auto written = rocks::blackboard::AppendNameText(blackboard.Layout()->Names(),
                                                             blackboard.KeyName(key), value.name);
            if (written) {
                written =
                    blackboard.DescribeKeyValue(key, BlackboardDescription::OnlyValue, value.text);
            }

            if (written && value.text.IsEmpty()) {
                written = value.text.TryAssign(MissingKeyText);
            }

            if (written) {
                written = values.keys.TryPushBack(Move(value));
            }

            error = written ? ErrorCode::None : written.Error();
        }
    });
    if (error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    if (hasKeys) {
        blackboard_ = Move(made.Value());
    }

    return Result<void>::Success();
}

void BehaviorTreeStepWriter::LeaveTree(const BehaviorTreeComponent& owner, usize tree) noexcept {
    const usize count = leftTrees_.Size();
    auto added = AddTree(owner, tree, false, leftTrees_);
    if (leftTrees_.Size() > count) {
        leftTrees_.Last().hasLeft = true;
    }

    Collect(added);
}

Result<SharedPtr<const BehaviorTreeStepInfo>>
BehaviorTreeStepWriter::InfoOf(const BehaviorTreeTemplate& tree) noexcept {
    for (const KnownTree& known : knownTrees_) {
        if (known.tree == &tree) {
            return Result<SharedPtr<const BehaviorTreeStepInfo>>::Success(known.info);
        }
    }

    auto info = BehaviorTreeStepInfo::Make(tree, *allocator_);
    if (info) {
        // 넣지 못하면 다음에 다시 만든다.
        (void)knownTrees_.TryPushBack(KnownTree{&tree, info.Value()});
    }

    return info;
}

Result<void> BehaviorTreeStepWriter::AddTree(const BehaviorTreeComponent& owner, usize tree,
                                             bool hasActiveNodes,
                                             Array<BehaviorTreeStepTree>& out) noexcept {
    const BtInstance* const instance = owner.Instance(tree);
    if (instance == nullptr) {
        return Result<void>::Success();
    }

    auto info = InfoOf(*instance->tree);
    if (!info) {
        return Result<void>::Failure(info.Error());
    }

    BehaviorTreeStepTree made(*allocator_);
    made.info = Move(info.Value());
    if (hasActiveNodes) {
        if (auto read = ReadActiveNodes(*instance, made); !read) {
            return read;
        }

        if (auto described = owner.DescribeNodeValues(tree, made.values); !described) {
            return described;
        }
    }

    if (tree < flows_.Size()) {
        if (auto added = made.flow.TryAppend(flows_[tree].requests.View()); !added) {
            return added;
        }

        for (const BehaviorTreeStepFlow& flow : flows_[tree].search) {
            if (made.activePath.Contains(flow.node)) {
                continue;
            }

            if (auto added = made.flow.TryPushBack(flow); !added) {
                return added;
            }
        }
    }

    return out.TryPushBack(Move(made));
}

Result<void> BehaviorTreeStepWriter::ReadActiveNodes(const BtInstance& instance,
                                                     BehaviorTreeStepTree& out) noexcept {
    const BtRuntimeNode* node =
        instance.activeNode != nullptr ? instance.activeNode : instance.rootNode;
    for (; node != nullptr; node = node->ParentNode()) {
        if (auto added = out.activePath.TryPushBack(node->ExecutionIndex()); !added) {
            return added;
        }
    }

    for (const BtRuntimeAuxiliary* auxiliary : instance.ActiveAuxNodes()) {
        if (auto added = out.activeNodes.TryPushBack(auxiliary->ExecutionIndex()); !added) {
            return added;
        }
    }

    for (const BtParallelTask& task : instance.ParallelTasks()) {
        if (auto added = out.activeNodes.TryPushBack(task.taskNode->ExecutionIndex()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void BehaviorTreeStepWriter::Begin(const BehaviorTreeComponent& owner, uint64 number, uint64 run,
                                   bool hasActiveNodes) noexcept {
    // task가 실행 중에 논리를 멈추면 그 task의 단계가 먼저다.
    Publish(owner);
    Collect(TryBegin(owner, number, run, hasActiveNodes));
    if (isIncomplete_) {
        pending_.Reset();
    }

    isIncomplete_ = false;
    flows_.Clear();
    // latent 중단을 기다리다 멈췄으면 떠날 트리가 아직 쌓여 있다. 다음 task의 단계에 넣는다.
    if (!owner.IsPaused()) {
        leftTrees_.Clear();
    }
}

Result<void> BehaviorTreeStepWriter::TryBegin(const BehaviorTreeComponent& owner, uint64 number,
                                              uint64 run, bool hasActiveNodes) noexcept {
    auto made = SharedPtr<BehaviorTreeStep>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    pending_ = Move(made.Value());
    pending_->number = number;
    pending_->run = run;
    pending_->worldTime = owner.GetWorld().Clock().GameTimeSeconds();
    pending_->isPaused = owner.IsPaused();
    pending_->blackboard = blackboard_;
    for (usize tree = 0; tree < owner.InstanceStackSize(); ++tree) {
        if (auto added = AddTree(owner, tree, hasActiveNodes, pending_->trees); !added) {
            return added;
        }
    }

    for (usize index = owner.IsPaused() ? 0 : leftTrees_.Size(); index > 0; --index) {
        if (auto added = pending_->trees.TryPushBack(Move(leftTrees_[index - 1])); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void BehaviorTreeStepWriter::UpdateValues(const BehaviorTreeComponent& owner,
                                          const BtRuntimeTask& task, usize tree) noexcept {
    if (pending_ && tree < pending_->StackSize()) {
        if (auto updated = TryUpdateValues(owner, task, tree); !updated) {
            pending_.Reset();
            Report(updated);
        }
    }
}

Result<void> BehaviorTreeStepWriter::TryUpdateValues(const BehaviorTreeComponent& owner,
                                                     const BtRuntimeTask& task,
                                                     usize tree) noexcept {
    BehaviorTreeNodeValue value(*allocator_);
    value.node = task.ExecutionIndex();
    const uint8* const memory = owner.NodeMemory(task, static_cast<int32>(tree));
    if (auto described = task.DescribeRuntimeValues(owner, memory, value.text); !described) {
        return described;
    }

    Array<BehaviorTreeNodeValue>& values = pending_->trees[tree].values;
    usize at = 0;
    while (at < values.Size() && values[at].node < value.node) {
        ++at;
    }

    const bool isListed = at < values.Size() && values[at].node == value.node;
    if (value.text.IsEmpty()) {
        return isListed ? values.TryRemoveAt(at) : Result<void>::Success();
    }

    if (isListed) {
        values[at] = Move(value);
        return Result<void>::Success();
    }

    return values.TryInsert(Move(value), at);
}

void BehaviorTreeStepWriter::Publish(const BehaviorTreeComponent& owner) noexcept {
    if (!pending_) {
        return;
    }

    const SharedPtr<const BehaviorTreeStep> step(Move(pending_));
    pending_.Reset();
    auto* const debug = owner.GetWorld().GetSubsystem<BehaviorTreeDebugSubsystem>();
    if (debug != nullptr) {
        debug->Notify(owner, step);
    }
}

void BehaviorTreeStepWriter::Collect(const Result<void>& result) noexcept {
    isIncomplete_ = isIncomplete_ || !result;
    Report(result);
}

void BehaviorTreeStepWriter::Report(const Result<void>& result) noexcept {
    if (!result && !hasReported_) {
        hasReported_ = true;
        Log::Warning(LogBehaviorTree, "A behavior tree debug step could not be recorded: {Error}",
                     ErrorCodeName(result.Error()));
    }
}

} // namespace rocks::detail
