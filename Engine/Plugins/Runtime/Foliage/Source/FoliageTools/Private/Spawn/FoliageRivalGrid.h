#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnFight.h"
#include "FoliageSpawnGrid.h"

namespace rocks {

// 식물이 겨룰 수 있는 이웃만 찾는 격자다(Docs/Design/Foliage 13.3절의 이웃 찾기).
//
// 그늘에서 자라는 두 식물은 그늘로 겨루지 않으므로 줄기(충돌 반지름)만 견준다. 그늘 반지름으로
// 찾으면 5 cm 풀이 둘레 2 m의 풀을 모두 보게 되어, 풀밭에서 수십 배 느리다.
//
// 식물의 번호는 부르는 쪽의 것이고 0부터 빽빽하다.
//
// 사용 예:
//   FoliageRivalGrid grid(plan);
//   auto added = grid.Add(0, plant);
//   grid.ForEachRival(other, [&](uint32 number) { ...; return true; });
class FoliageRivalGrid {
public:
    // plan은 이 객체보다 오래 살아야 한다. 종류는 Reset 앞에서 다 더해져 있어야 한다.
    ROCKS_FOLIAGETOOLS_API explicit FoliageRivalGrid(const FoliageSpawnPlan& plan) noexcept;

    // 모두 비운다.
    void Reset() noexcept;

    // 식물을 지금 배율로 넣는다. 오류: 할당 실패.
    ROCKS_FOLIAGETOOLS_API Result<void> Add(uint32 number, const FoliageSpawnPlant& plant) noexcept;

    // 넣은 식물을 뺀다. 없는 번호면 아무 일도 하지 않는다.
    ROCKS_FOLIAGETOOLS_API void Remove(uint32 number) noexcept;

    // plant와 겹쳐서 어느 한쪽이 질 수 있는 식물마다 visit(번호)를 한 번 부른다. 실제로 지는지는
    // LosesFoliageFight로 잰다. visit이 false를 돌려주면 멈춘다. 도는 동안 바꾸지 않는다.
    template <typename Visit>
    void ForEachRival(const FoliageSpawnPlant& plant, Visit&& visit) const noexcept {
        const double reach = FoliageReach(plan_, plant);
        if (!open_.ForEachNear(plant.place, reach, visit)) {
            return;
        }

        if (GrowsInShade(plant)) {
            (void)stems_.ForEachNear(plant.place, StemOf(plant), visit);
        } else {
            (void)shaded_.ForEachNear(plant.place, reach, visit);
        }
    }

private:
    bool GrowsInShade(const FoliageSpawnPlant& plant) const noexcept {
        return plan_.types[plant.type].canGrowInShade;
    }

    double StemOf(const FoliageSpawnPlant& plant) const noexcept {
        return static_cast<double>(plan_.types[plant.type].collisionRadius) *
               static_cast<double>(plant.scale);
    }

    const FoliageSpawnPlan& plan_;
    // 그늘에서 자라지 못하는 종류가 있는지다. 없으면 shaded_를 쓰지 않는다.
    bool hasOpen_ = false;
    // 그늘에서 자라지 못하는 식물이다. 충돌과 그늘 가운데 큰 원으로 넣는다.
    FoliageSpawnGrid open_;
    // 그늘에서 자라는 식물이다. 같은 식물을 큰 원으로 shaded_에, 충돌의 원으로 stems_에 넣는다.
    FoliageSpawnGrid shaded_;
    FoliageSpawnGrid stems_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
