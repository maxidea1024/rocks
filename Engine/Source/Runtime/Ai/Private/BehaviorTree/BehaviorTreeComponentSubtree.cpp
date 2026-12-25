#include "../AiLog.h"
#include "Debugger/BehaviorTreeStepWriter.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeRunBehaviorDynamic.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Core/Move.h>
#include <Tags/TagDictionary.h>
#include <World/World.h>

// behavior tree 실행기의 동적 하위 트리·일시 정지다(UE UBehaviorTreeComponent::SetDynamicSubtree·
// ForEachChildTask·PauseLogic·ResumeLogic — Docs/Design/AiRuntime 6.3절·6.4절).
namespace rocks {

namespace {

// 로그에 쓰는 "트리 없음" 이름이다(UE GetNameSafe).
constexpr StringView SubtreeNoneName = "None";

// composite 아래 task를 실행 순번 순으로 본다(UE ForEachChildTask).
template <class Callback>
void ForEachSubtreeChildTask(const BtRuntimeComposite& node, Callback& callback) noexcept {
    for (usize childIndex = 0; childIndex < node.ChildCount(); ++childIndex) {
        const BtRuntimeNode* child = node.ChildNode(static_cast<int32>(childIndex));
        if (child == nullptr) {
            continue;
        }

        if (child->Kind() == BtRuntimeNodeKind::Composite) {
            ForEachSubtreeChildTask(*static_cast<const BtRuntimeComposite*>(child), callback);
        } else {
            callback(*static_cast<const BtRuntimeTask*>(child));
        }
    }
}

// 묶음 0번 트리의 에셋 handle이다(트리 없음은 null — 같은 할당 판정, UE 에셋 비교).
ObjectHandle SubtreeAssetOf(const SharedPtr<const BehaviorTreeTemplateSet>& templates,
                            BtTemplateIndex index) noexcept {
    const BehaviorTreeTemplate* tree = templates ? templates->Template(index) : nullptr;
    return tree != nullptr ? tree->Asset() : ObjectHandle();
}

StringView SubtreeNameOf(const SharedPtr<const BehaviorTreeTemplateSet>& templates) noexcept {
    const BehaviorTreeTemplate* tree = templates ? templates->Template(0) : nullptr;
    return tree != nullptr ? tree->AssetName() : SubtreeNoneName;
}

} // namespace

// --- 동적 하위 트리(6.3절) ---

void BehaviorTreeComponent::DynamicSubtree(const BtRuntimeRunBehaviorDynamic& node,
                                           int32 instanceIndex,
                                           SharedPtr<const BehaviorTreeTemplateSet>& templates,
                                           BtTemplateIndex& index) const noexcept {
    templates = SharedPtr<const BehaviorTreeTemplateSet>();
    index = InvalidBtTemplateIndex;
    if (instanceIndex < 0 || static_cast<usize>(instanceIndex) >= instanceStack_.Size()) {
        return;
    }

    const uint16 idIndex = instanceStack_[static_cast<usize>(instanceIndex)].instanceIdIndex;
    for (const DynamicSubtreeEntry& entry : dynamicSubtrees_) {
        if (entry.instanceIdIndex == idIndex && entry.node == node.ExecutionIndex()) {
            templates = entry.templates;
            index = 0;
            return;
        }
    }

    templates = InstanceTemplates(instanceIndex);
    index = node.DefaultSubtreeTemplate();
}

void BehaviorTreeComponent::VisitChildTasks(TaskVisitor visitor, void* target,
                                            const BtRuntimeComposite* startingNode) const noexcept {
    int32 instanceIndex = 0;
    auto visit = [&](const BtRuntimeTask& task) noexcept { visitor(target, task, instanceIndex); };
    if (startingNode != nullptr) {
        instanceIndex = FindInstanceContainingNode(*startingNode);
        if (instanceIndex >= 0) {
            ForEachSubtreeChildTask(*startingNode, visit);
        }

        return;
    }

    for (usize index = 0; index < instanceStack_.Size(); ++index) {
        instanceIndex = static_cast<int32>(index);
        ForEachSubtreeChildTask(*instanceStack_[index].rootNode, visit);
    }
}

Result<bool>
BehaviorTreeComponent::SetDynamicSubtree(tags::TagId injectTag,
                                         SharedPtr<const BehaviorTreeTemplateSet> subtree,
                                         const BtRuntimeComposite* startingNode) noexcept {
    const tags::TagDictionary* dictionary = HasWorld() ? GetWorld().Tags() : nullptr;
    if (dictionary == nullptr) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) can't match dynamic subtree tags: the world has no tag "
                   "dictionary",
                   CurrentAssetName());
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    const StringView tagName = injectTag.IsValid() ? dictionary->Name(injectTag) : SubtreeNoneName;
    const ObjectHandle nextAsset = SubtreeAssetOf(subtree, 0);
    bool injected = false;
    ErrorCode failure = ErrorCode::None;

    // 요청은 탐색 중 stack을 바꾸지 않는다(다음 Tick) — 순회 중 stack은 그대로다.
    auto replace = [&](const BtRuntimeTask& task, int32 instanceIndex) noexcept {
        const BtRuntimeRunBehaviorDynamic* dynamic = task.AsRunBehaviorDynamic();
        if (dynamic == nullptr || dynamic->InjectionTag() == Guid()) {
            return;
        }

        const tags::TagId nodeTag = dictionary->FindById(dynamic->InjectionTag());
        if (!nodeTag.IsValid()) {
            Log::Warning(LogBehaviorTree,
                         "Behavior tree ({Asset}) dynamic subtree task ({Node}) has an unknown "
                         "injection tag",
                         CurrentAssetName(), task.NodeName());
            return;
        }

        if (!dictionary->Matches(nodeTag, injectTag)) {
            return;
        }

        SharedPtr<const BehaviorTreeTemplateSet> currentTemplates;
        BtTemplateIndex currentIndex = InvalidBtTemplateIndex;
        DynamicSubtree(*dynamic, instanceIndex, currentTemplates, currentIndex);
        if (SubtreeAssetOf(currentTemplates, currentIndex) == nextAsset) {
            return;
        }

        const BtInstance& instance = instanceStack_[static_cast<usize>(instanceIndex)];
        DynamicSubtreeEntry* slot = nullptr;
        for (DynamicSubtreeEntry& entry : dynamicSubtrees_) {
            if (entry.instanceIdIndex == instance.instanceIdIndex &&
                entry.node == task.ExecutionIndex()) {
                slot = &entry;
                break;
            }
        }

        if (slot == nullptr) {
            DynamicSubtreeEntry entry;
            entry.instanceIdIndex = instance.instanceIdIndex;
            entry.node = task.ExecutionIndex();
            if (auto pushed = dynamicSubtrees_.TryPushBack(Move(entry)); !pushed) {
                Log::Error(LogBehaviorTree,
                           "Behavior tree ({Asset}) can't record dynamic subtree ({Subtree}) for "
                           "{Node}: {Error}",
                           CurrentAssetName(), SubtreeNameOf(subtree), task.NodeName(),
                           ErrorCodeName(pushed.Error()));
                failure = pushed.Error();
                return;
            }

            slot = &dynamicSubtrees_[dynamicSubtrees_.Size() - 1];
        }

        slot->templates = subtree;
        injected = true;
        Log::Info(LogBehaviorTree, "Replaced subtree in {Node} with {Subtree} (tag: {Tag})",
                  task.NodeName(), SubtreeNameOf(subtree), tagName);

        // 실행 중이면 다시 실행해 새 트리를 push한다(UE).
        if (instance.activeNodeType == BtActiveNode::ActiveTask && instance.activeNode == &task) {
            const BtRuntimeComposite* restartNode = task.ParentNode();
            RequestExecution(*restartNode, instanceIndex, task, restartNode->GetChildIndex(task),
                             BtNodeResult::Aborted);
        }
    };

    ForEachChildTask(replace, startingNode);
    if (failure != ErrorCode::None) {
        return Result<bool>::Failure(failure);
    }

    if (!injected) {
        Log::Info(LogBehaviorTree, "Failed to inject subtree {Subtree} at tag {Tag}",
                  SubtreeNameOf(subtree), tagName);
    }

    return Result<bool>::Success(injected);
}

