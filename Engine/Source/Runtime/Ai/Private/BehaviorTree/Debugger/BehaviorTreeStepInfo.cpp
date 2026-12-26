#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeStepInfo.h>
#include <Core/Move.h>

namespace rocks {

Result<SharedPtr<const BehaviorTreeStepInfo>>
BehaviorTreeStepInfo::Make(const BehaviorTreeTemplate& tree, Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<const BehaviorTreeStepInfo>>;
    auto made = SharedPtr<BehaviorTreeStepInfo>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    BehaviorTreeStepInfo& info = *made.Value();
    info.asset = tree.Asset();
    if (auto named = info.assetName.TryAssign(tree.AssetName()); !named) {
        return Made::Failure(named.Error());
    }

    if (auto reserved = info.nodes.TryReserve(tree.NodeCount()); !reserved) {
        return Made::Failure(reserved.Error());
    }

    for (usize index = 0; index < tree.NodeCount(); ++index) {
        const BtRuntimeNode& source = *tree.Node(index);
        BehaviorTreeStepNode node(allocator);
        node.parent = source.Parent();
        node.kind = source.Kind();
        if (auto named = node.name.TryAssign(source.NodeName()); !named) {
            return Made::Failure(named.Error());
        }

        if (auto added = info.nodes.TryPushBack(Move(node)); !added) {
            return Made::Failure(added.Error());
        }
    }

    return Made::Success(SharedPtr<const BehaviorTreeStepInfo>(Move(made.Value())));
}

} // namespace rocks
