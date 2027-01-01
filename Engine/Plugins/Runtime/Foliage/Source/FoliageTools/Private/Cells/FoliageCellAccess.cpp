#include "FoliageCellAccess.h"

#include "../Actors/FoliageActorPlace.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/World.h>

namespace rocks {

Result<void> CollectFoliageCells(World& world, Array<ObjectHandle>& out) noexcept {
    const auto* foliage = world.GetSubsystem<FoliageWorldSubsystem>();
    return foliage != nullptr ? foliage->AppendCells(out)
                              : Result<void>::Failure(ErrorCode::DependencyFailed);
}

ObjectHandle EditableFoliageLevel(World& world, FoliageChangeSink& sink,
                                  ObjectHandle component) noexcept {
    auto owner = world.With<Component>(
        component, [](const Component& value) noexcept { return value.GetOwner(); });
    auto level =
        owner ? world.GetActorLevel(owner.Value()) : Result<ObjectHandle>::Failure(owner.Error());
    return level && IsSavedFoliageCell(world, owner.Value()) && sink.CanEdit(world, level.Value())
               ? level.Value()
               : ObjectHandle{};
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
