#include "FoliageBaseNumber.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Cells/FoliageInstance.h>
#include <FoliageTools/Surface/FoliageSurfaceBase.h>
#include <World/World.h>

namespace rocks {

Result<uint32> FindOrAddFoliageBase(World& world, ObjectHandle cell, ObjectHandle level,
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

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
