#pragma once

#include <PlantGraph/Distribution/PlantConditionValues.h>
#include <PlantGraphTools/Graph/PlantValue.h>

namespace rocks::plant {

// 붙일 작은 나무의 목록 한 줄이다(Docs/Design/Foliage 17.17절).
struct PlantGraftPaletteItem {
    // 뼈대다. 가리개면 비었다.
    PlantValue plant;
    PlantConditionValues conditions;
};

} // namespace rocks::plant
