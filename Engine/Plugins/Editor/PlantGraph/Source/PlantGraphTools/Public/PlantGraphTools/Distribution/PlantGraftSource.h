#pragma once

#include <PlantGraph/Distribution/PlantConditionValues.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

namespace rocks::plant {

// 붙일 수 있는 뼈대 하나다(Docs/Design/Foliage 17.17절). 그 안의 식물마다 후보 하나다. 가리키는
// 것은 부르는 동안 살아 있어야 한다.
struct PlantGraftSource {
    // 가리개면 null이다. 그 자리는 비운다.
    const PlantSkeleton* skeleton = nullptr;
    // skeleton의 관계다.
    const PlantSkeletonTree* tree = nullptr;
    PlantConditionValues conditions;
};

} // namespace rocks::plant
