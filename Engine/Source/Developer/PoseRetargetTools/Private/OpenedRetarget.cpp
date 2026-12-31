#include "OpenedRetarget.h"

#include "AssetAccess.h"
#include "ClipRetargetLog.h"

#include <Animation/Skeleton.generated.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetarget.h>

namespace rocks::clip_retarget {

namespace {

Result<void> OpenNamed(EditorPackageSet& set, AssetId id, TypeId type, StringView what,
                       ObjectHandle& out, AssetDiagnostic* failure) noexcept {
    auto opened = OpenAsset(set, id, type, failure);
    if (!opened) {
        Log::Error(LogClipRetarget, "Cannot open the {} {}: {}", what, id,
                   ErrorCodeName(opened.Error()));
        return Result<void>::Failure(opened.Error());
    }

    out = opened.Value();
    return Result<void>::Success();
}

Result<void> FindSkeleton(EditorPackageSet& set, ObjectHandle mesh, AssetId meshId,
                          ObjectHandle& out, AssetDiagnostic* failure) noexcept {
    auto read = ReadAsset<SkeletalMesh>(set, mesh, [&](const SkeletalMesh& value) noexcept {
        out = value.skeleton.Handle();
        return Result<void>::Success();
    });
    if (read && out.IsNull()) {
        Log::Error(LogClipRetarget, "The mesh {} has no skeleton", meshId);
        return FailAsset<void>(failure, AssetDiagnosticCode::MissingDependency,
                               ErrorCode::InvalidArgument, meshId);
    }

    return read;
}

Result<void> ReadSkeletonId(EditorPackageSet& set, ObjectHandle skeleton, AssetId& out) noexcept {
    return ReadAsset<Skeleton>(set, skeleton, [&](const Skeleton& value) noexcept {
        out = value.Id();
        return Result<void>::Success();
    });
}

} // namespace

Result<void> OpenedRetarget::Open(EditorPackageSet& set, AssetId retargetId, AssetId sourceMeshId,
                                  AssetId targetMeshId, AssetDiagnostic* failure) noexcept {
    const TypeId meshType = GeneratedType<SkeletalMesh>::Id();
    auto step = OpenNamed(set, retargetId, GeneratedType<PoseRetarget>::Id(), "retarget", retarget,
                          failure);
    if (step) {
        step = OpenNamed(set, sourceMeshId, meshType, "source mesh", sourceMesh, failure);
    }

    if (step) {
        step = OpenNamed(set, targetMeshId, meshType, "target mesh", targetMesh, failure);
    }

    if (step) {
        step = FindSkeleton(set, sourceMesh, sourceMeshId, sourceSkeleton, failure);
    }

    if (step) {
        step = FindSkeleton(set, targetMesh, targetMeshId, targetSkeleton, failure);
    }

    if (step) {
        step = ReadSkeletonId(set, sourceSkeleton, sourceSkeletonId);
    }

    if (step) {
        step = ReadSkeletonId(set, targetSkeleton, targetSkeletonId);
    }

    return step;
}

} // namespace rocks::clip_retarget
