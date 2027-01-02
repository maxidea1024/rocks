#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigMesh.h"

#include "../AssetObject.h"
#include "../EditorAnimationLog.h"

#include <Animation/AnimationDiagnostic.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/PoseSkeletonReport.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>

namespace rocks::editor {

Result<SharedPtr<const IkRigMesh>> IkRigMesh::Read(EditorPackageSet& packages, AssetId mesh,
                                                   Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<const IkRigMesh>>;
    if (mesh.IsNull()) {
        return Made::Failure(ErrorCode::NotFound);
    }

    const auto opened = OpenAssetObject(packages, mesh);
    if (!opened) {
        return Made::Failure(opened.Error());
    }

    auto made = SharedPtr<IkRigMesh>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    IkRigMesh& out = *made.Value();
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    PoseSkeletonReport report(allocator);
    Result<void> read = ReadObject<SkeletalMesh>(
        registry, access, opened.Value(), [&](const SkeletalMesh& value) noexcept {
            const ObjectHandle skeleton = value.skeleton.Handle();
            if (skeleton.IsNull()) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            if (const auto owner = AssetOfObject(packages, skeleton)) {
                out.skeleton_ = owner.Value();
            }

            for (const BoneInfo& bone : value.bones.bones) {
                BoneInfo copied(allocator);
                copied.name = bone.name;
                copied.parentIndex = bone.parentIndex;
                if (auto added = out.source_.bones.TryPushBack(Move(copied)); !added) {
                    return added;
                }
            }

            if (auto shown = out.BuildModel(out.model_, *registry.Names()); !shown) {
                return shown;
            }

            return ReadObject<Skeleton>(
                registry, access, skeleton, [&](const Skeleton& shared) noexcept {
                    SkeletonDiagnostic failure;
                    auto built = BuildPoseSkeleton(value, shared, out.bones_, report, &failure);
                    if (!built) {
                        Log::Error(LogEditorAnimation,
                                   "The mesh {Mesh} does not fit its skeleton: {Issue} (bone "
                                   "{Bone})",
                                   mesh, SkeletonIssueName(failure.issue), failure.index);
                    }

                    return built;
                });
        });
    if (read) {
        read = out.input_.Fill(out.bones_);
    }

    if (read) {
        read = out.hierarchy_.Build(out.Input());
    }

    return read ? Made::Success(Move(made.Value())) : Made::Failure(read.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
