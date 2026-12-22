#include "../GameplayStateTreeLog.h"
#include "../StateTreeTemplateCollect.h"
#include "BtRuntimeRunStateTree.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Runtime/BtInstance.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <Core/Move.h>
#include <GameplayStateTree/BehaviorTree/BtTaskRunDynamicStateTree.generated.h>
#include <GameplayStateTree/BehaviorTree/BtTaskRunDynamicStateTree.h>
#include <GameplayStateTree/BehaviorTree/BtTaskRunStateTree.h>
#include <GameplayStateTree/StateTreeComponentSchema.generated.h>
#include <GameplayStateTree/StateTreeComponentSchema.h>
#include <Object/ObjectRegistry.h>
#include <StateTree/StateTreeCompiler.h>
#include <StateTree/StateTreeGlobalParameters.h>

// StateTree를 돌리는 behavior tree task의 에셋 노드다(UE BTTask_RunStateTree·
// BTTask_RunDynamicStateTree — Docs/Design/StateTree 12.9절).
namespace rocks {

namespace {

// 에셋 노드가 정한 tree를 template으로 만든다. 오류(로그 뒤): tree 만들기 오류, 컴포넌트 스키마가
// 아니면 InvalidArgument, 할당 실패.
Result<SharedPtr<const BtStateTreeSetup>> BuildSetup(BtBuildContext& context,
                                                     const BtTaskRunStateTree& node) noexcept {
    using Output = Result<SharedPtr<const BtStateTreeSetup>>;
    Allocator& allocator = context.NodeAllocator();
    auto made = SharedPtr<BtStateTreeSetup>::TryMake(allocator, allocator);
    if (!made) {
        return Output::Failure(made.Error());
    }

    BtStateTreeSetup& setup = *made.Value();
    auto collected = CollectStateTreeTemplates(
        node.stateTree.asset.Handle(), setup.linked, [&](ObjectHandle asset) noexcept {
            return BuildStateTreeTemplate(context.Assets(), context.Access(), asset, allocator);
        });
    if (!collected) {
        Log::Error(LogGameplayStateTree,
                   "Behavior tree ({Asset}) task ({Node}) can't build its state tree: {Error}",
                   context.TreeName(), context.NodeName(), ErrorCodeName(collected.Error()));
        return Output::Failure(collected.Error());
    }

    setup.templ = setup.linked[0];
    const auto schema =
        context.Assets().AcquireRegisteredType(context.Access(), setup.templ->SchemaType());
    if (!schema || !schema.Value().IsA(TypeIdOf<StateTreeComponentSchema>())) {
        Log::Error(LogGameplayStateTree,
                   "Behavior tree ({Asset}) task ({Node}) can't run State Tree ({StateTree}) "
                   "because its schema is not a component schema",
                   context.TreeName(), context.NodeName(), setup.templ->AssetName());
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    auto parameters =
        MakeStateTreeGlobalParameters(context.Types(), *setup.templ, node.stateTree.parameters,
                                      node.stateTree.parameterOverrides.View(), allocator);
    if (!parameters) {
        return Output::Failure(parameters.Error());
    }

    setup.parameters = Move(parameters.Value());
    setup.interval = node.interval;
    setup.randomDeviation = node.randomDeviation;
    return Output::Success(SharedPtr<const BtStateTreeSetup>(Move(made.Value())));
}

} // namespace

BtTaskRunStateTree::BtTaskRunStateTree(Allocator& allocator) noexcept
    : BtTaskNode(allocator), stateTree(allocator) {
    static_cast<void>(nodeName.TryAssign("Run State Tree"));
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskRunStateTree::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    // 비었으면 실행할 때 알린다.
    SharedPtr<const BtStateTreeSetup> setup;
    if (!stateTree.asset.Handle().IsNull()) {
        auto built = BuildSetup(context, *this);
        if (!built) {
            return Result<UniquePtr<BtRuntimeNode>>::Failure(built.Error());
        }

        setup = Move(built.Value());
    }

    return context.MakeNode<BtRuntimeRunStateTree>(context.NodeAllocator(), Move(setup),
                                                   tags::Tag{});
}

BtTaskRunDynamicStateTree::BtTaskRunDynamicStateTree(Allocator& allocator) noexcept
    : BtTaskNode(allocator) {
    static_cast<void>(nodeName.TryAssign("Run Dynamic State Tree"));
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskRunDynamicStateTree::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return context.MakeNode<BtRuntimeRunStateTree>(
        context.NodeAllocator(), SharedPtr<const BtStateTreeSetup>(), injectionTag);
}

bool BtTaskRunDynamicStateTree::SetDynamicStateTree(
    BehaviorTreeComponent& owner, const tags::Tag& tag, SharedPtr<const BtStateTreeSetup> setup,
    const BtRuntimeComposite* startingNode) noexcept {
    if (tag == tags::Tag{}) {
        return false;
    }

    bool injected = false;
    owner.ForEachChildTask(
        [&](const BtRuntimeTask& task, int32 instanceIndex) noexcept {
            // 이 클래스는 final이라 실행 노드는 늘 BtRuntimeRunStateTree다.
            if (task.NodeType() != TypeIdOf<BtTaskRunDynamicStateTree>()) {
                return;
            }

            const auto& node = static_cast<const BtRuntimeRunStateTree&>(task);
            const SharedPtr<BtStateTreeRun> run =
                node.InjectionTag() == tag
                    ? BtRuntimeRunStateTree::RunOf(owner, owner.NodeMemory(task, instanceIndex))
                    : SharedPtr<BtStateTreeRun>();
            if (!run) {
                return;
            }

            run->SetNext(setup);
            injected = true;
            Log::Info(LogGameplayStateTree, "Replaced state tree in {Node} with {StateTree}",
                      task.NodeName(), run->NextTreeName());

            // 활성 task는 다시 실행한다. 앞의 tree는 task를 중단할 때 멈춘다.
            const BtInstance& instance = *owner.Instance(static_cast<usize>(instanceIndex));
            if (instance.activeNodeType == BtActiveNode::ActiveTask &&
                instance.activeNode == &task) {
                const BtRuntimeComposite& parent = *task.ParentNode();
                owner.RequestExecution(parent, instanceIndex, task, parent.GetChildIndex(task),
                                       BtNodeResult::Aborted);
            } else if (owner.TaskStatus(task, instanceIndex) == BtTaskStatus::Active) {
                // 병렬 composite의 main task다. 다시 실행하면 배경 가지도 끊기므로 tree만 바꾼다.
                node.RestartRun(owner, owner.NodeMemory(task, instanceIndex));
            }
        },
        startingNode);
    return injected;
}

} // namespace rocks
