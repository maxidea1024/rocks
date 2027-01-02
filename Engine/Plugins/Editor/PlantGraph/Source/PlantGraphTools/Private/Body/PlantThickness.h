#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <PlantGraph/Body/PlantBranchRadiusSettings.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

// 메시를 만들기 전의 굵기다(Docs/Design/Foliage 17.4절).
namespace rocks::plant {

// 점의 굵기를 settings대로 고친다. 오류: 다빈치 규칙에 성장 자료가 없으면 NotReady, 할당 실패.
ROCKS_PLANTGRAPHTOOLS_API Result<void>
ShapePlantThickness(const PlantBranchRadiusSettings& settings, const PlantSkeletonTree& tree,
                    PlantSkeleton& skeleton) noexcept;

// 가지마다 시작하는 굵기를 out에 쓴다. 점을 더한 뒤에 재면 값이 달라진다. 오류: 할당 실패.
ROCKS_PLANTGRAPHTOOLS_API Result<void> MeasureBaseRadii(const PlantSkeletonTree& tree,
                                                        const PlantSkeleton& skeleton,
                                                        Array<float>& out) noexcept;

} // namespace rocks::plant
