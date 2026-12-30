#include <MeshTools/SkeletalMeshBoneRemoval.h>

#include <Animation/BoneHierarchy.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSource.h>

// LOD마다 뺄 본 목록을 고치는 함수다(Docs/Design/MeshEditor 19.8절, UE MeshBoneReduction.cpp
// FindBonesUsedBySkinWeights·BuildBonesToBeRemoved).
namespace rocks {

namespace {

namespace skeletal_mesh_bone_removal {

bool IsWeights(const MeshAttributeInfo& info) noexcept {
    return info.element == MeshElement::Vertex && info.type == MeshValueType::BoneInfluences;
}

bool Contains(const Array<Name>& names, Name name) noexcept {
    for (const Name& one : names) {
        if (one == name) {
            return true;
        }
    }

    return false;
}

} // namespace skeletal_mesh_bone_removal

} // namespace

Result<void> MarkWeightedBones(const MeshSource& mesh, Array<uint8>& used) noexcept {
    for (uint32 attribute = 0; attribute < mesh.AttributeCount(); ++attribute) {
        if (!skeletal_mesh_bone_removal::IsWeights(mesh.AttributeInfo(attribute))) {
            continue;
        }

        for (uint32 vertex = 0; vertex < mesh.Count(MeshElement::Vertex); ++vertex) {
            for (const BoneInfluence& influence : mesh.Influences(attribute, vertex)) {
                if (influence.weight == 0) {
                    continue;
                }

                if (influence.boneIndex >= used.Size()) {
                    return Result<void>::Failure(ErrorCode::CorruptData);
                }

                used[influence.boneIndex] = 1;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AppendUnusedBones(const SkeletalMesh& mesh, Span<const uint8> used,
                               Array<Name>& out) noexcept {
    const Array<BoneInfo>& bones = mesh.bones.bones;
    if (used.Size() != bones.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint8> kept(out.GetAllocator());
    if (auto copied = kept.TryAppend(used); !copied) {
        return copied;
    }

    for (usize index = 0; index < mesh.clothing.Size(); ++index) {
        const ClothingData& cloth = mesh.clothing[index];
        for (const Name& name : cloth.usedBoneNames) {
            if (const int32 bone = FindBoneIndex(mesh.bones, name); bone != NoParentBone) {
                kept[static_cast<usize>(bone)] = 1;
            }
        }

        if (cloth.referenceBoneIndex >= 0 &&
            static_cast<usize>(cloth.referenceBoneIndex) < kept.Size()) {
            kept[static_cast<usize>(cloth.referenceBoneIndex)] = 1;
        }
    }

    // 부모가 앞에 있으므로 뒤에서부터 가면 한 번에 모든 조상이 남는다.
    for (usize bone = bones.Size(); bone > 0; --bone) {
        const int32 parent = bones[bone - 1].parentIndex;
        if (parent == NoParentBone) {
            kept[bone - 1] = 1;
            continue;
        }

        if (parent < 0 || static_cast<usize>(parent) >= bone - 1) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (kept[bone - 1] != 0) {
            kept[static_cast<usize>(parent)] = 1;
        }
    }

    for (usize bone = 0; bone < bones.Size(); ++bone) {
        if (kept[bone] == 0) {
            if (auto added = out.TryPushBack(bones[bone].name); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<bool> AddBonesToRemove(SkeletalMesh& mesh, Span<const Name> bones, uint32 lod,
                              bool andBelow) noexcept {
    if (lod >= mesh.sourceLods.Size()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    bool changed = false;
    for (const Name& name : bones) {
        const int32 bone = FindBoneIndex(mesh.bones, name);
        if (bone == NoParentBone ||
            mesh.bones.bones[static_cast<usize>(bone)].parentIndex == NoParentBone) {
            continue;
        }

        const usize end = andBelow ? mesh.sourceLods.Size() : usize{lod} + 1;
        for (usize index = lod; index < end; ++index) {
            Array<Name>& removed = mesh.sourceLods[index].bonesToRemove;
            if (skeletal_mesh_bone_removal::Contains(removed, name)) {
                continue;
            }

            if (auto added = removed.TryPushBack(name); !added) {
                return Result<bool>::Failure(added.Error());
            }

            changed = true;
        }
    }

    return Result<bool>::Success(changed);
}

} // namespace rocks
