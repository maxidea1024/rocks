#include "TerrainSplineComponentPlacement.h"

#include <Core/Error.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

Result<TerrainSplineComponentPlacement>
TerrainSplineComponentPlacement::Find(World& world, ObjectHandle terrain) noexcept {
    using Out = Result<TerrainSplineComponentPlacement>;
    auto root =
        world.With<Actor>(terrain, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root) {
        return Out::Failure(root.Error());
    }

    if (root.Value().IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    return world.With<SceneComponent>(root.Value(), [&](SceneComponent& value) noexcept -> Out {
        const Vec3d scale = value.RelativeTransform().scale;
        TerrainSplineComponentPlacement placement;
        placement.root = root.Value();
        placement.relativeScale = Vec3d(1.0 / scale.x, 1.0 / scale.y, 1.0 / scale.z);
        if (!placement.relativeScale.IsFinite()) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        const Transform local(Quatd::Identity(), Vec3d::Zero(), placement.relativeScale);
        placement.componentToWorld = local.ToMatrix() * value.WorldMatrix();
        return Out::Success(placement);
    });
}

} // namespace rocks
