#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Core/Move.h>

// 노드가 맡긴 실행 객체다(UE UBehaviorTreeComponent::NodeInstances — Docs/Design/AiRuntime 4.7절,
// AID101).
namespace rocks {

Result<BtNodeInstanceKey>
BehaviorTreeComponent::AddNodeInstance(SharedPtr<BtNodeInstance> instance) noexcept {
    using Output = Result<BtNodeInstanceKey>;
    if (!instance) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    NodeInstanceEntry entry;
    entry.key = lastNodeInstanceKey_ + 1;
    entry.instance = Move(instance);
    if (auto added = nodeInstances_.TryPushBack(Move(entry)); !added) {
        return Output::Failure(added.Error());
    }

    return Output::Success(++lastNodeInstanceKey_);
}

SharedPtr<BtNodeInstance>
BehaviorTreeComponent::FindNodeInstance(BtNodeInstanceKey key) const noexcept {
    for (const NodeInstanceEntry& entry : nodeInstances_) {
        if (entry.key == key) {
            return entry.instance;
        }
    }

    return {};
}

bool BehaviorTreeComponent::RemoveNodeInstance(BtNodeInstanceKey key) noexcept {
    for (usize index = 0; index < nodeInstances_.Size(); ++index) {
        if (nodeInstances_[index].key == key) {
            // 소멸자가 이 component를 불러도 목록은 이미 고쳐져 있다.
            const SharedPtr<BtNodeInstance> removed = Move(nodeInstances_[index].instance);
            static_cast<void>(nodeInstances_.TryRemoveAt(index, 1));
            return true;
        }
    }

    return false;
}

} // namespace rocks
