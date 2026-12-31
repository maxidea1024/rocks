// 타일 하나의 숲(Docs/Design/Foliage 13.3절).
#include <FoliageTools/Spawn/FoliageTileSimulation.h>

#include "FoliageTileGrowth.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>

namespace rocks {

Result<FoliageSimulatedTile> SimulateFoliageTile(const FoliageSpawnPlan& plan, uint32 variant,
                                                 const CancelToken& cancel,
                                                 const FoliageSpawnLimits& limits,
                                                 uint32* crowdedType) noexcept {
    FoliageTileGrowth growth(plan, variant, cancel, limits);
    if (auto grown = growth.Run(); !grown) {
        if (crowdedType != nullptr && grown.Error() == ErrorCode::CapacityExceeded) {
            *crowdedType = growth.CrowdedType();
        }

        return Result<FoliageSimulatedTile>::Failure(grown.Error());
    }

    return growth.Take();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
