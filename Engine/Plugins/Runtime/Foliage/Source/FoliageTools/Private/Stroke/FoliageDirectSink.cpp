#include <FoliageTools/Stroke/FoliageDirectSink.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Cells/FoliageCellLookup.h>
#include <World/World.h>

namespace rocks {

Result<void> FoliageDirectSink::CheckRecording() noexcept {
    return Result<void>::Success();
}

bool FoliageDirectSink::CanEdit(World&, ObjectHandle) noexcept {
    return true;
}

Result<ObjectHandle> FoliageDirectSink::SpawnCell(World& world,
                                                  const FoliageCellKey& key) noexcept {
    return SpawnFoliageCell(world, key);
}

void FoliageDirectSink::Discard(World& world, Span<const ObjectHandle> actors) noexcept {
    for (const ObjectHandle actor : actors) {
        // 그사이 지워진 Actor는 이미 없다.
        (void)world.DestroyActor(actor);
    }
}

Result<void> FoliageDirectSink::Prepare(World&, Array<FoliageBlockChange>&&,
                                        Array<FoliageBaseChange>&&) noexcept {
    return Result<void>::Success();
}

Result<void> FoliageDirectSink::SpawnActors(World& world,
                                            Span<const FoliageActorSpawn> spawns) noexcept {
    Array<ObjectHandle> made(FoliageAllocator());
    if (auto reserved = made.TryReserve(spawns.Size()); !reserved) {
        return reserved;
    }

    for (const FoliageActorSpawn& spawn : spawns) {
        auto actor = SpawnFoliageActor(world, spawn);
        if (!actor) {
            Discard(world, made.View());
            return Result<void>::Failure(actor.Error());
        }

        (void)made.TryPushBack(actor.Value());
    }

    return Result<void>::Success();
}

Result<void> FoliageDirectSink::DestroyActors(World& world,
                                              Span<const ObjectHandle> actors) noexcept {
    for (const ObjectHandle actor : actors) {
        // 이 World의 Actor이면 실패하지 않는다. 그사이 지워진 것은 이미 없다.
        (void)world.DestroyActor(actor);
    }

    return Result<void>::Success();
}

void FoliageDirectSink::Record(World&) noexcept {
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
