#pragma once

#include <Core/Result.h>
#include <PlantGraph/Nodes/PlantBoneReductionSettings.h>
#include <PlantGraphTools/Body/PlantBody.h>
#include <PlantGraphTools/Bones/PlantBones.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

// Bone Reduction 노드의 계산이다(Docs/Design/Foliage 18장 — UE FBoneFacade).
namespace rocks::plant {

// body에 놓을 본을 만들어 bones에 넣는다. 빈 나무면 뿌리 본 하나다.
//
// tree: body.skeleton의 관계다.
//
// 오류: settings가 Validate를 통과하지 못하면 InvalidArgument. 본이 PlantBones::MaxBones를 넘으면
// CapacityExceeded. 할당 실패. 실패하면 bones는 그대로다.
//
// 사용 예:
//   PlantBones bones(allocator);
//   if (auto built = BuildPlantBones(settings, value.Body(), value.BodyTree(), bones); !built) {
//       return built;
//   }
//
// 스레드: 아무 스레드에서나 부른다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> BuildPlantBones(const PlantBoneReductionSettings& settings,
                                                       const PlantBody& body,
                                                       const PlantSkeletonTree& tree,
                                                       PlantBones& bones) noexcept;

} // namespace rocks::plant
