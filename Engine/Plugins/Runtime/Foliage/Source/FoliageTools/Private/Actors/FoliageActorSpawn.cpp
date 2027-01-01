#include <FoliageTools/Actors/FoliageActorSpawn.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageActorPlace.h"

#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/SoftObjectRef.h>
#include <World/Actor.generated.h>

namespace rocks {

Result<void> PrepareFoliageActor(World& world, ObjectHandle actor, ObjectHandle cell) noexcept {
    Name grid;
    Array<SoftObjectRef<Object>> layers(FoliageAllocator());
    auto read = world.With<Actor>(cell, [&](const Actor& owner) noexcept -> Result<void> {
        grid = owner.RuntimeGrid();
        return CopyFoliageLayers(owner.WorldLayers(), layers);
    });
    if (!read) {
        return read;
    }

    return world.With<Actor>(actor, [&](Actor& placed) noexcept -> Result<void> {
        if (auto set = placed.SetRuntimeGrid(grid); !set) {
            return set;
        }

        return placed.SetWorldLayers(layers.View());
    });
}

Result<ObjectHandle> SpawnFoliageActor(World& world, const FoliageActorSpawn& spawn) noexcept {
    auto spawned = world.SpawnActorDeferred(spawn.type, spawn.params);
    if (!spawned) {
        return spawned;
    }

    auto finished = PrepareFoliageActor(world, spawned.Value(), spawn.cell);
    if (finished) {
        finished = world.FinishSpawning(spawned.Value());
    }

    if (!finished) {
        (void)world.DestroyActor(spawned.Value());
        return Result<ObjectHandle>::Failure(finished.Error());
    }

    return spawned;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
