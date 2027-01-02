#include <FoliageTools/Stroke/FoliageBaseChange.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <World/World.h>

namespace rocks {

Result<void> ApplyFoliageBaseChange(World& world, const FoliageBaseChange& change,
                                    bool toBefore) noexcept {
    return world.With<FoliageCellComponent>(change.cell, [&](FoliageCellComponent& cell) noexcept {
        return cell.SetBase(change.base, toBefore ? change.before : change.after);
    });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
