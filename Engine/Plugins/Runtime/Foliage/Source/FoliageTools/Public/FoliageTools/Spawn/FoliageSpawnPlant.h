#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 퍼뜨린 숲의 식물 하나다(Docs/Design/Foliage 13.3절). 아직 땅에 심기 전이라 높이가 없다.
struct FoliageSpawnPlant {
    // 자리(cm)다. SimulateFoliageTile의 결과는 타일의 왼쪽 아래 모서리에서, JoinFoliageTiles의
    // 결과는 World 원점에서 잰다.
    Vec2d place{};
    // 어느 씨앗에서 났는지로 정한 수다. 이 식물의 모든 난수가 여기서 나온다. 다른 식물이 늘거나
    // 죽어도 그대로다.
    uint64 key = 0;
    float age = 0.0f;
    float scale = 1.0f;
    // FoliageSpawnPlan::types의 번호다.
    uint32 type = 0;
};

} // namespace rocks
