#include "SkeletonSlots.h"

#include "AssetAccess.h"
#include "OpenedRetarget.h"
#include "SkeletonEdit.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationTools/ChildAnimationComposition.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>

namespace rocks::clip_retarget {

namespace {

bool HasSlot(Span<const RetargetSlot> slots, Name slot) noexcept {
    for (const RetargetSlot& known : slots) {
        if (known.slot == slot) {
            return true;
        }
    }

    return false;
}

Result<void> AddMissingSlot(const Skeleton& source, const Skeleton& target, const NamePool& names,
                            Name slot, Array<RetargetSlot>& out) noexcept {
    auto existing = FindAnimationSlotGroup(target, names, slot);
    if (existing || HasSlot(out.View(), slot)) {
        return Result<void>::Success();
    }

    if (existing.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(existing.Error());
    }

    auto group = FindAnimationSlotGroup(source, names, slot);
    if (group) {
        return out.TryPushBack(RetargetSlot{slot, source.slotGroups[group.Value()].name});
    }

    // 원본 뼈대에도 없는 슬롯은 원본의 잘못이다. 새 컴포지션을 볼 때 알려진다.
    return group.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                : Result<void>::Failure(group.Error());
}

AnimationSlotGroup* FindGroup(Span<AnimationSlotGroup> groups, Name name) noexcept {
    for (AnimationSlotGroup& group : groups) {
        if (group.name == name) {
            return &group;
        }
    }

    return nullptr;
}

Result<void> CopyGroups(Span<const AnimationSlotGroup> groups,
                        Array<AnimationSlotGroup>& out) noexcept {
    for (const AnimationSlotGroup& group : groups) {
        AnimationSlotGroup copy(out.GetAllocator());
        copy.name = group.name;
        auto step = copy.slots.TryAppend(group.slots.View());
        if (step) {
            step = out.TryPushBack(Move(copy));
        }

        if (!step) {
            return step;
        }
    }

    return Result<void>::Success();
}

Result<void> AddSlot(const RetargetSlot& added, Array<AnimationSlotGroup>& groups) noexcept {
    if (AnimationSlotGroup* const group = FindGroup(groups.View(), added.group); group != nullptr) {
        return group->slots.TryPushBack(added.slot);
    }

    AnimationSlotGroup group(groups.GetAllocator());
    group.name = added.group;
    auto step = group.slots.TryPushBack(added.slot);
    return step ? groups.TryPushBack(Move(group)) : Move(step);
}

void Exchange(Array<AnimationSlotGroup>& left, Array<AnimationSlotGroup>& right) noexcept {
    Array<AnimationSlotGroup> kept = Move(left);
    left = Move(right);
    right = Move(kept);
}

} // namespace

Result<void> FindMissingSlots(EditorPackageSet& set, const OpenedRetarget& assets,
                              ObjectHandle composition, Array<RetargetSlot>& out) noexcept {
    const NamePool& names = *set.Registry().Names();
    const auto compare = [&](const AnimationComposition& value, const Skeleton& source,
                             const Skeleton& target) noexcept {
        for (const AnimationCompositionSlotTrack& track : value.slotTracks) {
            if (auto added = AddMissingSlot(source, target, names, track.slot, out); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };
    const auto read = [&](const AnimationComposition& value) noexcept {
        return ReadAsset<Skeleton>(
            set, assets.sourceSkeleton, [&](const Skeleton& source) noexcept {
                return ReadAsset<Skeleton>(set, assets.targetSkeleton,
                                           [&](const Skeleton& target) noexcept {
                                               return compare(value, source, target);
                                           });
            });
    };
    return ReadMergedAnimationComposition(
        set.Registry(), set.Access(), composition,
        AnimationCompositionReader::CreateLambda(
            [&read](const AnimationComposition& value) noexcept { return read(value); }));
}

Result<void> SaveMissingSlots(EditorPackageSet& set, const AssetDatabaseLock& lock,
                              const OpenedRetarget& assets, Span<const RetargetSlot> slots,
                              AssetDiagnostic* failure) noexcept {
    if (slots.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<AnimationSlotGroup> groups(set.Registry().ObjectAllocator());
    const auto add = [&](Skeleton& skeleton) noexcept {
        auto step = CopyGroups(skeleton.slotGroups.View(), groups);
        for (usize index = 0; step && index < slots.Size(); ++index) {
            step = AddSlot(slots[index], groups);
        }

        if (step) {
            Exchange(skeleton.slotGroups, groups);
        }

        return step;
    };
    const auto undo = [&](Skeleton& skeleton) noexcept { Exchange(skeleton.slotGroups, groups); };
    return SaveSkeletonEdit(set, lock, assets, add, undo, failure);
}

} // namespace rocks::clip_retarget
