#pragma once

#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Object/AssetId.h>

// 스킨 메시 임포트 명세의 천 하나다(Docs/Design/MeshAnimationAssets 6.7.3절 6 — UE
// UClothingAssetCommon). 서비스가 data를 메시 할당기로 깊게 복사하고(EditorOnly 칠한 map 포함)
// physicsAsset을 Hard 참조로 건다.
//
// 사용 예(임포터 Import 안 — 천 하나를 LOD 0의 섹션 1에 묶는다):
//   ClothingData cape(allocator);              // 임포터 할당기 — 이름·설정·LOD·lodMap을 채운다
//   SkeletalMeshImportCloth cloths[] = {{&cape, physicsAssetId}};
//   const SkeletalMeshClothBinding bindings[] = {{1, 0, 0}};   // section, dataIndex, clothLod
//   lod.clothBindings = Span<const SkeletalMeshClothBinding>(bindings);
//   spec.clothing = Span<const SkeletalMeshImportCloth>(cloths);
namespace rocks {

// data와 그것이 가리키는 배열은 ImportSkeletalMesh가 끝날 때까지 산다.
struct SkeletalMeshImportCloth {
    // 천 값이다(null이면 InvalidSetting). physicsAsset 칸은 비어 있어야 한다(ObjectRef는 Registry만
    // 쓴다 — 참조는 아래 id로 넘긴다).
    const ClothingData* data = nullptr;
    // 천 충돌을 뽑을 physics asset이다(null이면 없음 — 천이 충돌 없이 돈다).
    AssetId physicsAsset{};
};

} // namespace rocks
