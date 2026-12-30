#include "../../AiLog.h"
#include "../BtTagText.h"
#include "BtRuntimeMakeNoise.h"
#include "BtRuntimeSetTagCooldownTask.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Tasks/BtTaskMakeNoise.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetTagCooldown.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Core/Move.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// AI4c1 태그·소음 task다(UE BTTask_SetTagCooldown·_MakeNoise — Docs/Design/AiRuntime 8.19·8.20절).
namespace rocks {

// --- BtRuntimeSetTagCooldownTask ---

BtRuntimeSetTagCooldownTask::BtRuntimeSetTagCooldownTask(
    const tags::Tag& tag, const ValueOrBlackboardKeyFloat& duration,
    const ValueOrBlackboardKeyBool& addToExisting, String description) noexcept
    : tag_(tag), duration_(duration), addToExisting_(addToExisting),
      description_(Move(description)) {
}

BtNodeResult BtRuntimeSetTagCooldownTask::ExecuteTask(BehaviorTreeComponent& owner,
                                                      uint8* memory) const noexcept {
    (void)memory;
    auto added = owner.AddCooldownTagDuration(tag_, duration_.GetValue(owner),
                                              addToExisting_.GetValue(owner));
    if (!added) {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Asset}) task ({Node}) could not set the tag cooldown "
                     "({Error})",
                     OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(added.Error()));
        return BtNodeResult::Failed;
    }

    return BtNodeResult::Succeeded;
}

Result<void> BtRuntimeSetTagCooldownTask::StaticDescription(String& out) const noexcept {
    // UE "%s %s: %s s"(Super·태그·시간).
    auto base = BtRuntimeNode::StaticDescription(out);
    if (!base) {
        return base;
    }

    auto separated = out.TryAppend(" ");
    if (!separated) {
        return separated;
    }

    return out.TryAppend(description_.View());
}

BtTaskSetTagCooldown::BtTaskSetTagCooldown(Allocator& allocator) noexcept : BtTaskNode(allocator) {
    (void)nodeName.TryAssign("Set Tag Cooldown");
    cooldownDuration.defaultValue = 5.0f;
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskSetTagCooldown::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    ValueOrBlackboardKeyFloat duration = cooldownDuration;
    ValueOrBlackboardKeyBool addToExisting = addToExistingDuration;
    (void)duration.ResolveKey(context, "cooldownDuration");
    (void)addToExisting.ResolveKey(context, "addToExistingDuration");
    String description(context.NodeAllocator());
    auto described = bt_tag_text::AppendTagId(description, cooldownTag.id);
    if (described) {
        described = description.TryAppend(": ");
    }

    if (described) {
        described = duration.Describe(context, description);
    }

    if (described) {
        described = description.TryAppend(" s");
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeSetTagCooldownTask>(cooldownTag, duration, addToExisting,
                                                         Move(description));
}

// --- BtRuntimeMakeNoise ---

BtRuntimeMakeNoise::BtRuntimeMakeNoise(const ValueOrBlackboardKeyFloat& loudness) noexcept
    : loudness_(loudness) {
}

BtNodeResult BtRuntimeMakeNoise::ExecuteTask(BehaviorTreeComponent& owner,
                                             uint8* memory) const noexcept {
    (void)memory;
    // UE: owner의 Controller Pawn이 instigator로 소음을 낸다(Pawn이 없으면 Failed).
    const ObjectHandle controller = owner.AiOwner();
    if (controller.IsNull() || !owner.HasWorld()) {
        return BtNodeResult::Failed;
    }

    World& world = owner.GetWorld();
    auto pawn = world.With<rocks::Controller>(
        controller, [](rocks::Controller& value) noexcept { return value.PawnHandle(); });
    if (!pawn || pawn.Value().IsNull()) {
        return BtNodeResult::Failed;
    }

    const float loudness = loudness_.GetValue(owner);
    const ObjectHandle instigator = pawn.Value();
    auto made = world.With<Actor>(
        instigator, [&](Actor& value) noexcept { return value.MakeNoise(loudness, instigator); });
    if (!made) {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Asset}) task ({Node}) could not make noise ({Error})",
                     OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(made.Error()));
        return BtNodeResult::Failed;
    }

    return BtNodeResult::Succeeded;
}

BtTaskMakeNoise::BtTaskMakeNoise(Allocator& allocator) noexcept : BtTaskNode(allocator) {
    (void)nodeName.TryAssign("MakeNoise");
    loudness.defaultValue = 1.0f;
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskMakeNoise::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    ValueOrBlackboardKeyFloat value = loudness;
    (void)value.ResolveKey(context, "loudness");
    return context.MakeNode<BtRuntimeMakeNoise>(value);
}

} // namespace rocks
