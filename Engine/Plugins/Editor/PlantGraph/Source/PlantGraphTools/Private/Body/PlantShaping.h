#pragma once

#include <Core/Result.h>
#include <PlantGraph/Body/PlantShapingSettings.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

namespace rocks::plant {

// 가지를 잡음으로 구부리고 부드럽게 한다(Docs/Design/Foliage 17.5절 — UE ApplyNoiseToSkeleton).
// 붙은 가지는 부모를 따라 움직인다. 바뀐 것이 있으면 길이를 다시 잰다. 오류: 할당 실패.
ROCKS_PLANTGRAPHTOOLS_API Result<void> ShapePlantBranches(const PlantShapingSettings& settings,
                                                          const PlantSkeletonTree& tree,
                                                          PlantSkeleton& skeleton) noexcept;

} // namespace rocks::plant
