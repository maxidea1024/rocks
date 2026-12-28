#include "PoseRetargetRead.h"
#include "RetargetProfileSet.h"

#include <Core/Assert.h>

namespace rocks {

uint32 RetargetProfileSet::Find(Span<const RetargetProfile> profiles, Name name) noexcept {
    for (usize index = 0; index < profiles.Size(); ++index) {
        if (profiles[index].name == name && name != Name{}) {
            return static_cast<uint32>(index);
        }
    }

    return NoProfile;
}

Result<void> RetargetProfileSet::Activate(uint32 profile) noexcept {
    const Span<const RetargetProfile> profiles = retarget_.profiles.View();
    // 켠 것의 parent는 모두 켜져 있다. 돌아오는 parent는 거기서 멈춘다.
    Array<uint32> chain(active_.GetAllocator());
    uint32 next = profile;
    while (next != NoProfile && !IsActive(next)) {
        bool isRepeated = false;
        for (const uint32 before : chain) {
            isRepeated = isRepeated || before == next;
        }

        if (isRepeated) {
            break;
        }

        if (auto added = chain.TryPushBack(next); !added) {
            return added;
        }

        next = Find(profiles, profiles[next].parent);
    }

    for (usize index = chain.Size(); index-- > 0;) {
        if (auto added = active_.TryPushBack(chain[index]); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> RetargetProfileSet::ActivateDefaults() noexcept {
    for (usize index = 0; index < retarget_.profiles.Size(); ++index) {
        if (!retarget_.profiles[index].isActiveByDefault) {
            continue;
        }

        if (auto active = Activate(static_cast<uint32>(index)); !active) {
            return active;
        }
    }

    return Result<void>::Success();
}

Result<void> RetargetProfileSet::Restore(Span<const uint32> active) noexcept {
    ROCKS_ASSERT(active_.IsEmpty());
    return active_.TryAppend(active);
}

Name RetargetProfileSet::PoseName(RetargetSide side) const noexcept {
    const bool isSource = side == RetargetSide::Source;
    const Array<RetargetPose>& poses = isSource ? retarget_.sourcePoses : retarget_.targetPoses;
    Name used = isSource ? retarget_.sourcePose : retarget_.targetPose;
    for (const uint32 index : active_) {
        const RetargetProfile& profile = retarget_.profiles[index];
        const Name pose = isSource ? profile.sourcePose : profile.targetPose;
        const bool isKnown =
            pose == Name{} || retarget_detail::FindRetargetPose(poses, pose) != nullptr;
        if ((isSource ? profile.changesSourcePose : profile.changesTargetPose) && isKnown) {
            used = pose;
        }
    }

    return used;
}

bool RetargetProfileSet::HasOverrides(Name step) const noexcept {
    for (const uint32 profile : active_) {
        if (HasOverrides(profile, step)) {
            return true;
        }
    }

    return false;
}

bool RetargetProfileSet::HasOverrides(uint32 profile, Name step) const noexcept {
    for (const RetargetOverride& change : retarget_.profiles[profile].overrides) {
        if (change.step == step && step != Name{}) {
            return true;
        }
    }

    return false;
}

Result<void> RetargetProfileSet::MakeCopy(RetargetStepCopy& copy, ObjectHandle step, Name name,
                                          const RetargetDrivenFieldList& drivable) const noexcept {
    if (auto made = copy.Make(asset_, step, drivable); !made) {
        return made;
    }

    for (const uint32 profile : active_) {
        auto applied = Apply(copy, profile, name, [](usize, RetargetStepCopy::Problem) noexcept {});
        if (!applied) {
            return applied;
        }
    }

    return Result<void>::Success();
}

bool RetargetProfileSet::IsActive(uint32 profile) const noexcept {
    for (const uint32 one : active_) {
        if (one == profile) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
