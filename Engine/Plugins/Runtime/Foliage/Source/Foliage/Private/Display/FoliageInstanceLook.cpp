#include <Core/Move.h>
#include <Foliage/Display/FoliageInstanceLook.h>

#include "FoliageTypeValues.h"

namespace rocks {

Result<FoliageInstanceLook> FoliageInstanceLook::Read(ObjectRegistry& registry,
                                                      const ObjectAccessContext& access,
                                                      ObjectHandle type, const World& world,
                                                      StringView& reason) noexcept {
    using Out = Result<FoliageInstanceLook>;
    FoliageTypeReadFailure failure;
    SharedPtr<FoliageTypeValues> values =
        FoliageTypeValues::TryReadObject({registry, access}, type, failure);
    if (!values) {
        reason = failure.reason;
        return Out::Failure(failure.error);
    }

    FoliageInstanceLook look;
    look.placesActors = values->placesActors;
    if (look.placesActors) {
        return Out::Success(Move(look));
    }

    look.pieces = Move(values->pieces);
    look.mobility = values->mobility;
    look.castShadow = values->castShadow;
    look.castStaticShadow = values->castStaticShadow;
    look.castShadowAsTwoSided = values->castShadowAsTwoSided;
    look.visibleInReflectionCaptures = values->visibleInReflectionCaptures;
    look.followsDensityScale = values->ScalesDensity(values->HasCollision(world));
    look.discardedOnLoad = values->enableDiscardOnLoad;
    return Out::Success(Move(look));
}

} // namespace rocks
