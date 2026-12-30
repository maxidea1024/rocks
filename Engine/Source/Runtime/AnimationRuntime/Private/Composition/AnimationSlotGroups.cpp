#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/Composition/AnimationSlotGroups.h>
#include <Core/Text/NamePool.h>

namespace rocks {

Result<void> ReadAnimationSlotGroups(const Skeleton& skeleton, NamePool& names,
                                     Array<AnimationSlotGroupMember>& out) noexcept {
    for (const AnimationSlotGroup& group : skeleton.slotGroups) {
        for (const Name slot : group.slots) {
            if (auto pushed = out.TryPushBack({slot, group.name}); !pushed) {
                return pushed;
            }
        }
    }

    auto slot = names.TryIntern(DefaultAnimationSlotName);
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    if (FindAnimationSlotGroupName(out.View(), slot.Value()) != nullptr) {
        return Result<void>::Success();
    }

    auto group = names.TryIntern(DefaultAnimationSlotGroupName);
    return group ? out.TryPushBack({slot.Value(), group.Value()})
                 : Result<void>::Failure(group.Error());
}

const Name* FindAnimationSlotGroupName(Span<const AnimationSlotGroupMember> slots,
                                       Name slot) noexcept {
    for (const AnimationSlotGroupMember& member : slots) {
        if (member.slot == slot) {
            return &member.group;
        }
    }

    return nullptr;
}

} // namespace rocks
