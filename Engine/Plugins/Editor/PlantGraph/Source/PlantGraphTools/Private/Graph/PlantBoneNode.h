#pragma once

#include <PlantGraph/Nodes/PlantBoneReductionSettings.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>

namespace rocks::plant {

// Bone Reduction 노드의 계산이다(Docs/Design/Foliage 18.1절). 나무와 잎은 들어온 값과 나눠 쓴다.
Result<PlantValue> RunBoneReduction(const PlantBoneReductionSettings& settings,
                                    PlantNodeCall& call) noexcept;

} // namespace rocks::plant
