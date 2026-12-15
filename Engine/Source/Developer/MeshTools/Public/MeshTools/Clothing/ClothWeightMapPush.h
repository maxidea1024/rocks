#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/Clothing/ClothTargetWeights.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightMap.h>

// 천 쿠킹의 weight map 밀어 넣기와 찾기다(Docs/Design/ClothSimulation 8.3절 1 — UE
// FClothLODDataCommon::PushWeightsToMesh).
namespace rocks {

// 칠한 map(painted)에서 켜진 것만 대상별로 out에 넣는다. 같은 대상이 여럿이면 뒤 것이 이기고, 대상
// None은 건너뛴다. out은 먼저 비우고 대상 오름차순으로 채운다. vertexCount는 그 천 LOD의 sim 정점
// 수다.
//
// 사용 예(쿠킹 천 LOD 하나):
//   if (auto pushed = PushClothWeightMaps(lod.weightMaps.View(), vertexCount,
//                                         lod.simMesh.weightMaps); !pushed) { ... }
//
// 오류: 켜진 map의 값 수가 vertexCount와 다르면 InvalidArgument(처리기가 InvalidSetting으로
// 알린다), 할당 실패. 실패하면 out은 부분적으로 채워질 수 있다.
ROCKS_MESHTOOLS_API Result<void> PushClothWeightMaps(Span<const ClothWeightMap> painted,
                                                     uint32 vertexCount,
                                                     Array<ClothTargetWeights>& out) noexcept;

// maps에서 target 대상 map을 찾는다(없으면 nullptr). maps는 PushClothWeightMaps 결과처럼 대상이
// 겹치지 않는 목록이다.
ROCKS_MESHTOOLS_API const ClothTargetWeights*
FindClothWeightMap(Span<const ClothTargetWeights> maps, ClothWeightTarget target) noexcept;

} // namespace rocks
