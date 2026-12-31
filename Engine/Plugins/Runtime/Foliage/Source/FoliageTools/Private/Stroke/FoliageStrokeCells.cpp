// 획이 쓰는 칸과 바닥 찾기(Docs/Design/Foliage 9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageStrokeState.h"

#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellActor.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Cells/FoliageCellGrid.h>
#include <FoliageTools/Cells/FoliageCellLookup.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/World.h>

namespace rocks {

ObjectHandle FoliageStroke::State::LevelFor(const FoliageSurfaceHit& hit) const noexcept {
    if (!settings.level.IsNull()) {
        return settings.level;
    }

    if (!hit.base.component.IsNull()) {
        auto owner = world.With<Component>(
            hit.base.component, [](const Component& base) noexcept { return base.GetOwner(); });
        auto level = owner ? world.GetActorLevel(owner.Value())
                           : Result<ObjectHandle>::Failure(owner.Error());
        if (level) {
            return level.Value();
        }
    }

    return world.PersistentLevel();
}

bool FoliageStroke::State::CanEditCell(ObjectHandle cell) noexcept {
    auto owner = world.With<Component>(
        cell, [](const Component& component) noexcept { return component.GetOwner(); });
    auto level =
        owner ? world.GetActorLevel(owner.Value()) : Result<ObjectHandle>::Failure(owner.Error());
    return level && sink.CanEdit(world, level.Value());
}

Result<ObjectHandle> FoliageStroke::State::CellAt(ObjectHandle level,
                                                  const Vec3d& position) noexcept {
    using Out = Result<ObjectHandle>;
    auto number = FoliageCellGrid::CellAt(position, settings.gridSize);
    if (!number) {
        return Out::Failure(number.Error());
    }

    for (usize index = 0; index < cells.Size(); ++index) {
        if (cells[index].level != level || cells[index].cell != number.Value()) {
            continue;
        }

        if (world.With<FoliageCellComponent>(cells[index].component,
                                             [](FoliageCellComponent&) noexcept {})) {
            return Out::Success(cells[index].component);
        }

        // 획 도중에 지워진 칸이다. 다시 찾는다.
        (void)cells.TryRemoveAt(index);
        break;
    }

    if (auto reserved = cells.TryReserve(cells.Size() + 1); !reserved) {
        return Out::Failure(reserved.Error());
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
    auto actor = FindFoliageCell(world, key);
    if (!actor) {
        return actor;
    }

    if (actor.Value().IsNull()) {
        actor = sink.SpawnCell(world, key);
        if (!actor) {
            return actor;
        }

        (void)spawnedCells.TryPushBack(actor.Value());
    }

    auto component = world.With<FoliageCellActor>(
        actor.Value(), [](const FoliageCellActor& cell) noexcept { return cell.FoliageHandle(); });
    if (component) {
        (void)cells.TryPushBack(KnownCell{level, number.Value(), component.Value()});
    }

    return component;
}

Result<uint32> FoliageStroke::State::BaseNumber(ObjectHandle cell, ObjectHandle level,
                                                const FoliageSurfaceBase& base) noexcept {
    if (base.component.IsNull()) {
        return Result<uint32>::Success(FoliageInstance::NoBase);
    }

    auto ref = MakeFoliageBaseRef(world, base, level);
    if (!ref) {
        return Result<uint32>::Failure(ref.Error());
    }

    return world.With<FoliageCellComponent>(cell, [&ref](FoliageCellComponent& component) noexcept {
        return component.FindOrAddBase(ref.Value());
    });
}

Result<ObjectHandle> FoliageStroke::State::BaseOf(const FoliageInstanceKey& key) noexcept {
    using Out = Result<ObjectHandle>;
    EntityRef entity(FoliageAllocator());
    ObjectHandle level;
    BaseKey known{key.cell, FoliageInstance::NoBase};
    bool isKnown = false;
    ObjectHandle resolved;
    auto read = world.With<FoliageCellComponent>(
        key.cell, [&](const FoliageCellComponent& cell) noexcept -> Result<void> {
            using Read = Result<void>;
            if (key.block >= cell.Blocks().Size()) {
                return Read::Success();
            }

            const FoliageEditBlock& block = cell.Blocks()[key.block];
            const usize at = block.Find(key.id);
            if (at == block.instances.Size() || block.instances[at].base >= cell.Bases().Size()) {
                return Read::Success();
            }

            known.base = block.instances[at].base;
            if (const ObjectHandle* found = bases.Find(known)) {
                isKnown = true;
                resolved = *found;
                return Read::Success();
            }

            auto ref = cell.Bases()[known.base].component.ToRef(FoliageAllocator());
            if (!ref) {
                return Read::Failure(ref.Error());
            }

            auto owner = world.GetActorLevel(cell.GetOwner());
            if (!owner) {
                return Read::Failure(owner.Error());
            }

            entity = Move(ref.Value());
            level = owner.Value();
            return Read::Success();
        });
    if (!read) {
        return Out::Failure(read.Error());
    }

    if (isKnown || known.base == FoliageInstance::NoBase) {
        return Out::Success(resolved);
    }

    resolved = world.Resolve(entity, level);
    if (auto added = bases.Insert(known, resolved); !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(resolved);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
