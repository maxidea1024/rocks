#include "../AiLog.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeRunBehaviorDynamic.h>
#include <Core/Move.h>

// 바꿀 수 있는 하위 트리 task다(UE UBTTask_RunBehaviorDynamic — Docs/Design/AiRuntime 6.3절).
namespace rocks {

namespace {

constexpr StringView RunBehaviorDynamicNoneName = "None";

} // namespace

BtNodeResult BtRuntimeRunBehaviorDynamic::ExecuteTask(BehaviorTreeComponent& owner,
                                                      uint8* memory) const noexcept {
    (void)memory;
    const int32 instance = static_cast<int32>(owner.ActiveInstanceIndex());
    SharedPtr<const BehaviorTreeTemplateSet> templates;
    BtTemplateIndex index = InvalidBtTemplateIndex;
    owner.DynamicSubtree(*this, instance, templates, index);

    const BehaviorTreeTemplate* subtree = templates ? templates->Template(index) : nullptr;
    if (subtree == nullptr) {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Asset}) dynamic subtree task ({Node}) executed with no "
                     "behavior asset",
                     OwnerTemplate().AssetName(), NodeName());
        return BtNodeResult::Failed;
    }

    if (subtree->RootDecoratorCount() != 0) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) dynamic subtree task ({Node}) executed with a behavior "
                   "asset ({Subtree}) containing root level decorators. These decorators will be "
                   "ignored by design.",
                   OwnerTemplate().AssetName(), NodeName(), subtree->AssetName());
    }

    return owner.PushInstance(Move(templates), index, this) ? BtNodeResult::InProgress
                                                            : BtNodeResult::Failed;
}

Result<void> BtRuntimeRunBehaviorDynamic::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                                const uint8* memory,
                                                                String& out) const noexcept {
    int32 instance = owner.FindInstanceOwningMemory(memory);
    if (instance < 0) {
        instance = owner.FindInstanceContainingNode(*this);
    }

    SharedPtr<const BehaviorTreeTemplateSet> templates;
    BtTemplateIndex index = InvalidBtTemplateIndex;
    owner.DynamicSubtree(*this, instance, templates, index);
    const BehaviorTreeTemplate* subtree = templates ? templates->Template(index) : nullptr;

    if (auto appended = out.TryAppend(StringView("subtree: ")); !appended) {
        return appended;
    }

    return out.TryAppend(subtree != nullptr ? subtree->AssetName() : RunBehaviorDynamicNoneName);
}

} // namespace rocks
