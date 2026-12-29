#include <PoseRetarget/RetargetGoalBindContext.h>

namespace rocks {

void RetargetGoalBindContext::Report(RetargetBindIssue::Kind kind, Name name) noexcept {
    RetargetBindIssue issue;
    issue.kind = kind;
    issue.name = name;
    issue.goalStep = goalStep_;
    context_.Report(issue);
}

int32 RetargetGoalBindContext::FindBone(Name name, bool reports) noexcept {
    const IkHierarchy& hierarchy = Target().Hierarchy();
    const int32 bone = hierarchy.FindBone(name);
    const bool isVirtual = bone >= 0 && hierarchy.IsVirtual(static_cast<uint32>(bone));
    if (bone >= 0 && !isVirtual) {
        return bone;
    }

    if (reports) {
        Report(isVirtual ? RetargetBindIssue::Kind::VirtualBone
                         : RetargetBindIssue::Kind::MissingBone,
               name);
    }

    return -1;
}

} // namespace rocks
