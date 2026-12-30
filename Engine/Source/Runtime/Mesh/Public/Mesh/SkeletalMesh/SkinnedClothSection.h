#pragma once

#include <Base/Types.h>
#include <Mesh/Common/MeshRenderStream.h>
#include <Meta/Annotations.h>

// 쿠킹 LOD 섹션 하나의 천 바인딩과 렌더 매핑이다(Docs/Design/ClothSimulation 7.7절, UE
// FSkelMeshRenderSection::ClothingData·ClothMappingDataLODs[0] —
// SkeletalMeshLODRenderData.h:55–83).
namespace rocks {

// 매핑 하나의 byte 수다(UE FMeshToMeshVertData 크기 — Vec4 셋, uint16 넷, float 하나, 0 채움 4).
ROCKS_CONSTANT inline constexpr uint32 ClothRenderMappingBytes = 64;

// 렌더 정점 하나의 매핑 수다: 하나(기본) 또는 여럿(useMultipleInfluences — UE
// NUM_INFLUENCES_PER_VERTEX, ClothingMeshUtils.cpp:23).
ROCKS_CONSTANT inline constexpr uint32 ClothRenderInfluencesSingle = 1;
ROCKS_CONSTANT inline constexpr uint32 ClothRenderInfluencesMultiple = 5;

// sectionIndex번 섹션(그 LOD sections 번호 = 원본 다각형 묶음 번호)을 dataIndex번 천의 clothLod번
// LOD 결과에 얹는다. mappings는 LOD 덩어리 안 stream(형식 MeshRenderStreamNone)이고, 섹션 정점
// v(minVertex ≤ v ≤ maxVertex)의 매핑 k(< influenceCount)는 ((v − minVertex) × influenceCount + k)
// × ClothRenderMappingBytes에 있다(ClothRenderMappingCodec.h로 읽는다). 장치 없는 프로파일은 값만
// 남고 mappings가 빈다.
//
// 사용 예(렌더러):
//   for (const SkinnedClothSection& cloth : lod.clothSections) {
//       const MeshRenderSection& section = lod.sections[cloth.sectionIndex];
//       const uint8* first = bytes + cloth.mappings.offset;
//       ClothRenderMapping mapping = ReadClothRenderMapping(first);
//   }
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct SkinnedClothSection {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() uint32 sectionIndex = 0;
    ROCKS_PROPERTY() uint32 dataIndex = 0;
    ROCKS_PROPERTY() uint32 clothLod = 0;
    // ClothRenderInfluencesSingle 또는 ClothRenderInfluencesMultiple이다.
    ROCKS_PROPERTY() uint32 influenceCount = ClothRenderInfluencesSingle;
    ROCKS_PROPERTY() MeshRenderStream mappings;
};

} // namespace rocks
