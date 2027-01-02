#include "IkRigItemFollow.h"

#include "IkRigSelection.h"
#include "IkRigSnapshot.h"

namespace rocks::editor {

namespace ik_rig_item_follow {

bool Contains(Span<const Name> names, Name name) noexcept {
    for (const Name other : names) {
        if (other == name) {
            return true;
        }
    }

    return false;
}

bool HasSettings(const IkRigItem& item, const IkRigSnapshot& snapshot) noexcept {
    const IkRigSolverSnapshot* const solver = snapshot.FindSolver(item.solver);
    if (solver == nullptr) {
        return false;
    }

    return item.kind == IkRigItemKind::GoalSettings ? solver->goalSettings.Contains(item.name)
                                                    : solver->boneSettings.Contains(item.name);
}

} // namespace ik_rig_item_follow

Name FollowIkRigName(Name name, Span<const Name> before, Span<const Name> after) noexcept {
    using namespace ik_rig_item_follow;
    if (Contains(after, name)) {
        return name;
    }

    // 줄이 늘거나 줄었으면 자리가 같은 줄이라고 볼 수 없다.
    if (before.Size() != after.Size()) {
        return {};
    }

    for (usize index = 0; index < before.Size(); ++index) {
        if (before[index] == name) {
            return Contains(before, after[index]) ? Name{} : after[index];
        }
    }

    return {};
}

bool FollowIkRigItem(IkRigItem& item, Span<const Name> goals,
                     const IkRigSnapshot& snapshot) noexcept {
    if (item.kind == IkRigItemKind::Bone) {
        return true;
    }

    if (item.kind != IkRigItemKind::BoneSettings) {
        item.name = FollowIkRigName(item.name, goals, snapshot.goals.View());
    }

    return !item.name.IsNone() &&
           (item.kind == IkRigItemKind::Goal || ik_rig_item_follow::HasSettings(item, snapshot));
}

} // namespace rocks::editor
