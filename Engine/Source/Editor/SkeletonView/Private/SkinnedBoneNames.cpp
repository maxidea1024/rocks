#include <SkeletonView/SkinnedBoneNames.h>

#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <SkeletonView/PoolNames.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

namespace skinned_bone_names_file {

namespace {

Result<void> AddBoneNames(const SkinnedMeshShared& mesh, Span<const uint16> bones, NamePool& names,
                          Array<Name>& out) noexcept {
    if (auto reserved = out.TryReserve(out.Size() + bones.Size()); !reserved) {
        return reserved;
    }

    for (const uint16 bone : bones) {
        const auto name = FindSkinnedBoneName(mesh, bone, names);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (!name.Value().IsNone()) {
            (void)out.TryPushBack(name.Value());
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace skinned_bone_names_file

Result<Name> FindSkinnedBoneName(const SkinnedMeshShared& mesh, uint32 bone,
                                 NamePool& names) noexcept {
    if (bone >= mesh.bones.BoneCount()) {
        return Result<Name>::Success(Name{});
    }

    return mesh.names != nullptr ? FindNameIn(*mesh.names, mesh.bones.BoneName(bone), names)
                                 : Result<Name>::Failure(ErrorCode::InvalidArgument);
}

Result<void> ReadSkeletonLodBones(const SkinnedMeshShared& mesh, uint32 lod, NamePool& names,
                                  Array<Name>& required, Array<Name>& weighted) noexcept {
    if (lod >= mesh.lods.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto read = skinned_bone_names_file::AddBoneNames(mesh, mesh.lods[lod].requiredBones.View(),
                                                      names, required);
    return read ? skinned_bone_names_file::AddBoneNames(mesh, mesh.lods[lod].boneMap.View(), names,
                                                        weighted)
                : Move(read);
}

} // namespace rocks::editor
