#include <MeshTools/Clothing/ClothBoneCook.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <MeshTools/Clothing/ClothWeightMapPush.h>

namespace rocks {

namespace {

bool ClothBoneContains(Span<const int32> values, int32 bone) noexcept {
    for (const int32 value : values) {
        if (value == bone) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> NormalizeClothBoneData(Span<ClothVertexBones> boneData) noexcept {
    for (ClothVertexBones& vertex : boneData) {
        if (vertex.influenceCount > ClothMaxBoneInfluences) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        uint32 count = 0;
        while (count < vertex.influenceCount && vertex.boneWeights[count] != 0.0f) {
            ++count;
        }

        vertex.influenceCount = count;
        for (uint32 slot = count; slot < ClothMaxBoneInfluences; ++slot) {
            vertex.boneIndices[slot] = ClothUnusedBoneSlot;
            vertex.boneWeights[slot] = 0.0f;
        }
    }

    return Result<void>::Success();
}

Result<uint32> ResolveClothUsedBones(Span<const Name> usedBoneNames, const BoneHierarchy& bones,
                                     Array<int32>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(usedBoneNames.Size()); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    uint32 missing = 0;
    for (const Name name : usedBoneNames) {
        int32 bone = FindBoneIndex(bones, name);
        if (bone == NoParentBone) {
            // UE처럼 루트로 옮긴다(처리기가 Warning ClothBoneMissing을 낸다).
            bone = 0;
            ++missing;
        }

        (void)out.TryPushBack(bone);
    }

    return Result<uint32>::Success(missing);
}

Result<int32> ClothReferenceBone(Span<const ClothingLod> lods, Span<const int32> usedBoneIndices,
                                 const BoneHierarchy& bones, Allocator& scratch) noexcept {
    const usize boneCount = bones.bones.Size();
    // 가중 본: 칸을 앞에서부터 보고 가중치가 문턱보다 큰 동안 처음 나온 순서로 모은다.
    Array<int32> weighted(scratch);
    for (const ClothingLod& lod : lods) {
        for (const ClothVertexBones& vertex : lod.simMesh.boneData) {
            for (uint32 slot = 0; slot < ClothMaxBoneInfluences; ++slot) {
                if (!(vertex.boneWeights[slot] > ClothWeightedBoneThreshold)) {
                    break;
                }

                const uint16 unmapped = vertex.boneIndices[slot];
                if (unmapped >= usedBoneIndices.Size()) {
                    return Result<int32>::Failure(ErrorCode::InvalidArgument);
                }

                const int32 bone = usedBoneIndices[unmapped];
                if (bone < 0 || static_cast<usize>(bone) >= boneCount) {
                    return Result<int32>::Failure(ErrorCode::InvalidArgument);
                }

                if (!ClothBoneContains(weighted.View(), bone)) {
                    if (auto pushed = weighted.TryPushBack(bone); !pushed) {
                        return Result<int32>::Failure(pushed.Error());
                    }
                }
            }
        }
    }

    if (weighted.IsEmpty()) {
        return Result<int32>::Success(0);
    }

    // 경로(루트 → 가중 본)를 평평하게 둔다. 본 i ≥ 1의 부모는 i보다 작아 루트 0에서 끝난다.
    Array<int32> paths(scratch);
    Array<usize> starts(scratch);
    for (const int32 leaf : weighted) {
        if (auto pushed = starts.TryPushBack(paths.Size()); !pushed) {
            return Result<int32>::Failure(pushed.Error());
        }

        const usize begin = paths.Size();
        int32 current = leaf;
        if (auto pushed = paths.TryPushBack(current); !pushed) {
            return Result<int32>::Failure(pushed.Error());
        }

        while (current != 0 && current != NoParentBone) {
            current = bones.bones[static_cast<usize>(current)].parentIndex;
            if (auto pushed = paths.TryPushBack(current); !pushed) {
                return Result<int32>::Failure(pushed.Error());
            }
        }

        // 뒤집어 루트부터 둔다(UE Algo::Reverse).
        for (usize left = begin, right = paths.Size() - 1; left < right; ++left, --right) {
            const int32 swapped = paths[left];
            paths[left] = paths[right];
            paths[right] = swapped;
        }
    }

    const usize pathCount = starts.Size();
    auto pathView = [&](usize path) noexcept {
        const usize begin = starts[path];
        const usize end = path + 1 < pathCount ? starts[path + 1] : paths.Size();
        return Span<const int32>(paths.Data() + begin, end - begin);
    };

    // 첫 경로를 앞에서부터 보며 다른 모든 경로에 있는 동안 기준 본으로 둔다.
    int32 reference = 0;
    for (const int32 query : pathView(0)) {
        bool common = true;
        for (usize path = 1; path < pathCount && common; ++path) {
            common = ClothBoneContains(pathView(path), query);
        }

        if (!common) {
            break;
        }

        reference = query;
    }

    return Result<int32>::Success(reference);
}

int32 CountClothFixedVertices(Span<const ClothTargetWeights> maps) noexcept {
    const ClothTargetWeights* maxDistances =
        FindClothWeightMap(maps, ClothWeightTarget::MaxDistance);
    if (maxDistances == nullptr) {
        return 0;
    }

    int32 fixed = 0;
    for (const float value : maxDistances->values) {
        if (value < ClothFixedVertexThreshold) {
            ++fixed;
        }
    }

    return fixed;
}

} // namespace rocks
