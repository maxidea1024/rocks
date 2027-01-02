#include "NamedItems.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/RetargetBoneRotation.generated.h>
#include <PoseRetarget/RetargetPose.generated.h>
#include <PoseRetargetTools/RetargetPoseEdit.h>

// 리타깃 pose를 고치는 일이다(Docs/Design/PoseRetarget 7.3절).
namespace rocks {
namespace {

// 이보다 적게 돌린 회전은 적지 않는다(라디안, 0.05도). 기즈모를 제자리로 돌려놓으면 줄이 사라진다.
constexpr double LeastPoseAngle = 0.05 * math::Pi<double> / 180.0;

usize FindRotation(const RetargetPose& pose, Name bone) noexcept {
    for (usize index = 0; index < pose.rotations.Size(); ++index) {
        if (pose.rotations[index].bone == bone) {
            return index;
        }
    }

    return IndexNone;
}

// 뼈대의 차례다. 뼈대에 없는 본은 IndexNone이라 가장 뒤다.
usize OrderOf(Span<const Name> boneOrder, Name bone) noexcept {
    for (usize index = 0; index < boneOrder.Size(); ++index) {
        if (boneOrder[index] == bone) {
            return index;
        }
    }

    return IndexNone;
}

// made를 끝에 더하고 고른다. 이름은 이미 겹치지 않는 것이다.
Result<Name> SelectNewPose(PoseRetarget& retarget, RetargetSide side,
                           RetargetPose&& made) noexcept {
    const Name name = made.name;
    if (auto added = RetargetPosesOf(retarget, side).TryPushBack(Move(made)); !added) {
        return Result<Name>::Failure(added.Error());
    }

    SelectedRetargetPose(retarget, side) = name;
    return Result<Name>::Success(name);
}

} // namespace

Array<RetargetPose>& RetargetPosesOf(PoseRetarget& retarget, RetargetSide side) noexcept {
    return side == RetargetSide::Source ? retarget.sourcePoses : retarget.targetPoses;
}

const Array<RetargetPose>& RetargetPosesOf(const PoseRetarget& retarget,
                                           RetargetSide side) noexcept {
    return side == RetargetSide::Source ? retarget.sourcePoses : retarget.targetPoses;
}

Name& SelectedRetargetPose(PoseRetarget& retarget, RetargetSide side) noexcept {
    return side == RetargetSide::Source ? retarget.sourcePose : retarget.targetPose;
}

Name SelectedRetargetPose(const PoseRetarget& retarget, RetargetSide side) noexcept {
    return side == RetargetSide::Source ? retarget.sourcePose : retarget.targetPose;
}

RetargetPose* FindRetargetPose(PoseRetarget& retarget, RetargetSide side, Name name) noexcept {
    Array<RetargetPose>& poses = RetargetPosesOf(retarget, side);
    const usize index = retarget_edit_detail::FindNamed(poses, name);
    return index == IndexNone ? nullptr : &poses[index];
}

const RetargetPose* FindRetargetPose(const PoseRetarget& retarget, RetargetSide side,
                                     Name name) noexcept {
    const Array<RetargetPose>& poses = RetargetPosesOf(retarget, side);
    const usize index = retarget_edit_detail::FindNamed(poses, name);
    return index == IndexNone ? nullptr : &poses[index];
}

Result<Name> AddRetargetPose(PoseRetarget& retarget, RetargetSide side, StringView name,
                             NamePool& names) noexcept {
    return DuplicateRetargetPose(retarget, side, Name{}, name, names);
}

Result<Name> DuplicateRetargetPose(PoseRetarget& retarget, RetargetSide side, Name from,
                                   StringView name, NamePool& names) noexcept {
    Array<RetargetPose>& poses = RetargetPosesOf(retarget, side);
    RetargetPose made(poses.GetAllocator());
    if (!from.IsNone()) {
        const RetargetPose* const source = FindRetargetPose(retarget, side, from);
        if (source == nullptr) {
            return Result<Name>::Failure(ErrorCode::NotFound);
        }

        made.pelvisOffset = source->pelvisOffset;
        if (auto copied = made.rotations.TryAppend(source->rotations.View()); !copied) {
            return Result<Name>::Failure(copied.Error());
        }
    }

    auto chosen = retarget_edit_detail::ChooseItemName(poses, name, names);
    if (!chosen) {
        return chosen;
    }

    made.name = chosen.Value();
    return SelectNewPose(retarget, side, Move(made));
}

Result<Name> EditableRetargetPose(PoseRetarget& retarget, RetargetSide side,
                                  NamePool& names) noexcept {
    const Name selected = SelectedRetargetPose(retarget, side);
    return FindRetargetPose(retarget, side, selected) != nullptr
               ? Result<Name>::Success(selected)
               : AddRetargetPose(retarget, side, DefaultRetargetPoseName, names);
}

bool RemoveRetargetPose(PoseRetarget& retarget, RetargetSide side, Name name) noexcept {
    Array<RetargetPose>& poses = RetargetPosesOf(retarget, side);
    const usize index = retarget_edit_detail::FindNamed(poses, name);
    if (index == IndexNone) {
        return false;
    }

    (void)poses.TryRemoveAt(index);
    // 이름이 겹친 pose가 남았으면 그것을 계속 고른다.
    Name& selected = SelectedRetargetPose(retarget, side);
    if (selected == name && FindRetargetPose(retarget, side, name) == nullptr) {
        selected = Name{};
    }

    return true;
}

bool ResetRetargetPose(PoseRetarget& retarget, RetargetSide side, Name pose, Span<const Name> bones,
                       Name pelvis) noexcept {
    RetargetPose* const edited = FindRetargetPose(retarget, side, pose);
    if (edited == nullptr) {
        return false;
    }

    bool isChanged = false;
    for (usize index = edited->rotations.Size(); index-- > 0;) {
        if (bones.IsEmpty() || OrderOf(bones, edited->rotations[index].bone) != IndexNone) {
            (void)edited->rotations.TryRemoveAt(index);
            isChanged = true;
        }
    }

    const bool hasPelvis =
        bones.IsEmpty() || (!pelvis.IsNone() && OrderOf(bones, pelvis) != IndexNone);
    if (hasPelvis && edited->pelvisOffset != Vec3::Zero()) {
        edited->pelvisOffset = Vec3::Zero();
        isChanged = true;
    }

    return isChanged;
}

Result<bool> SetRetargetBoneRotation(PoseRetarget& retarget, RetargetSide side, Name pose,
                                     Name bone, const Quatd& rotation,
                                     Span<const Name> boneOrder) noexcept {
    auto unit = rotation.TryNormalize();
    if (!unit || bone.IsNone()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    RetargetPose* const edited = FindRetargetPose(retarget, side, pose);
    if (edited == nullptr) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    Array<RetargetBoneRotation>& rotations = edited->rotations;
    const usize found = FindRotation(*edited, bone);
    if (AngularDistance(unit.Value(), Quatd::Identity()) < LeastPoseAngle) {
        if (found == IndexNone) {
            return Result<bool>::Success(false);
        }

        (void)rotations.TryRemoveAt(found);
        return Result<bool>::Success(true);
    }

    if (found != IndexNone) {
        const bool isChanged = rotations[found].rotation != unit.Value();
        rotations[found].rotation = unit.Value();
        return Result<bool>::Success(isChanged);
    }

    const usize order = OrderOf(boneOrder, bone);
    usize place = 0;
    while (place < rotations.Size() && OrderOf(boneOrder, rotations[place].bone) <= order) {
        ++place;
    }

    auto added = rotations.TryInsert(RetargetBoneRotation{bone, unit.Value()}, place);
    return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
}

Result<bool> SetRetargetPelvisOffset(PoseRetarget& retarget, RetargetSide side, Name pose,
                                     const Vec3& offset) noexcept {
    if (!offset.IsFinite()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    RetargetPose* const edited = FindRetargetPose(retarget, side, pose);
    if (edited == nullptr) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    const bool isChanged = edited->pelvisOffset != offset;
    edited->pelvisOffset = offset;
    return Result<bool>::Success(isChanged);
}

} // namespace rocks
