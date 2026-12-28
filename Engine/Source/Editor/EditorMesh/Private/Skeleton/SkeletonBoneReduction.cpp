#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonBoneReduction.h"

#include "../EditorMeshLog.h"
#include "../MeshNotice.h"
#include "SkeletonState.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/SkeletalMeshBoneRemoval.h>

namespace rocks::editor {

namespace skeleton_bone_reduction_file {

namespace {

constexpr StringView RemoveTitle = "Remove Bones From LOD";
constexpr TextLiteral RemoveFailedText =
    Loc("SkeletonTree.RemoveBonesFailed", "The bones could not be removed from the LOD.");
constexpr TextLiteral NoUnusedBonesText =
    Loc("SkeletonTree.NoUnusedBones", "Every bone of the mesh is used.");
constexpr TextLiteral SharedLodText =
    Loc("SkeletonTree.BonesFromLodSettings",
        "The LOD settings asset of the mesh sets the bones of LOD {Lod}. Change them in that "
        "asset, or clear the asset first.");

} // namespace

} // namespace skeleton_bone_reduction_file

using namespace skeleton_bone_reduction_file;

Result<void> SkeletonBoneReduction::Start(StartArgs&& args) noexcept {
    if (args.document == nullptr || !args.state) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (state_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.commands != nullptr) {
        target_.Set(MeshEditorKind::Skeletal, *args.document, *args.commands, args.mesh);
    }

    state_ = Move(args.state);
    window_ = args.window;
    return Result<void>::Success();
}

void SkeletonBoneReduction::Release() noexcept {
    target_.Reset();
    state_ = {};
    window_ = nullptr;
}

bool SkeletonBoneReduction::CanRemove(BoneReductionTarget target) const noexcept {
    if (!state_ || !CanEdit()) {
        return false;
    }

    const SkeletonModel& model = state_->Model();
    for (const SkeletonItemRef& picked : state_->Selection().Items()) {
        const uint32 item =
            picked.kind == SkeletonItemKind::Bone ? model.Find(picked) : NoSkeletonItem;
        if (item == NoSkeletonItem || !model.Items()[item].inMesh) {
            continue;
        }

        if (target == BoneReductionTarget::Selected) {
            if (model.Items()[item].parent != NoSkeletonItem) {
                return true;
            }

            continue;
        }

        for (const uint32 child : model.ChildrenOf(item)) {
            if (model.Items()[child].inMesh) {
                return true;
            }
        }
    }

    return false;
}

Result<void> SkeletonBoneReduction::Remove(BoneReductionTarget target, uint32 lod,
                                           bool andBelow) noexcept {
    if (!CanRemove(target)) {
        return NotifyFailed(ErrorCode::InvalidArgument);
    }

    Array<Name> bones(allocator_);
    if (auto listed = AppendTargets(target, bones); !listed) {
        return NotifyFailed(listed.Error());
    }

    return Write(bones, lod, andBelow);
}

Result<void> SkeletonBoneReduction::RemoveUnused() noexcept {
    if (!CanEdit()) {
        return NotifyFailed(ErrorCode::PermissionDenied);
    }

    Array<Name> bones(allocator_);
    if (auto listed = AppendUnused(bones); !listed) {
        return NotifyFailed(listed.Error());
    }

    if (bones.IsEmpty()) {
        ShowMeshInfo(allocator_, window_, Text(NoUnusedBonesText), false);
        return Result<void>::Success();
    }

    return Write(bones, 0, true);
}

Result<void> SkeletonBoneReduction::AppendTargets(BoneReductionTarget target,
                                                  Array<Name>& out) const noexcept {
    const SkeletonModel& model = state_->Model();
    for (const SkeletonItemRef& picked : state_->Selection().Items()) {
        const uint32 item =
            picked.kind == SkeletonItemKind::Bone ? model.Find(picked) : NoSkeletonItem;
        if (item == NoSkeletonItem || !model.Items()[item].inMesh) {
            continue;
        }

        if (target == BoneReductionTarget::Selected) {
            if (auto added = out.TryPushBack(picked.name); !added) {
                return added;
            }

            continue;
        }

        for (const uint32 child : model.ChildrenOf(item)) {
            if (!model.Items()[child].inMesh) {
                continue;
            }

            if (auto added = out.TryPushBack(model.Items()[child].ref.name); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> SkeletonBoneReduction::AppendUnused(Array<Name>& out) const noexcept {
    auto visited = target_.Visit(
        false, MeshVisitor::CreateLambda([this, &out](const MeshView& view) noexcept {
            auto found = AppendUnusedOf(*view.skeletalMesh, out);
            return found ? Result<bool>::Success(false) : Result<bool>::Failure(found.Error());
        }));
    return visited ? Result<void>::Success() : Result<void>::Failure(visited.Error());
}

Result<void> SkeletonBoneReduction::AppendUnusedOf(const SkeletalMesh& mesh,
                                                   Array<Name>& out) const noexcept {
    Array<uint8> used(allocator_);
    if (auto sized = used.TryResize(mesh.bones.bones.Size()); !sized) {
        return sized;
    }

    bool hasSource = false;
    for (usize lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
        const SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
        const MeshSourceData* const datas[] = {source.hasSource ? &source.source : nullptr,
                                               source.hasBakedSource ? &source.bakedSource
                                                                     : nullptr};
        for (const MeshSourceData* data : datas) {
            if (data == nullptr) {
                continue;
            }

            hasSource = true;
            MeshSource loaded(allocator_);
            auto read = target_.LoadSource(*data, loaded);
            if (read) {
                read = MarkWeightedBones(loaded, used);
            }

            if (!read) {
                Log::Warning(LogEditorMesh,
                             "The unused bones are not known because the source of LOD {Lod} "
                             "could not be read: {Error}",
                             lod, ErrorCodeName(read.Error()));
                return read;
            }
        }
    }

    // 원본이 하나도 없으면 무엇이 쓰이는지 알 수 없다.
    return hasSource ? AppendUnusedBones(mesh, used.View(), out)
                     : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> SkeletonBoneReduction::Write(const Array<Name>& bones, uint32 lod,
                                          bool andBelow) noexcept {
    // 에셋은 LOD 0부터 정하므로 가장 앞의 LOD만 본다. 써도 에셋의 값으로 돌아간다.
    const auto locked = target_.CountLockedLods();
    if (!locked) {
        return NotifyFailed(locked.Error());
    }

    if (lod < locked.Value()) {
        Log::Warning(LogEditorMesh,
                     "\"{Title}\" did not change the mesh: the LOD settings asset sets LOD {Lod}",
                     RemoveTitle, lod);
        ShowMeshNotice(allocator_, window_, SharedLodText.Format({{"Lod", lod}}));
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    const StringView fields[] = {"sourceLods"};
    auto written = target_.Edit(
        fields, RemoveTitle,
        MeshVisitor::CreateLambda([&bones, lod, andBelow](const MeshView& view) noexcept {
            return AddBonesToRemove(*view.skeletalMesh, bones.View(), lod, andBelow);
        }));
    return written ? Move(written) : NotifyFailed(written.Error());
}

Result<void> SkeletonBoneReduction::NotifyFailed(ErrorCode error) noexcept {
    Log::Warning(LogEditorMesh, "\"{Title}\" did not change the mesh: {Error}", RemoveTitle,
                 ErrorCodeName(error));
    ShowMeshNotice(allocator_, window_, Text(RemoveFailedText));
    return Result<void>::Failure(error);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
