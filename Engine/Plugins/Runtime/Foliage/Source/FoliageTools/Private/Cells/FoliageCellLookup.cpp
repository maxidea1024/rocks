#include <FoliageTools/Cells/FoliageCellLookup.h>

#include "FoliageCellAccess.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellActor.h>
#include <Foliage/Cells/FoliageCellGrid.h>
#include <Foliage/FoliageAllocator.h>
#include <World/Level.generated.h>
#include <World/Level.h>

namespace rocks {

namespace {

bool ContainsAllLayers(Span<const SoftObjectRef<Object>> layers,
                       Span<const SoftObjectRef<Object>> wanted) noexcept {
    for (const SoftObjectRef<Object>& layer : wanted) {
        bool found = false;
        for (const SoftObjectRef<Object>& candidate : layers) {
            found = found || candidate == layer;
        }

        if (!found) {
            return false;
        }
    }

    return true;
}

bool MatchesFoliageCell(const FoliageCellActor& actor, const FoliageCellKey& key) noexcept {
    return actor.cell == key.cell && actor.gridSize == key.gridSize &&
           actor.RuntimeGrid() == key.runtimeGrid &&
           ContainsAllLayers(actor.WorldLayers(), key.worldLayers) &&
           ContainsAllLayers(key.worldLayers, actor.WorldLayers()) && actor.IsInPlace();
}

bool FoliageGuidLess(const Guid& left, const Guid& right) noexcept {
    return left.high != right.high ? left.high < right.high : left.low < right.low;
}

ObjectHandle FoliageLevel(const World& world, const FoliageCellKey& key) noexcept {
    return key.level.IsNull() ? FoliageDefaultLevel(world) : key.level;
}

} // namespace

ObjectHandle FoliageDefaultLevel(const World& world) noexcept {
    const ObjectHandle main = world.MainLevel();
    return main.IsNull() ? world.PersistentLevel() : main;
}

ObjectHandle PickFoliageCell(World& world, const FoliageCellKey& key,
                             Span<const ObjectHandle> actors) noexcept {
    ObjectHandle best;
    Guid bestEntity;
    for (const ObjectHandle actor : actors) {
        // 지운 Actor는 World가 정리할 때까지 Level에 남아 있다.
        if (world.IsPendingDestroy(actor)) {
            continue;
        }

        // 다른 형의 Actor는 With가 실패한다.
        auto matched = world.With<FoliageCellActor>(actor, [&key](FoliageCellActor& cell) noexcept {
            return MatchesFoliageCell(cell, key);
        });
        if (!matched || !matched.Value()) {
            continue;
        }

        const Guid entity = world.GetEntityId(actor);
        if (best.IsNull() || FoliageGuidLess(entity, bestEntity)) {
            best = actor;
            bestEntity = entity;
        }
    }

    return best;
}

Result<ObjectHandle> FindFoliageCell(World& world, const FoliageCellKey& key) noexcept {
    using Out = Result<ObjectHandle>;
    Array<ObjectHandle> actors(FoliageAllocator());
    auto listed = world.With<Level>(FoliageLevel(world, key),
                                    [&actors](Level& level) noexcept -> Result<void> {
                                        return actors.TryAppend(level.Actors());
                                    });
    return listed ? Out::Success(PickFoliageCell(world, key, actors.View()))
                  : Out::Failure(listed.Error());
}

Result<SpawnParams> FoliageCellSpawnParams(World& world, const FoliageCellKey& key) noexcept {
    if (key.gridSize < FoliageSettings::MinGridSize ||
        key.gridSize > FoliageSettings::MaxGridSize) {
        return Result<SpawnParams>::Failure(ErrorCode::InvalidArgument);
    }

    Transform place;
    place.translation = FoliageCellGrid::Center(key.cell, key.gridSize);
    return Result<SpawnParams>::Success(SpawnParams::At(place, FoliageLevel(world, key)));
}

Result<void> PrepareFoliageCell(World& world, ObjectHandle actor,
                                const FoliageCellKey& key) noexcept {
    return world.With<FoliageCellActor>(
        actor, [&key](FoliageCellActor& cell) noexcept -> Result<void> {
            cell.cell = key.cell;
            cell.gridSize = key.gridSize;
            if (auto grid = cell.SetRuntimeGrid(key.runtimeGrid); !grid) {
                return grid;
            }

            return cell.SetWorldLayers(key.worldLayers);
        });
}

Result<ObjectHandle> SpawnFoliageCell(World& world, const FoliageCellKey& key) noexcept {
    using Out = Result<ObjectHandle>;
    auto params = FoliageCellSpawnParams(world, key);
    if (!params) {
        return Out::Failure(params.Error());
    }

    auto spawned = world.SpawnActorDeferred<FoliageCellActor>(params.Value());
    if (!spawned) {
        return spawned;
    }

    auto finished = PrepareFoliageCell(world, spawned.Value(), key);
    if (finished) {
        finished = world.FinishSpawning(spawned.Value());
    }

    if (!finished) {
        (void)world.DestroyActor(spawned.Value());
        return Out::Failure(finished.Error());
    }

    return spawned;
}

Result<ObjectHandle> FindOrCreateFoliageCell(World& world, const FoliageCellKey& key) noexcept {
    auto found = FindFoliageCell(world, key);
    return !found || !found.Value().IsNull() ? Move(found) : SpawnFoliageCell(world, key);
}

} // namespace rocks
