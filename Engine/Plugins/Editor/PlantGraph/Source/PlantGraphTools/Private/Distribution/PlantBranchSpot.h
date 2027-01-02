#pragma once

#include "../Growth/PlantGrowthState.h"

#include <Core/Math/Vector3.h>

namespace rocks::plant {

// 가지 위의 자리 하나의 값이다(Docs/Design/Foliage 17.13절).
struct PlantBranchSpot {
    PlantBudFrame frame;
    Vec3 lightOptimal;
    Vec3 lightSuboptimal;
    Vec3 position;
    float radius = 0.0f;
    float lengthFromRoot = 0.0f;
    float ethylene = 0.0f;
    float light = 0.0f;
    float health = 0.0f;
    float generation = 0.0f;
    uint32 segment = 0;
    float fraction = 0.0f;
};

} // namespace rocks::plant
