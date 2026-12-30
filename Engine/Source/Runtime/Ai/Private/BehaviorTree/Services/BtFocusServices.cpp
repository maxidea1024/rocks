#include "../../AiLog.h"
#include "../BtNodeText.h"
#include "../BtSpatialRules.h"
#include "BtRuntimeDefaultFocus.h"

#include <Ai/AiTypes.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Services/BtServiceDefaultFocus.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Core/Move.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/AiFocusPriority.h>
#include <Gameplay/Controller.generated.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

// 기본 focus service다(UE UBTService_DefaultFocus — Docs/Design/AiRuntime 8.13절).
namespace rocks {

BtServiceDefaultFocus::BtServiceDefaultFocus(Allocator& allocator) noexcept
    : BtServiceBlackboardBase(allocator), focusPriority_(AiFocusPriority::Default) {
    (void)nodeName.TryAssign("Set default focus");
    (void)blackboardKey.AddObjectFilter(TypeIdOf<Actor>());
    (void)blackboardKey.AddVectorFilter();
}

Result<UniquePtr<BtRuntimeNode>>
BtServiceDefaultFocus::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    BlackboardKeySelector resolved(context.NodeAllocator());
    if (auto selected = context.ResolveKeySelector(blackboardKey, resolved); !selected) {
        return Created::Failure(selected.Error());
    }

    // UE "Set default focus to %s"(Object·Vector가 아니면 invalid).
    const BlackboardKeyKind kind = resolved.SelectedKeyKind();
    const bool usable = resolved.SelectedKeyId() != InvalidBlackboardKey &&
                        (kind == BlackboardKeyKind::Object || kind == BlackboardKeyKind::Vector);
    String description(context.NodeAllocator());
    auto described = description.TryAppend("Set default focus to ");
    if (described) {
        described = usable ? bt_text::AppendSelectorName(context, resolved, description)
                           : description.TryAppend("invalid");
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeDefaultFocus>(usable ? resolved.SelectedKeyId()
                                                          : InvalidBlackboardKey,
                                                   kind, focusPriority_, Move(description));
}

BtRuntimeDefaultFocus::BtRuntimeDefaultFocus(BlackboardKey key, BlackboardKeyKind kind,
                                             uint8 priority, String description) noexcept
    : key_(key), kind_(kind), priority_(priority), description_(Move(description)) {
    // UE: TickNode·OnSearchStart를 덮지 않고 bTickIntervals = false다.
    notifyTick_ = false;
    tickIntervals_ = false;
    notifyOnSearch_ = false;
    notifyBecomeRelevant_ = true;
    notifyCeaseRelevant_ = true;
}

void BtRuntimeDefaultFocus::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                             BtMemoryInit reason) const noexcept {
    (void)owner;
    BtFocusMemory& state = BtNodeMemory<BtFocusMemory>::Initialize(memory, reason);
    if (reason == BtMemoryInit::Initialize) {
        state.Reset();
    }
}

void BtRuntimeDefaultFocus::ApplyFocus(BehaviorTreeComponent& owner,
                                       const BlackboardComponent& blackboard,
                                       BtFocusMemory& state) const noexcept {
    World& world = owner.GetWorld();
    ObjectHandle actor;
    Optional<Vec3d> location;
    if (kind_ == BlackboardKeyKind::Object) {
        const ObjectHandle object = blackboard.GetValueAsObject(key_);
        if (bt_spatial::LiveActorLocation(world, object).HasValue()) {
            actor = object;
        }
    } else {
        // 무효 위치는 두지 않는다(SetFocalPoint가 거부한다 — 8.14절 7).
        const Vec3d at = blackboard.GetValueAsVector(key_);
        if (IsValidAiLocation(at)) {
            location = at;
        }
    }

    if (actor.IsNull() && !location.HasValue()) {
        return;
    }

    auto focused = world.With<rocks::AiController>(
        owner.AiOwner(), [&](rocks::AiController& controller) noexcept {
            if (!actor.IsNull()) {
                state.focusActorSet = actor;
                state.actorSet = true;
                return controller.SetFocus(actor, priority_);
            }

            state.focusLocationSet = location.Value();
            return controller.SetFocalPoint(location.Value(), priority_);
        });
    if (!focused) {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Asset}) service ({Node}) could not set the AI focus: "
                     "{Error}",
                     OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(focused.Error()));
        state.Reset();
    }
}

