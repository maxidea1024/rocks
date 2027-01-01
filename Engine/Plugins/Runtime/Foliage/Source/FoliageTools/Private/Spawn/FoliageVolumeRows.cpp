// 볼륨이 심은 식생의 줄 찾기(Docs/Design/Foliage 13.6절).
#include <FoliageTools/Spawn/FoliageVolumeRows.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Cells/FoliageCellAccess.h"
#include "FoliageCellVolumes.h"

#include <Core/Containers/Array.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/FoliageAllocator.h>
#include <World/World.h>

namespace rocks {

namespace {

// cell에 volume이 심은 식생이 있는지다. entity는 volume의 엔티티 번호다.
bool CellHasVolumePlants(World& world, ObjectHandle cell, ObjectHandle volume, const Guid& entity,
                         Array<ObjectHandle>& rows) noexcept {
    bool mayHave = false;
    (void)world.With<FoliageCellComponent>(cell,
                                           [&](const FoliageCellComponent& component) noexcept {
                                               for (const SoftEntityId& row : component.Volumes()) {
                                                   mayHave = mayHave || row.entity == entity;
                                               }
                                           });
    if (!mayHave || !ResolveFoliageCellVolumes(world, cell, rows)) {
        return false;
    }

    bool has = false;
    (void)world.With<FoliageCellComponent>(
        cell, [&](const FoliageCellComponent& component) noexcept {
            for (const FoliageEditBlock& block : component.Blocks()) {
                for (const FoliageInstance& plant : block.instances) {
                    if (plant.volume < rows.Size() && rows[plant.volume] == volume) {
                        has = true;
                        return;
                    }
                }
            }
        });
    return has;
}

} // namespace

Result<void> CollectFoliageVolumeRows(World& world, ObjectHandle volume,
                                      HashSet<FoliageRowKey>& out) noexcept {
    // null을 받으면 볼륨을 찾을 수 없는 줄이 모두 맞아, 남의 식생이 지워진다.
    if (!IsFoliageVolume(world, volume)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<ObjectHandle> cells(FoliageAllocator());
    if (auto collected = CollectFoliageCells(world, cells); !collected) {
        return collected;
    }

    Array<ObjectHandle> rows(FoliageAllocator());
    for (const ObjectHandle cell : cells) {
        if (auto resolved = ResolveFoliageCellVolumes(world, cell, rows); !resolved) {
            return resolved;
        }

        for (usize row = 0; row < rows.Size(); ++row) {
            if (rows[row] != volume) {
                continue;
            }

            if (auto added = out.Add(FoliageRowKey{cell, static_cast<uint32>(row)}); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    return Result<void>::Success();
}

bool HasFoliageVolumePlants(World& world, ObjectHandle volume) noexcept {
    const Guid entity = world.GetEntityId(volume);
    Array<ObjectHandle> cells(FoliageAllocator());
    if (entity == Guid{} || !CollectFoliageCells(world, cells)) {
        return false;
    }

    Array<ObjectHandle> rows(FoliageAllocator());
    for (const ObjectHandle cell : cells) {
        if (CellHasVolumePlants(world, cell, volume, entity, rows)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
