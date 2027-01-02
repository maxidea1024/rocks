#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Interval.h>
#include <Core/Result.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

// 뼈대 고치기 계산이 함께 쓰는 잰 값이다(Docs/Design/Foliage 15.4절).
namespace rocks::plant {

// value가 range에서 놓인 자리를 0과 1 사이로 낸다. 길이가 0인 구간이면 value가 끝 이상일 때 1,
// 아니면 0이다(UE FMath::GetMappedRangeValueClamped).
float FractionWithin(Interval<float> range, float value) noexcept;

// 점마다 밑동에서 1, 가지의 끝에서 0인 값을 out에 쓴다. 가지는 붙은 점의 값에서 시작하고, 사이는
// 점의 차례로 고르게 나눈다(UE ComputePointPlantGradient).
Result<void> MeasurePlantGradient(const PlantSkeleton& skeleton, const PlantSkeletonTree& tree,
                                  Array<float>& out) noexcept;

// 줄기가 아닌 가지의 밑동 굵기다. 첫 점은 부모의 점이라 다음 두 점에서 이어 구한다(UE
// GetBranchPointScale).
ROCKS_PLANTGRAPHTOOLS_API float BranchBaseRadius(const PlantSkeleton& skeleton,
                                                 const PlantSkeletonTree& tree,
                                                 uint32 branch) noexcept;

} // namespace rocks::plant
