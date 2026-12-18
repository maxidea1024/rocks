#include <Core/Assert.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingDataCopy.h>

namespace rocks {

namespace {

Result<void> CopyClothTethers(const ClothTethers& from, ClothTethers& to) noexcept {
    to.tethers.Clear();
    to.batchStarts.Clear();
    if (auto copied = to.tethers.TryAppend(from.tethers.View()); !copied) {
        return copied;
    }

    return to.batchStarts.TryAppend(from.batchStarts.View());
}

Result<void> CopyClothSimMesh(const ClothSimMesh& from, ClothSimMesh& to) noexcept {
    if (!to.positions.TryAppend(from.positions.View()) ||
        !to.normals.TryAppend(from.normals.View()) || !to.indices.TryAppend(from.indices.View()) ||
        !to.boneData.TryAppend(from.boneData.View()) ||
        !to.selfCollisionVertices.TryAppend(from.selfCollisionVertices.View()) ||
        !to.weightMaps.TryReserve(from.weightMaps.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const ClothTargetWeights& source : from.weightMaps) {
        ClothTargetWeights weights(to.weightMaps.GetAllocator());
        weights.target = source.target;
        if (auto copied = weights.values.TryAppend(source.values.View()); !copied) {
            return copied;
        }

        // 용량을 앞에서 잡았다.
        (void)to.weightMaps.TryPushBack(Move(weights));
    }

    if (auto copied = CopyClothTethers(from.euclideanTethers, to.euclideanTethers); !copied) {
        return copied;
    }

    if (auto copied = CopyClothTethers(from.geodesicTethers, to.geodesicTethers); !copied) {
        return copied;
    }

    to.maxBoneWeights = from.maxBoneWeights;
    to.fixedVertexCount = from.fixedVertexCount;
    return Result<void>::Success();
}

// ClothingData·ClothingSimulationData가 같은 이름으로 든 실행 칸을 복사한다.
template <typename To>
Result<void> CopyClothingRuntimeFields(const ClothingData& from, To& to) noexcept {
    Allocator& allocator = to.lods.GetAllocator();
    to.name = from.name;
    to.config = from.config;
    to.sharedConfig = from.sharedConfig;
    to.referenceBoneIndex = from.referenceBoneIndex;
    to.lods.Clear();
    to.lodMap.Clear();
    to.usedBoneNames.Clear();
    to.usedBoneIndices.Clear();
    if (!to.lodMap.TryAppend(from.lodMap.View()) ||
        !to.usedBoneNames.TryAppend(from.usedBoneNames.View()) ||
        !to.usedBoneIndices.TryAppend(from.usedBoneIndices.View()) ||
        !to.lods.TryReserve(from.lods.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const ClothingLod& source : from.lods) {
        ClothingLod lod(allocator);
        if (auto copied = CopyClothSimMesh(source.simMesh, lod.simMesh); !copied) {
            return copied;
        }

        lod.useMultipleInfluences = source.useMultipleInfluences;
        lod.skinningKernelRadius = source.skinningKernelRadius;
        lod.smoothTransition = source.smoothTransition;
        if (!lod.transitionUpSkinData.TryAppend(source.transitionUpSkinData.View()) ||
            !lod.transitionDownSkinData.TryAppend(source.transitionDownSkinData.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 용량을 앞에서 잡았다.
        (void)to.lods.TryPushBack(Move(lod));
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CopyClothingData(const ClothingData& from, ClothingData& to) noexcept {
    // ObjectRef는 Registry만 쓴다(대입이 없다). 새로 만든 값에만 복사한다.
    ROCKS_ASSERT(to.physicsAsset.Handle().IsNull());
    return CopyClothingRuntimeFields(from, to);
}

Result<void> CopyClothingSimulationData(const ClothingData& from,
                                        ClothingSimulationData& to) noexcept {
    return CopyClothingRuntimeFields(from, to);
}

} // namespace rocks
