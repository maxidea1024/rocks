#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

class FoliageType;

// 이미 놓은 식생에 다시 적용할 항목이다(Docs/Design/Foliage 9.8절). FoliageType의 Reapply 범주를
// 복사한다.
struct FoliageReapplyRules {
    // 크기 항목은 크기를 묶는 방식에 맞춘다. 묶인 축은 하나라도 켜졌으면 함께 켜져, 다시 뽑은
    // 뒤에도 묶음이 풀리지 않는다. 충돌은 collisionWithWorld를 켠 종류에서만 켜진다.
    ROCKS_FOLIAGETOOLS_API static FoliageReapplyRules Of(const FoliageType& type) noexcept;

    // density 말고 켠 항목이 있는지다.
    ROCKS_FOLIAGETOOLS_API bool ChangesInstances() const noexcept;

    bool density = false;
    float densityFactor = 1.0f;
    bool radius = false;
    bool alignToNormal = false;
    bool randomYaw = false;
    bool randomPitch = false;
    bool scaleX = false;
    bool scaleY = false;
    bool scaleZ = false;
    bool zOffset = false;
    bool groundSlope = false;
    bool height = false;
    bool terrainLayers = false;
    bool vertexColor = false;
    bool collision = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