// --- instance 찾기 ---

int32 BehaviorTreeComponent::FindInstanceOwningMemory(const uint8* memory) const noexcept {
    for (usize index = 0; index < instanceStack_.Size(); ++index) {
        const BtMemoryBlock& block = instanceStack_[index].instanceMemory;
        if (block.Size() != 0 && memory >= block.Data() && memory < block.Data() + block.Size()) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

// --- 일시 정지(6.4절) ---

void BehaviorTreeComponent::PauseLogic(StringView reason) noexcept {
    Log::Info(LogBehaviorTree, "Execution updates: PAUSED ({Reason})", reason);
    isPaused_ = true;

    if (!blackboard_.IsNull() && HasWorld()) {
        (void)GetWorld().With<BlackboardComponent>(blackboard_,
                                                   [](BlackboardComponent& blackboard) noexcept {
                                                       blackboard.PauseObserverNotifications();
                                                   });
    }

    // 지금 듣기 시작한 쪽도 멈춘 자리를 받는다.
    UpdateStepWriter();
    if (stepWriter_ && !instanceStack_.IsEmpty()) {
        BeginStep(true);
        stepWriter_->Publish(*this);
    }
}

AiLogicResuming BehaviorTreeComponent::ResumeLogic(StringView reason) noexcept {
    const AiLogicResuming resumed = BrainComponent::ResumeLogic(reason);
    if (!isPaused_) {
        return resumed;
    }

    isPaused_ = false;
    ScheduleNextTick(0.0f);

    // Continue면 쌓인 통지를 보내고, 다시 시작했으면 버린다(UE).
    const bool sendQueued = resumed == AiLogicResuming::Continue;
    if (!blackboard_.IsNull() && HasWorld()) {
        (void)GetWorld().With<BlackboardComponent>(
            blackboard_, [sendQueued](BlackboardComponent& blackboard) noexcept {
                blackboard.ResumeObserverNotifications(sendQueued);
            });
    }

    if (sendQueued) {
        const bool outOfNodesPending = pendingExecution_.IsSet() && pendingExecution_.outOfNodes;
        if (executionRequest_.executeNode != nullptr || outOfNodesPending) {
            ScheduleExecutionUpdate();
        }
    }

    return resumed;
}

} // namespace rocks
