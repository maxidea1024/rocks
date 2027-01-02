// 볼륨이 심은 식생 가리기(Docs/Design/Foliage 13.7절).
#include "FoliageVolumePlants.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

bool IsPlantOfFoliageVolumes(World& world, const FoliageWorldSubsystem* foliage,
                             const FoliageSurfaceItem& item,
                             const HashSet<FoliageRowKey>* volumes) noexcept {
    if (foliage == nullptr || volumes == nullptr || volumes->IsEmpty()) {
        return false;
    }

    const auto place = foliage->FindInstance(item.component, item.item);
    if (!place) {
        return false;
    }

    auto volume = world.With<FoliageCellComponent>(
        place->cell, [&place](const FoliageCellComponent& cell) noexcept {
            return place->block < cell.Blocks().Size() &&
                           place->index < cell.Blocks()[place->block].instances.Size()
                       ? cell.Blocks()[place->block].instances[place->index].volume
                       : FoliageInstance::NoVolume;
        });
    return volume && volume.Value() != FoliageInstance::NoVolume &&
           volumes->Contains(FoliageRowKey{place->cell, volume.Value()});
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
