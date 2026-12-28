#include "ControlRigReferenceMesh.h"

#include "ControlRigAnimationLog.h"
#include "ControlRigMeshBones.h"

#include <ControlRig/ControlRigBones.h>
#include <ControlRigAnimation/ControlRigMeshLink.h>
#include <Core/Move.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshPoseView.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::detail {

Result<bool> ControlRigReferenceMesh::Refresh(World& world, ObjectHandle self, Name referenceMesh,
                                              Span<const ControlRigMeshLink> links) noexcept {
    const bool isNamed = !referenceMesh.IsNone();
    const bool hasTarget = isNamed || !links.IsEmpty();
    ControlRigLinkTarget target;
    target.componentName = referenceMesh;
    if (!isNamed && hasTarget) {
        target = TargetOf(links[0]);
    }

    const bool isSameTarget = hasTarget == hasTarget_ && isNamed == isNamed_ && target == target_;
    if (!isSameTarget) {
        const bool hadBones = static_cast<bool>(bones_);
        target_ = target;
        isNamed_ = isNamed;
        hasTarget_ = hasTarget;
        component_ = {};
        generation_ = 0;
        reported_ = ControlRigLinkState::Linked;
        if (!hasTarget) {
            bones_ = {};
            return Result<bool>::Success(hadBones);
        }
    }

    if (!hasTarget) {
        return Result<bool>::Success(false);
    }

    ControlRigLinkState state = FindLinkTarget(world, self, target_, text_, component_);
    SharedPtr<const SkinnedMeshShared> mesh;
    if (state == ControlRigLinkState::Linked &&
        !world.With<SkeletalMeshComponent>(
            component_,
            [&](const SkeletalMeshComponent& value) noexcept { mesh = value.PoseView().mesh; })) {
        state = ControlRigLinkState::NotSkeletalMesh;
    }

    Report(self, state);
    if (!mesh || mesh->generation == generation_) {
        return Result<bool>::Success(false);
    }

    auto made = MakeMeshRigBones(mesh->bones, mesh->curveNames.View(), allocator_);
    if (!made && made.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(made.Error());
    }

    generation_ = mesh->generation;
    if (!made) {
        Log::Warning(LogControlRigAnimation,
                     "Control rig component #{Slot}: the skeleton of the reference mesh cannot be "
                     "used: {Error}",
                     self.slot, ErrorCodeName(made.Error()));
        const bool hadBones = static_cast<bool>(bones_);
        bones_ = {};
        return Result<bool>::Success(hadBones);
    }

    bones_ = Move(made.Value());
    return Result<bool>::Success(true);
}

void ControlRigReferenceMesh::Report(ObjectHandle self, ControlRigLinkState state) noexcept {
    // 메시 잇기의 메시는 그 잇기가 알린다.
    if (!isNamed_ || state == reported_) {
        return;
    }

    reported_ = state;
    if (state != ControlRigLinkState::Linked) {
        Log::Warning(LogControlRigAnimation,
                     "Control rig component #{Slot}: the reference mesh is not used: {Reason}",
                     self.slot,
                     state == ControlRigLinkState::NotSkeletalMesh
                         ? StringView("the component is not a skeletal mesh")
                         : StringView("the actor has no component with this name"));
    }
}

} // namespace rocks::detail
