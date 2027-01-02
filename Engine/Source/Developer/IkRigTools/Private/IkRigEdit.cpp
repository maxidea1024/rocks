#include "ItemNames.h"

#include <Base/Compiler.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRig.generated.h>
#include <IkRigTools/IkRigEdit.h>

// rig의 목표를 고치는 일이다(Docs/Design/IkRig 6.4절).

namespace rocks {
namespace {

bool IsGoalNameCharacter(char character, bool isFirst) noexcept {
    const bool isLetter =
        (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
    const bool isDigit = character >= '0' && character <= '9';
    return isLetter || (isDigit && !isFirst) || character == '_' || character == '-' ||
           character == '.';
}

// from을 적은 사슬이 to를 적게 한다.
void ReplaceChainGoal(IkRig& rig, Name from, Name to) noexcept {
    for (IkRigChain& chain : rig.chains) {
        if (chain.goal == from) {
            chain.goal = to;
        }
    }
}

} // namespace

Result<Name> ChooseIkGoalName(const IkRig& rig, StringView text, NamePool& names,
                              usize ignored) noexcept {
    Allocator& allocator = rig.goals.GetAllocator();
    StringBuilder<ik_rig_edit_detail::ItemNameBytes> cleaned(allocator);
    const StringView kept = text.LeftBytesAtCodePoint(MaxIkGoalNameBytes);
    for (const char character : kept) {
        // UTF-8의 글자 하나는 byte마다 `_`가 된다.
        const bool isAllowed = IsGoalNameCharacter(character, cleaned.IsEmpty());
        if (auto added = cleaned.TryAppendAscii(isAllowed ? character : '_'); !added) {
            return Result<Name>::Failure(added.Error());
        }
    }

    return ik_rig_edit_detail::ChooseUniqueName(rig.goals.View(), cleaned.View(), ignored, names,
                                                allocator);
}

bool OwnsIkGoalName(const IkRig& rig, usize goal) noexcept {
    if (goal >= rig.goals.Size() || rig.goals[goal].name.IsNone()) {
        return false;
    }

    for (usize index = 0; index < goal; ++index) {
        if (rig.goals[index].name == rig.goals[goal].name) {
            return false;
        }
    }

    return true;
}

Result<Name> AddIkRigGoal(IkRig& rig, StringView name, Name bone, NamePool& names) noexcept {
    auto chosen = ChooseIkGoalName(rig, name, names);
    if (!chosen) {
        return chosen;
    }

    IkRigGoal added;
    added.name = chosen.Value();
    added.bone = bone;
    if (auto pushed = rig.goals.TryPushBack(added); !pushed) {
        return Result<Name>::Failure(pushed.Error());
    }

    return chosen;
}

bool RenameIkRigGoal(IkRig& rig, usize goal, Name to) noexcept {
    if (goal >= rig.goals.Size()) {
        return false;
    }

    const Name from = rig.goals[goal].name;
    if (ik_rig_edit_detail::IsSameText(from, to)) {
        return false;
    }

    if (OwnsIkGoalName(rig, goal)) {
        ReplaceChainGoal(rig, from, to);
    }

    rig.goals[goal].name = to;
    return true;
}

bool SetIkRigGoalBone(IkRig& rig, usize goal, Name bone) noexcept {
    if (goal >= rig.goals.Size() || rig.goals[goal].bone == bone) {
        return false;
    }

    rig.goals[goal].bone = bone;
#if ROCKS_WITH_EDITOR_DATA
    rig.goals[goal].preview.positionOffset = Vec3d::Zero();
    rig.goals[goal].preview.rotationOffset = Quatd::Identity();
#endif
    return true;
}

bool RemoveIkRigGoal(IkRig& rig, usize goal) noexcept {
    if (goal >= rig.goals.Size()) {
        return false;
    }

    if (OwnsIkGoalName(rig, goal)) {
        ReplaceChainGoal(rig, rig.goals[goal].name, Name{});
    }

    (void)rig.goals.TryRemoveAt(goal);
    return true;
}

Result<bool> SetIkRigBoneExcluded(IkRig& rig, Name bone, bool isExcluded) noexcept {
    if (bone.IsNone()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // 겹쳐 적힌 것이 있을 수 있으므로 모두 지운다.
    bool isFound = false;
    for (usize index = rig.excludedBones.Size(); index > 0; --index) {
        if (rig.excludedBones[index - 1] != bone) {
            continue;
        }

        isFound = true;
        if (!isExcluded) {
            (void)rig.excludedBones.TryRemoveAt(index - 1);
        }
    }

    if (isFound == isExcluded) {
        return Result<bool>::Success(false);
    }

    if (isExcluded) {
        if (auto added = rig.excludedBones.TryPushBack(bone); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks
