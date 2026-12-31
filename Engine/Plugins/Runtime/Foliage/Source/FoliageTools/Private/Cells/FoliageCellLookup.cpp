#include <FoliageTools/Cells/FoliageCellLookup.h>

#include <Core/Containers/Array.h>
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

ObjectHandle FoliageLevel(World& world, const FoliageCellKey& key) noexcept {
    return key.level.IsNull() ? world.PersistentLevel() : key.level;
}

} // namespace

Result<ObjectHandle> FindFoliageCell(World& world, const FoliageCellKey& key) noexcept {
    using Out = Result<ObjectHandle>;
    Array<ObjectHandle> actors(FoliageAllocator());
    auto listed = world.With<Level>(FoliageLevel(world, key),
                                    [&actors](Level& level) noexcept -> Result<void> {
                                        return actors.TryAppend(level.Actors());
                                    });
    if (!listed) {
        return Out::Failure(listed.Error());
    }

    ObjectHandle best;
    Guid bestEntity;
    for (const ObjectHandle actor : actors) {
        // 다른 형의 Actor와 파괴 중인 Actor는 With가 실패한다.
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

    return Out::Success(best);
}

Result<ObjectHandle> FindOrCreateFoliageCell(World& world, const FoliageCellKey& key) noexcept {
    using Out = Result<ObjectHandle>;
    if (key.gridSize < FoliageSettings::MinGridSize ||
        key.gridSize > FoliageSettings::MaxGridSize) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto found = FindFoliageCell(world, key);
    if (!found || !found.Value().IsNull()) {
        return found;
    }

    Transform place;
    place.translation = FoliageCellGrid::Center(key.cell, key.gridSize);
    auto spawned = world.SpawnActorDeferred<FoliageCellActor>(
        SpawnParams::At(place, FoliageLevel(world, key)));
    if (!spawned) {
        return spawned;
    }

    auto filled = world.With<FoliageCellActor>(
        spawned.Value(), [&key](FoliageCellActor& cell) noexcept -> Result<void> {
            cell.cell = key.cell;
            cell.gridSize = key.gridSize;
            if (auto grid = cell.SetRuntimeGrid(key.runtimeGrid); !grid) {
                return grid;
            }

            return cell.SetWorldLayers(key.worldLayers);
        });
    auto finished =
        filled ? world.FinishSpawning(spawned.Value()) : Result<void>::Failure(filled.Error());
    if (!finished) {
        (void)world.DestroyActor(spawned.Value());
        return Out::Failure(finished.Error());
    }

    return spawned;
}

} // namespace rocks
