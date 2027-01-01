// 식물이 겨룰 수 있는 이웃만 찾는 격자(Docs/Design/Foliage 13.3절).
#include "FoliageRivalGrid.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

namespace {

// 가장 고운 칸은 타일을 이만큼으로 나눈 것이다.
constexpr double FoliageCellsPerTile = 1024.0;

} // namespace

FoliageRivalGrid::FoliageRivalGrid(const FoliageSpawnPlan& plan) noexcept : plan_(plan) {
    Reset();
}

void FoliageRivalGrid::Reset() noexcept {
    hasOpen_ = false;
    for (const FoliageSpawnTypeValues& type : plan_.types) {
        hasOpen_ = hasOpen_ || !type.canGrowInShade;
    }

    const double finest = plan_.tileSize / FoliageCellsPerTile;
    open_.Reset(finest);
    shaded_.Reset(finest);
    stems_.Reset(finest);
}

Result<void> FoliageRivalGrid::Add(uint32 number, const FoliageSpawnPlant& plant) noexcept {
    const double reach = FoliageReach(plan_, plant);
    if (!GrowsInShade(plant)) {
        return open_.Add(number, plant.place, reach);
    }

    if (hasOpen_) {
        if (auto added = shaded_.Add(number, plant.place, reach); !added) {
            return added;
        }
    }

    return stems_.Add(number, plant.place, StemOf(plant));
}

void FoliageRivalGrid::Remove(uint32 number) noexcept {
    open_.Remove(number);
    shaded_.Remove(number);
    stems_.Remove(number);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
