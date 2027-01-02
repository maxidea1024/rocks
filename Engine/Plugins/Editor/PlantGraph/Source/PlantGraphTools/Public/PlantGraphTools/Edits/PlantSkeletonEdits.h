#pragma once

#include <Core/Result.h>
#include <PlantGraph/Nodes/PlantCarveSettings.h>
#include <PlantGraph/Nodes/PlantGravitySettings.h>
#include <PlantGraph/Nodes/PlantRadiusSettings.h>
#include <PlantGraph/Nodes/PlantRemoveBranchesSettings.h>
#include <PlantGraph/Nodes/PlantRotateBranchesSettings.h>
#include <PlantGraph/Nodes/PlantScaleSettings.h>
#include <PlantGraph/Nodes/PlantSimplifySettings.h>
#include <PlantGraph/Nodes/PlantSlopeSettings.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

// 식물 그래프의 뼈대 고치기 노드의 계산이다(Docs/Design/Foliage 15.4절). UE ProceduralVegetation의
// 같은 이름의 노드를 따르고, 다른 곳은 그 절의 표에 있다.
//
// tree는 skeleton으로 만든 관계다. 점이나 가지를 빼는 계산(CarvePlant, RemovePlantBranches,
// SimplifyPlant) 뒤에는 다시 만든다. 설정은 그 형식의 Validate를 통과한 값이어야 한다.
//
// 사용 예:
//   PlantSkeletonTree tree(allocator);
//   PlantSkeletonFault fault;
//   if (auto built = tree.Build(skeleton, fault); !built) { ... }
//   if (auto bent = BendPlantByGravity(settings, tree, skeleton); !bent) { ... }
//
// 오류: 할당 실패. 성장 자료가 있어야 하는 계산에 없으면 NotReady. 실패하면 skeleton은 그대로다.
// 스레드: 아무 스레드에서나 부른다. skeleton은 부르는 동안 다른 스레드가 만지지 않는다.
namespace rocks::plant {

// 가는 가지부터 정한 방향이나 밝은 쪽으로 휜다. 굴광성에는 성장 자료가 있어야 한다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> BendPlantByGravity(const PlantGravitySettings& settings,
                                                          const PlantSkeletonTree& tree,
                                                          PlantSkeleton& skeleton) noexcept;

// 비탈에 기울이고 끝으로 갈수록 세운다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> TiltPlantOnSlope(const PlantSlopeSettings& settings,
                                                        const PlantSkeletonTree& tree,
                                                        PlantSkeleton& skeleton) noexcept;

// 가지를 부모를 축으로 돌린다. 성장 자료가 있어야 한다.
ROCKS_PLANTGRAPHTOOLS_API Result<void>
RotatePlantBranches(const PlantRotateBranchesSettings& settings, const PlantSkeletonTree& tree,
                    PlantSkeleton& skeleton) noexcept;

// 식물마다 밑동을 중심으로 키운다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> ScalePlant(const PlantScaleSettings& settings,
                                                  const PlantSkeletonTree& tree,
                                                  PlantSkeleton& skeleton) noexcept;

// 굵기를 다시 정한다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> RecomputePlantRadius(const PlantRadiusSettings& settings,
                                                            const PlantSkeletonTree& tree,
                                                            PlantSkeleton& skeleton) noexcept;

// 끝이나 밑동부터 잘라 낸다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> CarvePlant(const PlantCarveSettings& settings,
                                                  const PlantSkeletonTree& tree,
                                                  PlantSkeleton& skeleton) noexcept;

// 짧거나 가늘거나 그늘진 가지를 그 아래와 함께 뺀다. 빛과 나이에는 성장 자료가 있어야 한다.
ROCKS_PLANTGRAPHTOOLS_API Result<void>
RemovePlantBranches(const PlantRemoveBranchesSettings& settings, const PlantSkeletonTree& tree,
                    PlantSkeleton& skeleton) noexcept;

// 갈라지는 점 사이의 점을 모양이 달라지지 않는 만큼 줄인다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> SimplifyPlant(const PlantSimplifySettings& settings,
                                                     const PlantSkeletonTree& tree,
                                                     PlantSkeleton& skeleton) noexcept;

} // namespace rocks::plant
