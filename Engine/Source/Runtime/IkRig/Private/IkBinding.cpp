#include "IkBinding.h"

namespace rocks {

const char* DescribeIkBindIssue(IkBindIssue issue) noexcept {
    switch (issue) {
    case IkBindIssue::None:
        return "no problem";
    case IkBindIssue::MissingBone:
        return "the bone is not in the mesh";
    case IkBindIssue::NotAnAncestor:
        return "the start bone is not above the end bone";
    case IkBindIssue::ChainTooShort:
        return "the chain has too few bones";
    case IkBindIssue::MissingGoal:
        return "the goal is not in the IK rig";
    case IkBindIssue::VirtualBone:
        return "a virtual bone can't be moved";
    case IkBindIssue::ExcludedBone:
        return "the bone is excluded";
    case IkBindIssue::BoneNotInChain:
        return "the bone is not in the chain";
    case IkBindIssue::InvalidSetting:
        return "a setting is not finite";
    case IkBindIssue::GoalWithoutBone:
        return "the bone of the goal is not in the mesh";
    }

    return "unknown problem";
}

} // namespace rocks

namespace rocks::ik_detail {

int32 FindMovableBone(const IkBindContext& context, Name name, IkBindReport& report) noexcept {
    const int32 bone = context.hierarchy.FindBone(name);
    if (bone < 0) {
        report = {IkBindIssue::MissingBone, name};
        return -1;
    }

    if (context.hierarchy.IsVirtual(static_cast<uint32>(bone))) {
        report = {IkBindIssue::VirtualBone, name};
        return -1;
    }

    return bone;
}

int32 FindGoal(const IkBindContext& context, Name name, IkBindReport& report) noexcept {
    for (usize index = 0; index < context.goals.Size() && name != Name{}; ++index) {
        if (context.goals[index].goal == name) {
            return static_cast<int32>(index);
        }
    }

    report = {IkBindIssue::MissingGoal, name};
    return -1;
}

Result<bool> GatherChain(const IkBindContext& context, Name start, Name end, usize minimumBones,
                         Array<uint32>& out, IkBindReport& report) noexcept {
    out.Clear();
    const int32 first = FindMovableBone(context, start, report);
    const int32 last = first < 0 ? -1 : FindMovableBone(context, end, report);
    if (last < 0) {
        return Result<bool>::Success(false);
    }

    const IkHierarchy& hierarchy = context.hierarchy;
    if (!hierarchy.IsAncestorOrSelf(static_cast<uint32>(first), static_cast<uint32>(last))) {
        report = {IkBindIssue::NotAnAncestor, start};
        return Result<bool>::Success(false);
    }

    if (auto gathered =
            hierarchy.GatherPath(static_cast<uint32>(first), static_cast<uint32>(last), out);
        !gathered) {
        return Result<bool>::Failure(gathered.Error());
    }

    if (out.Size() < minimumBones) {
        report = {IkBindIssue::ChainTooShort, end};
        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::ik_detail
