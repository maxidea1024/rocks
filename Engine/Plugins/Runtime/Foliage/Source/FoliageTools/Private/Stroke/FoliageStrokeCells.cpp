// 획이 쓰는 칸과 바닥 찾기(Docs/Design/Foliage 9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Cells/FoliageCellAccess.h"
#include "../Cells/FoliageCellTable.h"
#include "FoliageStrokeState.h"

#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellActor.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Cells/FoliageCellGrid.h>
#include <FoliageTools/Cells/FoliageCellLookup.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>
#include <World/World.h>

namespace rocks {

ObjectHandle FoliageStroke::State::LevelFor(const FoliageSurfaceHit& hit) const noexcept {
    return settings.level.IsNull() ? FoliageLevelFor(world, hit.base) : settings.level;
}

bool FoliageStroke::State::CanEditCell(ObjectHandle cell) noexcept {
    return !EditableFoliageLevel(world, sink, cell).IsNull();
}

Result<ObjectHandle> FoliageStroke::State::CellAt(ObjectHandle level, const Vec3d& position,
                                                  FoliageCellTable* table) noexcept {
    using Out = Result<ObjectHandle>;
    auto number = FoliageCellGrid::CellAt(position, settings.gridSize);
    if (!number) {
        return Out::Failure(number.Error());
    }

    const CellSpot spot{level, number.Value()};
    ObjectHandle* known = cells.Find(spot);
    if (known == nullptr) {
        auto added = cells.Insert(spot, ObjectHandle{});
        if (!added) {
            return Out::Failure(added.Error());
        }

        known = cells.Find(spot);
    } else if (world.With<FoliageCellComponent>(*known, [](FoliageCellComponent&) noexcept {})) {
        // 획 도중에 지워진 칸이면 다시 찾는다.
        return Out::Success(*known);
    }

    if (auto reserved = spawnedCells.TryReserve(spawnedCells.Size() + 1); !reserved) {
        return Out::Failure(reserved.Error());
    }

    FoliageCellKey key;
    key.level = level;
    key.cell = number.Value();
    key.gridSize = settings.gridSize;
    key.runtimeGrid = settings.runtimeGrid;
    key.worldLayers = settings.worldLayers.View();
    auto actor = table != nullptr ? table->Find(key) : FindFoliageCell(world, key);
    if (!actor) {
        return actor;
    }

    if (actor.Value().IsNull()) {
        actor = sink.SpawnCell(world, key);
        if (!actor) {
            return actor;
        }

        (void)spawnedCells.TryPushBack(actor.Value());
        if (table != nullptr) {
            if (auto added = table->Add(key, actor.Value()); !added) {
                return Out::Failure(added.Error());
            }
        }
    }

    auto component = world.With<FoliageCellActor>(
        actor.Value(), [](const FoliageCellActor& cell) noexcept { return cell.FoliageHandle(); });
    if (component) {
        *known = component.Value();
    }

    return component;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
