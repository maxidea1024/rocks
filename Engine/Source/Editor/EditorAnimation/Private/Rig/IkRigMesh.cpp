#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigMesh.h"

#include "../AssetObject.h"
#include "../EditorAnimationLog.h"

#include <Animation/AnimationDiagnostic.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/PoseSkeletonReport.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <IkRigAnimation/SkeletonHierarchy.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>

namespace rocks::editor {

Result<IkHierarchy> ReadIkRigMesh(EditorPackageSet& packages, AssetId mesh,
                                  Allocator& allocator) noexcept {
    using Made = Result<IkHierarchy>;
    if (mesh.IsNull()) {
        return Made::Failure(ErrorCode::NotFound);
    }

    const auto opened = OpenAssetObject(packages, mesh);
    if (!opened) {
        return Made::Failure(opened.Error());
    }

    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    PoseSkeleton bones(allocator);
    PoseSkeletonReport report(allocator);
    Result<void> read = ReadObject<SkeletalMesh>(
        registry, access, opened.Value(), [&](const SkeletalMesh& value) noexcept {
            const ObjectHandle skeleton = value.skeleton.Handle();
            if (skeleton.IsNull()) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            return ReadObject<Skeleton>(
                registry, access, skeleton, [&](const Skeleton& shared) noexcept {
                    SkeletonDiagnostic failure;
                    auto built = BuildPoseSkeleton(value, shared, bones, report, &failure);
                    if (!built) {
                        Log::Error(LogEditorAnimation,
                                   "The mesh {Mesh} does not fit its skeleton: {Issue} (bone "
                                   "{Bone})",
                                   mesh, SkeletonIssueName(failure.issue), failure.index);
                    }

                    return built;
                });
        });
    SkeletonHierarchy input(allocator);
    if (read) {
        read = input.Fill(bones);
    }

    IkHierarchy hierarchy(allocator);
    if (read) {
        read = hierarchy.Build(input.Input());
    }

    return read ? Made::Success(Move(hierarchy)) : Made::Failure(read.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