void BtRuntimeDefaultFocus::OnBecomeRelevant(BehaviorTreeComponent& owner,
                                             uint8* memory) const noexcept {
    // UE OnBecomeRelevant.
    BtFocusMemory& state = BtNodeMemory<BtFocusMemory>::Get(memory);
    state.Reset();
    if (owner.AiOwner().IsNull() || key_ == InvalidBlackboardKey) {
        return;
    }

    auto applied = owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        ApplyFocus(owner, blackboard, state);
        auto registered = blackboard.RegisterObserver(
            key_, this,
            BlackboardObserver::CreateRaw(this, &BtRuntimeDefaultFocus::HandleBlackboardChange));
        if (!registered) {
            Log::Error(LogBehaviorTree,
                       "Behavior tree ({Asset}) service ({Node}) could not observe blackboard "
                       "key ({Key}): {Error}",
                       OwnerTemplate().AssetName(), NodeName(), static_cast<uint32>(key_),
                       ErrorCodeName(registered.Error()));
        }
    });
    (void)applied;
}

void BtRuntimeDefaultFocus::OnCeaseRelevant(BehaviorTreeComponent& owner,
                                            uint8* memory) const noexcept {
    // UE OnCeaseRelevant: 자기가 둔 focus가 그대로면 지우고 관찰을 푼다.
    const BtFocusMemory& state = BtNodeMemory<BtFocusMemory>::Get(memory);
    if (!owner.AiOwner().IsNull()) {
        auto cleared = owner.GetWorld().With<rocks::AiController>(
            owner.AiOwner(), [&](rocks::AiController& controller) noexcept {
                bool same = false;
                if (state.actorSet) {
                    same = controller.FocusActorForPriority(priority_) == state.focusActorSet;
                } else {
                    const Optional<Vec3d> focal = controller.FocalPointForPriority(priority_);
                    same = focal.HasValue() && focal.Value() == state.focusLocationSet;
                }

                if (same) {
                    controller.ClearFocus(priority_);
                }
            });
        (void)cleared;
    }

    (void)owner.WithBlackboard([this](BlackboardComponent& blackboard) noexcept {
        blackboard.UnregisterObserversFrom(this);
    });
}

BlackboardNotificationResult
BtRuntimeDefaultFocus::HandleBlackboardChange(const BlackboardComponent& blackboard,
                                              BlackboardKey changed) const noexcept {
    // UE OnBlackboardKeyValueChange: focus를 지우고 새 값으로 다시 둔다.
    (void)changed;
    const ObjectHandle brain = blackboard.Brain();
    if (brain.IsNull() || !blackboard.HasWorld()) {
        return BlackboardNotificationResult::ContinueObserving;
    }

    auto handled = blackboard.GetWorld().With<BehaviorTreeComponent>(
        brain, [&](BehaviorTreeComponent& owner) noexcept {
            if (owner.AiOwner().IsNull()) {
                return;
            }

            uint8* memory = owner.NodeMemory(*this, owner.FindInstanceContainingNode(*this));
            if (memory == nullptr) {
                return;
            }

            BtFocusMemory& state = BtNodeMemory<BtFocusMemory>::Get(memory);
            state.Reset();
            auto cleared = owner.GetWorld().With<rocks::AiController>(
                owner.AiOwner(), [this](rocks::AiController& controller) noexcept {
                    controller.ClearFocus(priority_);
                });
            (void)cleared;
            ApplyFocus(owner, blackboard, state);
        });
    (void)handled;
    return BlackboardNotificationResult::ContinueObserving;
}

Result<void> BtRuntimeDefaultFocus::StaticDescription(String& out) const noexcept {
    return out.TryAppend(description_.View());
}

} // namespace rocks
