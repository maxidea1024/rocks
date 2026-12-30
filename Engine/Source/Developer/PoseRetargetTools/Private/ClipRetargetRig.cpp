#include <PoseRetargetTools/ClipRetargetRig.h>

#include "ClipRetargetLog.h"

#include <Animation/AnimationDiagnostic.h>
#include <AnimationRuntime/PoseSkeletonReport.h>
#include <AnimationRuntime/RequiredBonesInput.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <IkRig/IkHierarchyInput.h>
#include <PoseRetarget/RetargetBindInput.h>

namespace rocks {

namespace {

using clip_retarget::LogClipRetarget;

Result<void> BuildSide(const ClipRetargetMesh& mesh, const char* side, Allocator& allocator,
                       PoseSkeleton& out) noexcept {
    PoseSkeletonReport report(allocator);
    SkeletonDiagnostic failure;
    auto built = BuildPoseSkeleton(*mesh.mesh, *mesh.skeleton, out, report, &failure);
    if (!built) {
        Log::Error(LogClipRetarget, "The {} mesh does not fit its skeleton: {} (bone {}): {}", side,
                   SkeletonIssueName(failure.issue), failure.index, ErrorCodeName(built.Error()));
        return built;
    }

    for (const PoseSkeletonWarning& warning : report.warnings) {
        Log::Warning(LogClipRetarget, "The {} skeleton: {} ({})", side,
                     PoseSkeletonWarningName(warning.kind), warning.index);
    }

    return built;
}

// 리타깃이 읽는 모양으로 본의 이름과 부모를 모은 것이다.
struct HierarchyArrays {
    explicit HierarchyArrays(Allocator& allocator) noexcept : names(allocator), parents(allocator) {
    }

    Result<void> Fill(const PoseSkeleton& bones) noexcept {
        for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
            auto added = names.TryPushBack(bones.BoneName(bone));
            if (added) {
                added = parents.TryPushBack(bones.ParentIndex(bone));
            }

            if (!added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    IkHierarchyInput Input(const PoseSkeleton& bones) const noexcept {
        return {.names = names.View(),
                .parents = parents.View(),
                .referenceLocal = bones.ReferenceLocal(),
                .rawBoneCount = bones.RawBoneCount()};
    }

    Array<Name> names;
    Array<int32> parents;
};

Result<void> RequireEveryBone(const PoseSkeleton& bones, Allocator& allocator,
                              RequiredBones& out) noexcept {
    Array<uint16> every(allocator);
    for (uint32 bone = 0; bone < bones.RawBoneCount(); ++bone) {
        if (auto added = every.TryPushBack(static_cast<uint16>(bone)); !added) {
            return added;
        }
    }

    RequiredBonesInput input;
    input.lodRequiredBones = every.View();
    return BuildRequiredBones(bones, input, out);
}

} // namespace

ClipRetargetRig::ClipRetargetRig(Allocator& allocator) noexcept
    : source_(allocator), target_(allocator), sourceBones_(allocator) {
}

Result<SharedPtr<const ClipRetargetRig>>
ClipRetargetRig::Build(SharedPtr<const RetargetTemplate> retarget, const ClipRetargetMesh& source,
                       const ClipRetargetMesh& target, Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<const ClipRetargetRig>>;
    if (!retarget || source.mesh == nullptr || source.skeleton == nullptr ||
        target.mesh == nullptr || target.skeleton == nullptr) {
        Log::Error(LogClipRetarget,
                   "Retargeting clips needs a retarget and two meshes with their skeletons");
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto rig = SharedPtr<ClipRetargetRig>::TryMake(allocator, allocator);
    if (!rig) {
        return Made::Failure(rig.Error());
    }

    ClipRetargetRig& made = *rig.Value();
    HierarchyArrays sourceArrays(allocator);
    HierarchyArrays targetArrays(allocator);
    auto step = BuildSide(source, "source", allocator, made.source_);
    if (step) {
        step = BuildSide(target, "target", allocator, made.target_);
    }

    if (step) {
        step = RequireEveryBone(made.source_, allocator, made.sourceBones_);
    }

    if (step) {
        step = sourceArrays.Fill(made.source_);
    }

    if (step) {
        step = targetArrays.Fill(made.target_);
    }

    if (!step) {
        return Made::Failure(step.Error());
    }

    auto binding = BindRetarget(
        Move(retarget), {sourceArrays.Input(made.source_), targetArrays.Input(made.target_)},
        allocator);
    if (!binding) {
        Log::Error(LogClipRetarget, "The retarget cannot be bound to the meshes: {}",
                   ErrorCodeName(binding.Error()));
        return Made::Failure(binding.Error());
    }

    made.binding_ = Move(binding).Value();
    return Made::Success(Move(rig).Value());
}

} // namespace rocks
