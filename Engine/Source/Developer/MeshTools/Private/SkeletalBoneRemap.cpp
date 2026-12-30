#include "SkeletalBoneRemap.h"

#include <Base/Compiler.h>

#include <Animation/BoneHierarchy.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <MeshSource/MeshSource.h>

namespace rocks::skeletal_mesh_import {

namespace {

// 다시 찾지 못한 천 본이 가리키는 루트 본 번호다(UE RefreshBoneMapping).
constexpr int32 ClothFallbackBone = 0;

} // namespace

Result<void> InternBones(NamePool& names, Span<const SkeletonImportBone> source,
                         Allocator& allocator, BoneHierarchy& out,
                         SkeletonDiagnostic& failure) noexcept {
    failure = SkeletonDiagnostic{};
    if (auto reserved = out.bones.TryReserve(source.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = out.referencePose.TryReserve(source.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < source.Size(); ++index) {
        auto name = names.TryIntern(source[index].name);
        if (!name) {
            failure.error = name.Error();
            failure.role = BoneHierarchyRole::Mesh;
            failure.index = static_cast<uint32>(index);
            return Result<void>::Failure(name.Error());
        }

        BoneInfo bone(allocator);
        bone.name = name.Value();
        bone.parentIndex = source[index].parentIndex;
#if ROCKS_WITH_EDITOR_DATA
        if (auto assigned = bone.exportName.TryAssign(source[index].name); !assigned) {
            return assigned;
        }
#endif
        (void)out.bones.TryPushBack(Move(bone));
        (void)out.referencePose.TryPushBack(source[index].referencePose);
    }

    // 저장 전 정규화(6.4절 3 — 스켈레톤 임포트와 같다).
    (void)NormalizeBoneReferencePose(out);
    if (auto valid = ValidateBoneHierarchy(out, allocator, &failure); !valid) {
        failure.role = BoneHierarchyRole::Mesh;
        return valid;
    }

    return Result<void>::Success();
}

Result<bool> MapBones(const BoneHierarchy& old, const BoneHierarchy& bones,
                      Array<int32>& out) noexcept {
    bool changed = false;
    for (usize index = 0; index < old.bones.Size(); ++index) {
        const int32 bone = FindBoneIndex(bones, old.bones[index].name);
        changed = changed || bone != static_cast<int32>(index);
        if (auto pushed = out.TryPushBack(bone); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    return Result<bool>::Success(changed);
}

Result<void> RemapClothBones(StructRefArray<ClothingData>& clothing, const BoneHierarchy& oldBones,
                             const BoneHierarchy& newBones) noexcept {
    Result<void> step = Result<void>::Success();
    for (usize index = 0; step && index < clothing.Size(); ++index) {
        ClothingData& cloth = clothing[index];
        step = cloth.usedBoneIndices.TryResize(cloth.usedBoneNames.Size());
        for (usize position = 0; step && position < cloth.usedBoneNames.Size(); ++position) {
            const int32 bone = FindBoneIndex(newBones, cloth.usedBoneNames[position]);
            cloth.usedBoneIndices[position] = bone == NoParentBone ? ClothFallbackBone : bone;
        }

        const int32 old = cloth.referenceBoneIndex;
        const bool known = old >= 0 && static_cast<usize>(old) < oldBones.bones.Size();
        const int32 reference =
            known ? FindBoneIndex(newBones, oldBones.bones[static_cast<usize>(old)].name)
                  : NoParentBone;
        cloth.referenceBoneIndex = reference == NoParentBone ? ClothFallbackBone : reference;
    }

    return step;
}

Result<bool> RemapInfluences(MeshSource& mesh, Span<const int32> map, uint32* missing) noexcept {
    const uint32 vertices = mesh.Count(MeshElement::Vertex);
    for (uint32 attribute = 0; attribute < mesh.AttributeCount(); ++attribute) {
        if (mesh.AttributeInfo(attribute).type != MeshValueType::BoneInfluences) {
            continue;
        }

        for (uint32 vertex = 0; vertex < vertices; ++vertex) {
            // 개수 상한은 부르는 쪽이 검증했다(Load·리더의 SetWeights).
            BoneInfluence influences[MeshMaxSourceInfluences];
            const Span<const BoneInfluence> old = mesh.Influences(attribute, vertex);
            for (usize index = 0; index < old.Size(); ++index) {
                const uint32 bone = old[index].boneIndex;
                if (bone >= map.Size() || map[bone] == NoParentBone) {
                    if (missing != nullptr) {
                        *missing = bone;
                    }

                    return Result<bool>::Success(false);
                }

                influences[index] = old[index];
                influences[index].boneIndex = static_cast<uint16>(map[bone]);
            }

            if (auto set = mesh.SetInfluences(attribute, vertex,
                                              Span<const BoneInfluence>(influences, old.Size()));
                !set) {
                return Result<bool>::Failure(set.Error());
            }
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::skeletal_mesh_import
