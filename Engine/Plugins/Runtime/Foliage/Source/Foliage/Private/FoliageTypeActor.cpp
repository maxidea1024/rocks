#include <Foliage/FoliageTypeActor.h>

#include <Base/Compiler.h>
#include <Core/Error.h>

namespace rocks {

FoliageTypeActor::FoliageTypeActor(Allocator& allocator) noexcept : FoliageType(allocator) {
#if ROCKS_WITH_EDITOR_DATA
    density = DefaultDensity;
    radius = DefaultRadius;
#endif
}

Result<void> FoliageTypeActor::ValidateValues() const noexcept {
    return actorClass.IsNull() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                               : FoliageType::ValidateValues();
}

} // namespace rocks
