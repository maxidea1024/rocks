#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.h>
#include <Mesh/SkeletalMesh/Clothing/ClothSharedConfig.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingLod.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>

// 스킨 메시가 가진 천 하나다(Docs/Design/ClothSimulation 2.2절·7.2절, UE UClothingAssetCommon —
// CRC/Public/ClothingAsset.h). UE는 메시 package 안 subobject지만 Rocks는 메시의 값이다(CXD3).
namespace rocks {

// 메시 LOD가 천 LOD를 쓰지 않음을 나타내는 lodMap 값이다(UE INDEX_NONE).
ROCKS_CONSTANT inline constexpr int32 ClothNoLod = -1;

// 이름·충돌 physics asset·설정 둘·LOD·메시 LOD → 천 LOD 표·쓰는 본·기준 본이다. 참조 struct라
// 메시 필드는 StructRefArray<ClothingData>다(physicsAsset 쓰기는 Registry SetElementReference).
// 검증은 ValidateSkeletalMeshClothing·ValidateClothingData(SkeletalMeshClothingValidation.h)다.
//
// 사용 예:
//   const SkeletalMesh& mesh = ...;
//   for (usize i = 0; i < mesh.clothing.Size(); ++i) {
//       const ClothingData& cloth = mesh.clothing[i];
//   }
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다(참조 필드 쓰기는 Registry가 한다).
ROCKS_STRUCT()
struct ClothingData {
    ROCKS_GENERATED_BODY()

    explicit ClothingData(Allocator& allocator) noexcept
        : lods(allocator), lodMap(allocator), usedBoneNames(allocator), usedBoneIndices(allocator) {
    }

    // 메시 안에서 유일한 이름이다(interactor 찾기 — UE 에셋 객체 이름).
    ROCKS_PROPERTY(Edit, Category = "Clothing") Name name;
    // 충돌 원소를 뽑을 physics asset이다(Hard — UE PhysicsAsset). 비면 자기 충돌체가 없다.
    ROCKS_PROPERTY(Edit, Category = "Clothing") ObjectRef<PhysicsAsset> physicsAsset;
    ROCKS_PROPERTY(Edit, Category = "Clothing", FlattenStruct) ClothConfig config;
    ROCKS_PROPERTY(Edit, Category = "Clothing") ClothSharedConfig sharedConfig;
    ROCKS_PROPERTY() Array<ClothingLod> lods;
    // 메시 LOD마다 천 LOD 번호다(ClothNoLod = 쓰지 않음). 길이 = 메시 LOD 수(쿠킹은 쿠킹 LOD 수).
    ROCKS_PROPERTY() Array<int32> lodMap;
    // boneData 영향 번호가 가리키는 본 이름·메시 본 번호다(같은 순서 — 쿠킹이 번호를 굽는다).
    ROCKS_PROPERTY() Array<Name> usedBoneNames;
    ROCKS_PROPERTY() Array<int32> usedBoneIndices;
    // 시뮬레이션 출력 공간의 본이다(메시 본 번호 — UE ReferenceBoneIndex, 1.5절).
    ROCKS_PROPERTY() int32 referenceBoneIndex = 0;
};

} // namespace rocks
