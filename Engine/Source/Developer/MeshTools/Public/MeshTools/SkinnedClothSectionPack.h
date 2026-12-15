#pragma once

#include <Core/Containers/Span.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMapping.h>
#include <Mesh/SkeletalMesh/SkinnedClothSection.h>

// 스킨 LOD 패킹에 넘기는 천 섹션 하나다(Docs/Design/ClothSimulation 8.9절 4).
namespace rocks {

// section은 바인딩 값(sectionIndex·dataIndex·clothLod·influenceCount)이고 section.mappings는
// 패킹이 채운다(넘긴 값은 보지 않는다). mappings는 그 섹션 정점 [minVertex, maxVertex]의 매핑을
// 정점 순서·영향 순서로 담는다(길이 = 정점 수 × influenceCount — GenerateClothMeshToMeshMappings
// 결과 그대로).
//
// 사용 예(쿠킹 처리기):
//   SkinnedClothSectionPack pack;
//   pack.section.sectionIndex = binding.section;
//   pack.section.dataIndex = binding.cloth;
//   pack.section.clothLod = binding.clothLod;
//   pack.section.influenceCount = ClothRenderInfluencesSingle;
//   pack.mappings = mappings.View();
//
// 수명: mappings는 패킹이 끝날 때까지 살아야 한다(빌린다). 스레드: 값 타입이다.
struct SkinnedClothSectionPack {
    SkinnedClothSection section;
    Span<const ClothRenderMapping> mappings;
};

} // namespace rocks
