#include <MeshTools/SkeletalMeshLodPresetValues.h>

#include <Core/Move.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.generated.h>
#include <Object/ValueCopy.h>

// LOD 설정 에셋이 바꿀 수 있는 메시 값의 사본이다(Docs/Design/MeshAnimationAssets 6.9.3절).
namespace rocks {

Result<void> SkeletalMeshLodPresetValues::Copy(const SkeletalMesh& mesh) noexcept {
    if (auto copied = detail::TryCopyValue(sourceLods_, mesh.sourceLods, allocator_); !copied) {
        return copied;
    }

    if (auto copied = detail::TryCopyValue(sectionInfo_, mesh.sectionInfo, allocator_); !copied) {
        return copied;
    }

    if (auto copied = detail::TryCopyValue(minLod_, mesh.minLod, allocator_); !copied) {
        return copied;
    }

    for (usize index = 0; index < mesh.clothing.Size(); ++index) {
        const ClothingData& from = mesh.clothing[index];
        ClothValues cloth(allocator_);
        cloth.referenceBoneIndex = from.referenceBoneIndex;
        if (!cloth.lodMap.TryAppend(from.lodMap.View()) || !cloths_.TryPushBack(Move(cloth))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

void SkeletalMeshLodPresetValues::Swap(SkeletalMesh& mesh) noexcept {
    detail::SwapValues(mesh.sourceLods, sourceLods_);
    detail::SwapValues(mesh.sectionInfo, sectionInfo_);
    detail::SwapValues(mesh.minLod, minLod_);
    for (usize index = 0; index < cloths_.Size(); ++index) {
        ClothingData& cloth = mesh.clothing[index];
        detail::SwapValues(cloth.lodMap, cloths_[index].lodMap);
        detail::SwapValues(cloth.referenceBoneIndex, cloths_[index].referenceBoneIndex);
    }
}

} // namespace rocks
