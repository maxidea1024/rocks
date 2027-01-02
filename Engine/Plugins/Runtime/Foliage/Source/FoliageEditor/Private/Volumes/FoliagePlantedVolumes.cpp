#include "FoliagePlantedVolumes.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Optional.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageHash.h>
#include <FoliageTools/Spawn/FoliageVolumeRows.h>
#include <World/World.h>

namespace rocks {

namespace {

// 엔티티 번호가 entity인 볼륨을 아는 칸들의 모습이다. 칸이나 볼륨의 줄이나 묶음이 바뀌면 달라진다.
// 칸을 모으지 못하면 비어 있다.
Optional<uint64> StampVolumeCells(World& world, const Guid& entity) noexcept {
    const auto* const foliage = world.GetSubsystem<FoliageWorldSubsystem>();
    Array<ObjectHandle> cells(FoliageAllocator());
    if (foliage == nullptr || !foliage->AppendCells(cells)) {
        return {};
    }

    uint64 stamp = 0;
    for (const ObjectHandle cell : cells) {
        (void)world.With<FoliageCellComponent>(
            cell, [&](const FoliageCellComponent& component) noexcept {
                bool isKnown = false;
                for (usize row = 0; row < component.Volumes().Size(); ++row) {
                    if (component.Volumes()[row].entity == entity) {
                        isKnown = true;
                        stamp = AddFoliageHash(stamp, row);
                    }
                }

                if (!isKnown) {
                    return;
                }

                stamp = AddFoliageHash(stamp, Hash<ObjectHandle>{}(cell));
                for (usize block = 0; block < component.Blocks().Size(); ++block) {
                    stamp =
                        AddFoliageHash(stamp, component.BlockRevision(static_cast<uint32>(block)));
                }
            });
    }

    return stamp;
}

} // namespace

bool FoliagePlantedVolumes::HasPlants(World& world, ObjectHandle volume) noexcept {
    const Guid entity = world.GetEntityId(volume);
    const Optional<uint64> stamp =
        entity != Guid{} ? StampVolumeCells(world, entity) : Optional<uint64>();
    if (!stamp) {
        return false;
    }

    if (const Known* const known = known_.Find(volume);
        known != nullptr && known->stamp == *stamp) {
        return known->hasPlants;
    }

    ++searches_;
    const Known found{*stamp, HasFoliageVolumePlants(world, volume)};
    if (known_.Count() >= MaxKnown) {
        known_.Clear();
    }

    // 적지 못하면 다음에 다시 본다.
    (void)known_.InsertOrAssign(volume, found);
    return found.hasPlants;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
