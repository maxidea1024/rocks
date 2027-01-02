#include <FoliageTools/Stroke/FoliageVolumeChange.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <World/World.h>

namespace rocks {

Result<void> ApplyFoliageVolumeChange(World& world, const FoliageVolumeChange& change,
                                      bool toBefore) noexcept {
    return world.With<FoliageCellComponent>(change.cell, [&](FoliageCellComponent& cell) noexcept {
        return cell.SetVolume(change.volume, toBefore ? change.before : change.after);
    });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
