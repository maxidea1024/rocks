#include "PlanRig.h"

#include "AssetAccess.h"
#include "ClipRetargetLog.h"
#include "OpenedRetarget.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetarget/RetargetBuildOptions.h>
#include <PoseRetargetTools/ClipRetargetPlan.h>

namespace rocks::clip_retarget {

namespace {

Result<void> ConnectMeshes(EditorPackageSet& set, const OpenedRetarget& assets,
                           const SharedPtr<const RetargetTemplate>& retarget, Allocator& allocator,
                           SharedPtr<const ClipRetargetRig>& out) noexcept {
    return ReadAsset<SkeletalMesh>(
        set, assets.sourceMesh, [&](const SkeletalMesh& sourceMesh) noexcept {
            return ReadAsset<SkeletalMesh>(
                set, assets.targetMesh, [&](const SkeletalMesh& targetMesh) noexcept {
                    return ReadAsset<Skeleton>(
                        set, assets.sourceSkeleton, [&](const Skeleton& source) noexcept {
                            return ReadAsset<Skeleton>(
                                set, assets.targetSkeleton,
                                [&](const Skeleton& target) noexcept -> Result<void> {
                                    auto rig =
                                        ClipRetargetRig::Build(retarget, {&sourceMesh, &source},
                                                               {&targetMesh, &target}, allocator);
                                    if (!rig) {
                                        return Result<void>::Failure(rig.Error());
                                    }

                                    out = Move(rig).Value();
                                    return Result<void>::Success();
                                });
                        });
                });
        });
}

} // namespace

Result<SharedPtr<const ClipRetargetRig>>
BuildPlanRig(EditorPackageSet& set, const OpenedRetarget& assets, const ClipRetargetPlan& plan,
             bool warnsIssues, Allocator& allocator, AssetDiagnostic* failure) noexcept {
    using Made = Result<SharedPtr<const ClipRetargetRig>>;
    RetargetBuildOptions options;
    options.usesDefaultProfiles = plan.usesDefaultProfiles;
    options.profiles = plan.profiles.View();
    options.warnsIssues = warnsIssues;
    auto retarget =
        BuildRetargetTemplate(set.Registry(), set.Access(), assets.retarget, allocator, options);
    auto step = retarget ? Result<void>::Success() : Result<void>::Failure(retarget.Error());
    SharedPtr<const ClipRetargetRig> rig;
    if (step) {
        step = ConnectMeshes(set, assets, retarget.Value(), allocator, rig);
    }

    if (!step) {
        Log::Error(LogClipRetarget, "Cannot build the retarget {} for the two meshes: {}",
                   plan.retarget, ErrorCodeName(step.Error()));
        (void)FailAsset<void>(failure, AssetDiagnosticCode::None, step.Error(), plan.retarget);
        return Made::Failure(step.Error());
    }

    return Made::Success(Move(rig));
}

Result<void> WarnBindIssues(EditorPackageSet& set, const ClipRetargetRig& rig,
                            AssetId retarget) noexcept {
    for (const RetargetBindIssue& issue : rig.Binding()->Issues()) {
        auto name = set.Registry().Names()->Acquire(issue.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (issue.step == RetargetBindIssue::NoStep) {
            Log::Warning(LogClipRetarget, "The retarget {}: {} ({})", retarget,
                         DescribeRetargetBindIssue(issue.kind), name.Value().View());
        } else {
            Log::Warning(LogClipRetarget, "The retarget {}, step {}: {} ({})", retarget, issue.step,
                         DescribeRetargetBindIssue(issue.kind), name.Value().View());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::clip_retarget
