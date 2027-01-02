#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigTreeFacts.h"

#include "../IkRigMesh.h"
#include "../IkRigSnapshot.h"
#include "../IkRigState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <IkRig/IkRigTemplate.h>
#include <IkRigTools/IkSolverLinkEditor.h>

namespace rocks::editor {

void IkRigTreeFacts::Clear() noexcept {
    solvers_.Clear();
    goals_.Clear();
    bones_.Clear();
    pelvis_ = {};
}

Result<void> IkRigTreeFacts::Read(const IkRigState& state) noexcept {
    Clear();
    pelvis_ = state.Snapshot().pelvisBone;
    Result<void> read = ReadSolvers(state);
    read = read ? ReadChains(state) : Move(read);
    if (!read) {
        Clear();
    }

    return read;
}

Result<void> IkRigTreeFacts::ReadSolvers(const IkRigState& state) noexcept {
    EditorPackageSet& packages = *state.Args().packages;
    for (const IkRigSolverSnapshot& snapshot : state.Snapshot().solvers) {
        Solver solver(allocator_);
        solver.object = snapshot.object;
        Result<void> read = solver.goals.TryAppend(snapshot.goals.View());
        read = read ? solver.goalSettings.TryAppend(snapshot.goalSettings.View()) : Move(read);
        read = read ? solver.boneSettings.TryAppend(snapshot.boneSettings.View()) : Move(read);
        if (read && state.Mesh() && state.Template()) {
            const IkHierarchy& hierarchy = state.Mesh()->Hierarchy();
            IkSolverLinkEditor links(packages.Registry(), packages.Access(), snapshot.object);
            Array<bool> affected(allocator_);
            read = links.Open();
            read = read ? links.MarkAffectedBones(hierarchy, state.Template()->Goals(), affected)
                        : Move(read);
            for (uint32 bone = 0; read && bone < affected.Size(); ++bone) {
                if (affected[bone]) {
                    const auto added = solver.bones.Add(hierarchy.BoneName(bone));
                    read = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
                }
            }
        }

        read = read ? solvers_.TryPushBack(Move(solver)) : Move(read);
        if (!read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> IkRigTreeFacts::ReadChains(const IkRigState& state) noexcept {
    const IkRigSnapshot& rig = state.Snapshot();
    Array<uint32> path(allocator_);
    for (usize index = 0; index < rig.chains.Size(); ++index) {
        const Name chain = rig.chains[index];
        // 먼저 적힌 사슬이 이긴다.
        if (const Name goal = rig.chainGoals[index]; !goal.IsNone()) {
            if (const auto added = goals_.Insert(goal, chain); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        if (!state.Mesh()) {
            continue;
        }

        // 잇지 못하는 두 본은 아무 본도 갖지 않는다.
        const IkHierarchy& hierarchy = state.Mesh()->Hierarchy();
        const int32 start = hierarchy.FindBone(rig.chainStartBones[index]);
        const int32 end = hierarchy.FindBone(rig.chainEndBones[index]);
        if (start < 0 || end < 0 ||
            !hierarchy.IsAncestorOrSelf(static_cast<uint32>(start), static_cast<uint32>(end))) {
            continue;
        }

        path.Clear();
        if (auto gathered =
                hierarchy.GatherPath(static_cast<uint32>(start), static_cast<uint32>(end), path);
            !gathered) {
            return gathered;
        }

        for (const uint32 bone : path) {
            if (const auto added = bones_.Insert(hierarchy.BoneName(bone), chain); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    return Result<void>::Success();
}

bool IkRigTreeFacts::IsConnected(const IkRigItem& item, ObjectHandle solver) const noexcept {
    for (const Solver& known : solvers_) {
        if (!solver.IsNull() && !(known.object == solver)) {
            continue;
        }

        const bool isOwn = known.object == item.solver;
        if ((item.kind == IkRigItemKind::Bone && known.bones.Contains(item.name)) ||
            (item.kind == IkRigItemKind::Goal && known.goals.Contains(item.name)) ||
            (item.kind == IkRigItemKind::GoalSettings && isOwn &&
             known.goalSettings.Contains(item.name)) ||
            (item.kind == IkRigItemKind::BoneSettings && isOwn &&
             known.boneSettings.Contains(item.name))) {
            return true;
        }
    }

    return false;
}

Name IkRigTreeFacts::ChainOf(const IkRigItem& item) const noexcept {
    const bool isGoal =
        item.kind == IkRigItemKind::Goal || item.kind == IkRigItemKind::GoalSettings;
    const Name* const chain = (isGoal ? goals_ : bones_).Find(item.name);
    return chain != nullptr ? *chain : Name{};
}

bool IkRigTreeFacts::IsPelvis(const IkRigItem& item) const noexcept {
    return !pelvis_.IsNone() && item.name == pelvis_ &&
           (item.kind == IkRigItemKind::Bone || item.kind == IkRigItemKind::BoneSettings);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
