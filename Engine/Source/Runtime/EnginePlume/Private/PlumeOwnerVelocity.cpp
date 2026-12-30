#include "PlumeOwnerVelocity.h"

#include <Core/Error.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks {

Result<Vec3d> ReadOwnerVelocity(World& world, ObjectHandle actor) noexcept {
    auto read = world.With<Actor>(actor, [](Actor& owner) noexcept { return owner.Velocity(); });
    if (!read) {
        return Result<Vec3d>::Failure(read.Error());
    }

    if (!read.Value().IsFinite()) {
        return Result<Vec3d>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<Vec3d>::Success(read.Value());
}

} // namespace rocks
