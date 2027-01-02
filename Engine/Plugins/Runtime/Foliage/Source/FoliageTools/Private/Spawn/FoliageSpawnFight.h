#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <FoliageTools/Spawn/FoliageSpawnPlan.h>
#include <FoliageTools/Spawn/FoliageSpawnPlant.h>

namespace rocks {

// 식물이 다른 식물에 닿을 수 있는 거리다(충돌과 그늘 가운데 큰 반지름, 지금 배율).
inline double FoliageReach(const FoliageSpawnPlan& plan, const FoliageSpawnPlant& plant) noexcept {
    return static_cast<double>(plan.types[plant.type].ReachRadius()) *
           static_cast<double>(plant.scale);
}

// weak이 strong보다 약하면 음수, 세면 양수, 값이 모두 같으면 0이다. 겹침 우선순위, 나이, 배율의
// 차례로 견준다. 0일 때의 차례는 부르는 쪽이 정한다.
int32 CompareFoliageStrength(const FoliageSpawnPlan& plan, const FoliageSpawnPlant& weak,
                             const FoliageSpawnPlant& strong) noexcept;

// 더 약한 weak이 strong과 겹쳐서 없어지는지다. 충돌 반지름이 닿거나, 그늘 반지름이 닿고 weak이
// 그늘에서 자라지 못하는 종류일 때다.
bool LosesFoliageFight(const FoliageSpawnPlan& plan, const FoliageSpawnPlant& weak,
                       const FoliageSpawnPlant& strong) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
