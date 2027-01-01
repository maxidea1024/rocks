#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Curves/TangentCurve.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Spawn/FoliageSpawnBox.h>

namespace rocks {

// 막는 볼륨(FoliageBlockingVolume) 하나의 값이다.
struct FoliageSpawnBlocker {
    FoliageSpawnBox box;
    // 막는 볼륨의 엔티티 번호다. 난수의 씨앗이라 다른 볼륨을 더해도 이 볼륨의 답은 그대로다.
    Guid entity;
    bool useFalloffCurve = false;
    // 가운데에서의 거리(0–1)마다 그래도 심을 확률이다.
    TangentCurve falloffCurve{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
