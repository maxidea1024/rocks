#include <FoliageTools/Stroke/FoliageDirectSink.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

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

void FoliageDirectSink::DiscardCells(World& world, Span<const ObjectHandle> actors) noexcept {
    for (const ObjectHandle actor : actors) {
        // 그사이 지워진 칸은 이미 없다.
        (void)world.DestroyActor(actor);
    }
}

Result<void> FoliageDirectSink::Prepare(World&, Array<FoliageBlockChange>&&) noexcept {
    return Result<void>::Success();
}

void FoliageDirectSink::Record(World&) noexcept {
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
