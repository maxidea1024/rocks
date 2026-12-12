#include "../AiLog.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeBlackboardDecorator.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Core/Error.h>

// blackboard 관찰 decorator 실행 기반이다(UE UBTDecorator_BlackboardBase — Docs/Design/AiRuntime
// 8.3절).
namespace rocks {

BtRuntimeBlackboardDecorator::BtRuntimeBlackboardDecorator(BlackboardKey key,
                                                           BlackboardKey secondKey) noexcept
    : key_(key), secondKey_(secondKey) {
    notifyBecomeRelevant_ = true;
    notifyCeaseRelevant_ = true;
}

void BtRuntimeBlackboardDecorator::OnBecomeRelevant(BehaviorTreeComponent& owner,
                                                    uint8* memory) const noexcept {
    (void)memory;
    const BlackboardKey keys[] = {key_, secondKey_};
    (void)owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        for (const BlackboardKey key : keys) {
            if (key == InvalidBlackboardKey) {
                continue;
            }

            auto registered = blackboard.RegisterObserver(
                key, this,
                BlackboardObserver::CreateRaw(
                    this, &BtRuntimeBlackboardDecorator::HandleBlackboardChange));
            if (!registered) {
                Log::Error(LogBehaviorTree,
                           "Behavior tree ({Asset}) decorator ({Node}) could not observe "
                           "blackboard key ({Key}): {Error}",
                           OwnerTemplate().AssetName(), NodeName(), static_cast<uint32>(key),
                           ErrorCodeName(registered.Error()));
            }
        }
    });
}

void BtRuntimeBlackboardDecorator::OnCeaseRelevant(BehaviorTreeComponent& owner,
                                                   uint8* memory) const noexcept {
    (void)memory;
    (void)owner.WithBlackboard([this](BlackboardComponent& blackboard) noexcept {
        blackboard.UnregisterObserversFrom(this);
    });
}

BlackboardNotificationResult
BtRuntimeBlackboardDecorator::OnBlackboardKeyValueChange(BehaviorTreeComponent& owner,
                                                         BlackboardKey changed) const noexcept {
    if (changed == key_ || (secondKey_ != InvalidBlackboardKey && changed == secondKey_)) {
        owner.RequestBranchEvaluation(*this);
    }

    return BlackboardNotificationResult::ContinueObserving;
}

BlackboardNotificationResult
BtRuntimeBlackboardDecorator::HandleBlackboardChange(const BlackboardComponent& blackboard,
                                                     BlackboardKey changed) const noexcept {
    const ObjectHandle brain = blackboard.Brain();
    if (brain.IsNull() || !blackboard.HasWorld()) {
        return BlackboardNotificationResult::RemoveObserver;
    }

    auto handled = blackboard.GetWorld().With<BehaviorTreeComponent>(
        brain, [&](BehaviorTreeComponent& owner) noexcept {
            return OnBlackboardKeyValueChange(owner, changed);
        });
    return handled ? handled.Value() : BlackboardNotificationResult::RemoveObserver;
}

} // namespace rocks
