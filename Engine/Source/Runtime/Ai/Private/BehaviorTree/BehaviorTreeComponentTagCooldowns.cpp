#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Core/Math/MathUtility.h>
#include <World/World.h>

// behavior tree 태그 cooldown 표다(UE UBehaviorTreeComponent::CooldownTagsMap·
// GetTagCooldownEndTime·AddCooldownTagDuration — Docs/Design/AiRuntime 8.19절, AID44).
namespace rocks {

double BehaviorTreeComponent::TagCooldownEndTime(const tags::Tag& tag) const noexcept {
    for (const TagCooldownEntry& entry : tagCooldowns_) {
        if (entry.tag == tag.id) {
            return entry.endTime;
        }
    }

    return 0.0;
}

Result<void> BehaviorTreeComponent::AddCooldownTagDuration(const tags::Tag& tag, float duration,
                                                           bool addToExisting) noexcept {
    if (!math::IsFinite(duration)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (tag.id == Guid{}) {
        return Result<void>::Success();
    }

    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const double now = GetWorld().Clock().GameTimeSeconds();
    for (TagCooldownEntry& entry : tagCooldowns_) {
        if (entry.tag != tag.id) {
            continue;
        }

        // UE: 더하기면 지금 끝 시각에 더하고, 아니면 새 끝 시각으로 덮는다.
        entry.endTime = addToExisting ? entry.endTime + duration : now + duration;
        return Result<void>::Success();
    }

    return tagCooldowns_.TryPushBack(TagCooldownEntry{tag.id, now + duration});
}

} // namespace rocks
