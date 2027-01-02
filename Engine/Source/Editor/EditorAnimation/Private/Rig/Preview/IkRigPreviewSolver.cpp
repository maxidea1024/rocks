#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigPreviewSolver.h"

#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Move.h>
#include <IkRig/IkGoal.h>
#include <IkRig/IkRigBinding.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/IkRigTemplate.h>
#include <SkeletonView/SkinnedBoneNames.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

IkRigPreviewSolver::IkRigPreviewSolver(Allocator& allocator) noexcept
    : allocator_(allocator), runner_(allocator), input_(allocator), goals_(allocator),
      held_(allocator) {
}

void IkRigPreviewSolver::Clear() noexcept {
    runner_ = IkRigRunner(allocator_);
    goals_.Clear();
    rig_.Reset();
    mesh_ = 0;
    problem_ = ErrorCode::NotReady;
}

Result<void> IkRigPreviewSolver::Follow(const SharedPtr<const IkRigTemplate>& rig,
                                        const SkinnedMeshShared& mesh, NamePool& names) noexcept {
    if (!rig) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!(rig == rig_ && mesh.generation == mesh_)) {
        Clear();
        rig_ = rig;
        mesh_ = mesh.generation;
        const auto bound = Bind(rig, mesh, names);
        problem_ = bound ? ErrorCode::None : bound.Error();
        if (!bound) {
            runner_ = IkRigRunner(allocator_);
        }
    }

    return problem_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(problem_);
}

Result<void> IkRigPreviewSolver::Bind(const SharedPtr<const IkRigTemplate>& rig,
                                      const SkinnedMeshShared& mesh, NamePool& names) noexcept {
    const PoseSkeleton& bones = mesh.bones;
    Array<Name> boneNames(allocator_);
    Array<int32> parents(allocator_);
    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        // 로드한 메시는 다른 pool의 이름을 쓴다. 편집기가 모르는 이름은 rig도 쓰지 않는다.
        const auto name = FindSkinnedBoneName(mesh, bone, names);
        Result<void> added =
            name ? boneNames.TryPushBack(name.Value()) : Result<void>::Failure(name.Error());
        added = added ? parents.TryPushBack(bones.ParentIndex(bone)) : Move(added);
        if (!added) {
            return added;
        }
    }

    auto bound = BindIkRig(rig,
                           {.names = boneNames.View(),
                            .parents = parents.View(),
                            .referenceLocal = bones.ReferenceLocal(),
                            .rawBoneCount = bones.RawBoneCount()},
                           allocator_);
    if (!bound) {
        return Result<void>::Failure(bound.Error());
    }

    if (auto prepared = input_.Prepare(bound.Value()->Hierarchy()); !prepared) {
        return prepared;
    }

    if (auto reserved = goals_.TryReserve(bound.Value()->GoalBones().Size()); !reserved) {
        return reserved;
    }

    return runner_.Bind(Move(bound.Value()));
}

Result<void> IkRigPreviewSolver::Solve(Span<Transform3f> local) noexcept {
    const IkRigBinding* const binding = runner_.Binding();
    if (binding == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (local.Size() != binding->Hierarchy().BoneCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    input_.Load(local);
    if (auto placed = PlaceGoals(); !placed) {
        return placed;
    }

    (void)runner_.Solve({}, local);
    return Result<void>::Success();
}

Result<void> IkRigPreviewSolver::PlaceGoals() noexcept {
    const IkRigBinding& binding = *runner_.Binding();
    const Span<const IkGoalBone> bones = binding.GoalBones();
    goals_.Clear();
    for (usize index = 0; index < bones.Size(); ++index) {
        const uint32 bone = bones[index].bone;
        const IkRigGoalPreview& preview =
            binding.Template().Goals()[binding.GoalIndices()[index]].preview;
        Vec3d position = preview.positionOffset;
        Quatd rotation = preview.rotationOffset;
        for (const IkRigGoalOffset& held : held_) {
            if (held.goal == bones[index].goal) {
                position = held.position;
                rotation = held.rotation;
            }
        }

        // Absolute는 재생하는 동안에도 기준 자세의 자리에 머문다.
        const Transform3d& from = preview.mode == IkRigGoalPreviewMode::Additive
                                      ? input_.Component(bone)
                                      : binding.Hierarchy().ReferenceComponent(bone);
        const Transform3d place = PlaceIkRigGoal(from, position, rotation);
        IkGoal goal;
        goal.name = bones[index].goal;
        goal.position = place.translation;
        goal.rotation = place.rotation;
        goal.positionAlpha = preview.positionAlpha;
        goal.rotationAlpha = preview.rotationAlpha;
        if (auto given = runner_.SetGoal(goal); !given) {
            return given;
        }

        // 자리는 연결할 때 잡았다.
        (void)goals_.TryPushBack({.name = bones[index].goal, .bone = bone, .place = place});
    }

    return Result<void>::Success();
}

Result<void> IkRigPreviewSolver::HoldGoals(Span<const IkRigGoalOffset> offsets) noexcept {
    Array<IkRigGoalOffset> held(allocator_);
    if (auto copied = held.TryAppend(offsets); !copied) {
        return copied;
    }

    held_ = Move(held);
    return Result<void>::Success();
}

const IkRigPreviewGoal* IkRigPreviewSolver::FindGoal(Name name) const noexcept {
    for (const IkRigPreviewGoal& goal : goals_) {
        if (goal.name == name) {
            return &goal;
        }
    }

    return nullptr;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
