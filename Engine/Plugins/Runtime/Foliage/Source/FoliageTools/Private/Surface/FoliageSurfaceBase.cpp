#include <FoliageTools/Surface/FoliageSurfaceBase.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Foliage/FoliageAllocator.h>
#include <World/World.h>

namespace rocks {

Result<FoliageBaseRef> MakeFoliageBaseRef(World& world, const FoliageSurfaceBase& base,
                                          ObjectHandle level) noexcept {
    using Out = Result<FoliageBaseRef>;
    if (base.component.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto entity = world.MakeEntityRef(FoliageAllocator(), base.component, level);
    if (!entity) {
        return Out::Failure(entity.Error());
    }

    FoliageBaseRef ref(FoliageAllocator());
    if (auto assigned = ref.component.Assign(entity.Value()); !assigned) {
        return Out::Failure(assigned.Error());
    }

    ref.worldTransform = base.worldTransform;
    return Out::Success(Move(ref));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
