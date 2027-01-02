// 숲을 계산하는 일 하나(Docs/Design/Foliage 13.8절).
#include "FoliageSpawnWork.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnForest.h"

#include <Core/Move.h>
#include <FoliageTools/Spawn/FoliageTileSimulation.h>

namespace rocks {

void FoliageSpawnWork::Run() noexcept {
    if (area == NoArea) {
        auto made = SimulateFoliageTile(forest->plan, variant, cancel, {}, &crowdedType);
        error = made ? ErrorCode::None : made.Error();
        if (made) {
            tile = Move(made.Value());
        }

        return;
    }

    auto joined = JoinFoliageTiles(*forest->tiles, square, cancel);
    error = joined ? ErrorCode::None : joined.Error();
    if (joined) {
        spots = Move(joined.Value());
    } else if (const auto crowded = forest->tiles->CrowdedType()) {
        crowdedType = *crowded;
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
