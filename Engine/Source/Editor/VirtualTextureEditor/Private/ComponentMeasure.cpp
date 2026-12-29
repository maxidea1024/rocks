#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ComponentMeasure.h"

#include <Object/ObjectRegistry.h>
#include <World/ComponentAssetBoundsSource.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::editor {

Result<bool> IsWorldObjectOf(World& world, ObjectHandle object, TypeId type) noexcept {
    auto lease = world.Objects().AcquireType(world.Access(), object);
    return lease ? Result<bool>::Success(lease.Value().IsA(type))
                 : Result<bool>::Failure(lease.Error());
}

bool IsGoneObject(ErrorCode error) noexcept {
    return error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed ||
           error == ErrorCode::NotFound;
}

Result<Box<double>> MeasureComponents(World& world, Span<const ObjectHandle> components,
                                      const Mat4d& toFrame,
                                      ComponentAssetBoundsSource& source) noexcept {
    Box<double> box = Box<double>::Empty();
    for (const ObjectHandle component : components) {
        auto added = world.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
            const ComponentBounds bounds = scene.BoundsUnder(scene.WorldMatrix() * toFrame, source);
            if (bounds.boxExtent != Vec3d::Zero() && bounds.origin.IsFinite() &&
                bounds.boxExtent.IsFinite()) {
                box = box.ExpandedToInclude(bounds.origin - bounds.boxExtent)
                          .ExpandedToInclude(bounds.origin + bounds.boxExtent);
            }

            return Result<void>::Success();
        });
        if (!added) {
            return Result<Box<double>>::Failure(added.Error());
        }
    }

    return Result<Box<double>>::Success(box);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
