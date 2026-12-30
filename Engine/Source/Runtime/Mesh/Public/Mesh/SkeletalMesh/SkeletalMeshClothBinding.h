#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 원본 LOD 섹션 하나의 천 바인딩이다(Docs/Design/ClothSimulation 7.7절, UE
// FSkelMeshSourceSectionUserData::ClothingData·CorrespondClothAssetIndex). 쿠킹(CX2)이 이 값으로
// SkinnedRenderLod::clothSections를 만든다.
namespace rocks {

// section번 섹션(빌드 섹션 = 원본 다각형 묶음 번호 — UE OriginalDataSectionIndex)을 dataIndex번
// 천의 clothLod번 LOD에 묶는다. clothLod는 그 천 lodMap[원본 LOD]와 같아야 한다. section이 빌드
// 섹션 수 안인지는 쿠킹이 본다(원본만으로는 알 수 없다 — 생성 LOD·baked 원본).
//
// 사용 예:
//   SkeletalMeshClothBinding binding;
//   binding.section = 2;          // 치마 다각형 묶음
//   binding.dataIndex = 0;        // mesh.clothing[0]
//   binding.clothLod = 0;         // mesh.clothing[0].lodMap[0]
//   (void)mesh.sourceLods[0].clothBindings.TryPushBack(binding);
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct SkeletalMeshClothBinding {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() uint32 section = 0;
    ROCKS_PROPERTY() uint32 dataIndex = 0;
    ROCKS_PROPERTY() uint32 clothLod = 0;
};

} // namespace rocks
