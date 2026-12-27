#include <PoseRetarget/RetargetBindContext.h>

namespace rocks {

const char* DescribeRetargetBindIssue(RetargetBindIssue::Kind kind) noexcept {
    switch (kind) {
    case RetargetBindIssue::Kind::MissingBone:
        return "the bone is not in the mesh";
    case RetargetBindIssue::Kind::NotAnAncestor:
        return "the start bone of the chain is not an ancestor of its end bone";
    case RetargetBindIssue::Kind::VirtualBone:
        return "a virtual bone cannot be moved";
    case RetargetBindIssue::Kind::MissingChain:
        return "the chain is not in the rig";
    case RetargetBindIssue::Kind::SharedBone:
        return "the bone is in two chains, and the later one wins";
    case RetargetBindIssue::Kind::NoChains:
        return "no chain of the target is mapped to a chain of the source";
    case RetargetBindIssue::Kind::PelvisOnFloor:
        return "the pelvis of the retarget pose is on the floor, so its motion is not scaled";
    case RetargetBindIssue::Kind::InvalidSetting:
        return "a value is not finite or cannot be used";
    }

    return "";
}

void RetargetBindContext::Report(RetargetBindIssue::Kind kind, Name name,
                                 RetargetSide side) noexcept {
    RetargetBindIssue issue;
    issue.kind = kind;
    issue.side = side;
    issue.name = name;
    issue.step = step_;
    if (auto added = issues_.TryPushBack(issue); !added) {
        isOutOfMemory_ = true;
    }
}

int32 RetargetBindContext::FindBone(Name name, RetargetSide side) noexcept {
    const IkHierarchy& hierarchy = (side == RetargetSide::Source ? source_ : target_).Hierarchy();
    const int32 bone = hierarchy.FindBone(name);
    if (bone < 0) {
        Report(RetargetBindIssue::Kind::MissingBone, name, side);
        return -1;
    }

    if (side == RetargetSide::Target && hierarchy.IsVirtual(static_cast<uint32>(bone))) {
        Report(RetargetBindIssue::Kind::VirtualBone, name, side);
        return -1;
    }

    return bone;
}

} // namespace rocks
