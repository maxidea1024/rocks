#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Composites/BtSelector.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeNode.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeRunBehavior.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeRunBehaviorDynamic.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeSelector.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeSequence.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehaviorDynamic.h>

// behavior tree 기본 노드다(UE UBTComposite_Selector·_Sequence·UBTTask_RunBehavior·
// _RunBehaviorDynamic — Docs/Design/AiRuntime 3.4절·3.5절).
namespace rocks {

BtRuntimeNode::~BtRuntimeNode() noexcept = default;

const BtRuntimeComposite* BtRuntimeNode::ParentNode() const noexcept {
    if (parent_ == InvalidBtExecutionIndex || ownerTemplate_ == nullptr) {
        return nullptr;
    }

    return static_cast<const BtRuntimeComposite*>(ownerTemplate_->Node(parent_));
}

Result<void> BtRuntimeNode::StaticDescription(String& out) const noexcept {
    return out.TryAppend(nodeTypeName_);
}

Span<const BtExecutionIndex> BtRuntimeComposite::ChildDecorators(usize childIndex) const noexcept {
    if (childIndex >= children_.Size()) {
        return {};
    }

    const BtRuntimeChild& child = children_[childIndex];
    return Span<const BtExecutionIndex>(decorators_.Data() + child.firstDecorator,
                                        child.decoratorCount);
}

Span<const BtDecoratorLogic>
BtRuntimeComposite::ChildDecoratorOps(usize childIndex) const noexcept {
    if (childIndex >= children_.Size()) {
        return {};
    }

    const BtRuntimeChild& child = children_[childIndex];
    return Span<const BtDecoratorLogic>(decoratorOps_.Data() + child.firstOperation,
                                        child.operationCount);
}

int32 BtRuntimeSelector::NextChild(BtSearchData& search, int32 previousChild,
                                   BtNodeResult lastResult) const noexcept {
    (void)search;
    if (previousChild == BtChildNotInitialized) {
        return 0;
    }

    if (lastResult == BtNodeResult::Failed &&
        static_cast<usize>(previousChild) + 1 < ChildCount()) {
        return previousChild + 1;
    }

    return BtChildReturnToParent;
}

int32 BtRuntimeSequence::NextChild(BtSearchData& search, int32 previousChild,
                                   BtNodeResult lastResult) const noexcept {
    (void)search;
    if (previousChild == BtChildNotInitialized) {
        return 0;
    }

    if (lastResult == BtNodeResult::Succeeded &&
        static_cast<usize>(previousChild) + 1 < ChildCount()) {
        return previousChild + 1;
    }

    return BtChildReturnToParent;
}

Result<UniquePtr<BtRuntimeNode>>
BtSelector::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return context.MakeNode<BtRuntimeSelector>();
}

Result<UniquePtr<BtRuntimeNode>>
BtSequence::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return context.MakeNode<BtRuntimeSequence>();
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskRunBehavior::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return context.MakeNode<BtRuntimeRunBehavior>(context.TemplateIndex(behaviorAsset.Handle()));
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskRunBehaviorDynamic::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return context.MakeNode<BtRuntimeRunBehaviorDynamic>(
        injectionTag.id, context.TemplateIndex(defaultBehaviorAsset.Handle()));
}

} // namespace rocks
