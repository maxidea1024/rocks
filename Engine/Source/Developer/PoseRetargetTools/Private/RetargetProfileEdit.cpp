#include "NamedItems.h"

#include <Core/Move.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/RetargetOverride.generated.h>
#include <PoseRetarget/RetargetProfile.generated.h>
#include <PoseRetargetTools/RetargetProfileEdit.h>

// 리타깃 프로필을 고치는 일이다(Docs/Design/PoseRetarget 7.13절).
namespace rocks {
namespace {

using retarget_edit_detail::CheckNewName;
using retarget_edit_detail::ChooseItemName;
using retarget_edit_detail::FindNamed;

Result<RetargetOverride> CopyOverride(const RetargetOverride& from, Allocator& allocator) noexcept {
    RetargetOverride made(allocator);
    made.step = from.step;
    made.chain = from.chain;
    made.curve = from.curve;
    made.gameValue = from.gameValue;
    auto copied = made.field.TryAssign(from.field.View());
    copied = copied ? made.value.TryAssign(from.value.View()) : Move(copied);
    return copied ? Result<RetargetOverride>::Success(Move(made))
                  : Result<RetargetOverride>::Failure(copied.Error());
}

Result<RetargetProfile> CopyProfile(const RetargetProfile& from, Allocator& allocator) noexcept {
    RetargetProfile made(allocator);
    made.parent = from.parent;
    made.changesSourcePose = from.changesSourcePose;
    made.sourcePose = from.sourcePose;
    made.changesTargetPose = from.changesTargetPose;
    made.targetPose = from.targetPose;
    for (const RetargetOverride& change : from.overrides) {
        auto copied = CopyOverride(change, allocator);
        if (!copied) {
            return Result<RetargetProfile>::Failure(copied.Error());
        }

        if (auto added = made.overrides.TryPushBack(Move(copied.Value())); !added) {
            return Result<RetargetProfile>::Failure(added.Error());
        }
    }

    return Result<RetargetProfile>::Success(Move(made));
}

// 이름이 겹친 프로필은 앞의 것만 자식을 갖는다.
bool OwnsProfileName(const Array<RetargetProfile>& profiles, usize profile) noexcept {
    return FindNamed(profiles, profiles[profile].name) == profile;
}

} // namespace

Result<Name> AddRetargetProfile(PoseRetarget& retarget, StringView name, Name parent,
                                NamePool& names) noexcept {
    Array<RetargetProfile>& profiles = retarget.profiles;
    if (!parent.IsNone() && FindNamed(profiles, parent) == IndexNone) {
        return Result<Name>::Failure(ErrorCode::NotFound);
    }

    auto chosen = ChooseItemName(profiles, name, names);
    if (!chosen) {
        return chosen;
    }

    RetargetProfile made(profiles.GetAllocator());
    made.name = chosen.Value();
    made.parent = parent;
    auto added = profiles.TryPushBack(Move(made));
    return added ? Move(chosen) : Result<Name>::Failure(added.Error());
}

Result<Name> DuplicateRetargetProfile(PoseRetarget& retarget, usize profile,
                                      NamePool& names) noexcept {
    Array<RetargetProfile>& profiles = retarget.profiles;
    if (profile >= profiles.Size()) {
        return Result<Name>::Failure(ErrorCode::NotFound);
    }

    auto text = names.Acquire(profiles[profile].name);
    if (!text) {
        return Result<Name>::Failure(text.Error());
    }

    auto chosen = ChooseItemName(profiles, text.Value().View(), names);
    if (!chosen) {
        return chosen;
    }

    auto made = CopyProfile(profiles[profile], profiles.GetAllocator());
    if (!made) {
        return Result<Name>::Failure(made.Error());
    }

    made.Value().name = chosen.Value();
    auto added = profiles.TryInsert(Move(made.Value()), profile + 1);
    return added ? Move(chosen) : Result<Name>::Failure(added.Error());
}

Result<void> RenameRetargetProfile(PoseRetarget& retarget, usize profile, Name to) noexcept {
    Array<RetargetProfile>& profiles = retarget.profiles;
    if (auto checked = CheckNewName(profiles, profile, to); !checked) {
        return checked;
    }

    const Name from = profiles[profile].name;
    const bool hasChildren = OwnsProfileName(profiles, profile);
    profiles[profile].name = to;
    for (RetargetProfile& child : profiles) {
        if (hasChildren && child.parent == from) {
            child.parent = to;
        }
    }

    return Result<void>::Success();
}

bool CanParentRetargetProfile(const PoseRetarget& retarget, usize profile, Name parent) noexcept {
    const Array<RetargetProfile>& profiles = retarget.profiles;
    if (profile >= profiles.Size()) {
        return false;
    }

    // 에셋에 이미 도는 부모가 있어도 끝난다.
    Name above = parent;
    for (usize steps = 0; steps <= profiles.Size(); ++steps) {
        if (above.IsNone()) {
            return true;
        }

        const usize found = FindNamed(profiles, above);
        // 없는 부모는 처음 것만 막는다. 위쪽의 잘못은 이 프로필이 만든 것이 아니다.
        if (found == IndexNone) {
            return steps > 0;
        }

        if (found == profile || profiles[found].name == profiles[profile].name) {
            return false;
        }

        above = profiles[found].parent;
    }

    return false;
}

Result<bool> MoveRetargetProfile(PoseRetarget& retarget, usize profile, Name parent,
                                 usize before) noexcept {
    Array<RetargetProfile>& profiles = retarget.profiles;
    if (profile >= profiles.Size()) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    if (!CanParentRetargetProfile(retarget, profile, parent)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    bool isChanged = profiles[profile].parent != parent;
    profiles[profile].parent = parent;
    const usize wanted = before < profiles.Size() ? before : profiles.Size();
    const usize last = wanted > profile ? wanted - 1 : wanted;
    // 이웃과 하나씩 바꾼다. 메모리를 얻지 않아 실패하지 않는다.
    while (profile != last) {
        const usize next = profile < last ? profile + 1 : profile - 1;
        RetargetProfile moved = Move(profiles[profile]);
        profiles[profile] = Move(profiles[next]);
        profiles[next] = Move(moved);
        profile = next;
        isChanged = true;
    }

    return Result<bool>::Success(isChanged);
}

bool RemoveRetargetProfile(PoseRetarget& retarget, usize profile) noexcept {
    Array<RetargetProfile>& profiles = retarget.profiles;
    if (profile >= profiles.Size()) {
        return false;
    }

    const Name removed = profiles[profile].name;
    const Name above = profiles[profile].parent;
    (void)profiles.TryRemoveAt(profile);
    // 이름이 겹친 프로필이 남았으면 자식은 그것의 것이다.
    if (FindNamed(profiles, removed) != IndexNone) {
        return true;
    }

    for (RetargetProfile& child : profiles) {
        if (!removed.IsNone() && child.parent == removed) {
            child.parent = above == child.name ? Name{} : above;
        }
    }

    return true;
}

} // namespace rocks
