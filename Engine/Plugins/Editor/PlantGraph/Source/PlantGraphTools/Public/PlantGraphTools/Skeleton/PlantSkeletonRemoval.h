#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

namespace rocks::plant {

// removePoints와 removeBranches에 참인 점과 가지를 뺀다(Docs/Design/Foliage 15.2절). 배열의 길이는
// 뼈대의 points, branches와 같다. 번호(budNumber, number)는 그대로이고 색인만 당겨진다.
//
// - 가지를 빼면 그 아래 가지도 빠진다. 줄기를 빼면 식물이 없어진다.
// - 가지의 첫 점(부모와 나눠 쓰는 점)이 빠지면 그 가지도 빠진다.
// - 줄기가 아닌 가지의 점이 첫 점만 남으면 그 가지도 빠진다.
//
// tree는 고치기 전의 skeleton으로 만든 것이다. 부른 뒤에는 쓸 수 없다. 오류: 배열의 길이가 다르면
// InvalidArgument, 할당 실패. 실패하면 skeleton은 그대로다.
//
// 사용 예(가지 하나와 그 아래를 뺀다):
//   removeBranches[branch] = true;
//   if (auto removed = RemoveFromPlantSkeleton(skeleton, tree, removePoints, removeBranches);
//       !removed) { ... }
ROCKS_PLANTGRAPHTOOLS_API Result<void>
RemoveFromPlantSkeleton(PlantSkeleton& skeleton, const PlantSkeletonTree& tree,
                        Span<const bool> removePoints, Span<const bool> removeBranches) noexcept;

} // namespace rocks::plant
