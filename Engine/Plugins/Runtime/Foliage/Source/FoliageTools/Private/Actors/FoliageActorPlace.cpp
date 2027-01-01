#include "FoliageActorPlace.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Move.h>
#include <Foliage/Cells/FoliageInstance.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

Transform FoliageActorTransform(const Transform& cell, const FoliageInstance& instance) noexcept {
    return Transform(cell.rotation * Quatd(instance.rotation),
                     cell.TransformPoint(Vec3d(instance.position)),
                     cell.scale * Vec3d(instance.scale));
}

ObjectHandle ResolveFoliageActor(World& world, ObjectHandle cell, Guid entity) noexcept {
    if (entity == Guid{}) {
        return {};
    }

    auto owner = world.With<Component>(
        cell, [](const Component& component) noexcept { return component.GetOwner(); });
    auto level =
        owner ? world.GetActorLevel(owner.Value()) : Result<ObjectHandle>::Failure(owner.Error());
    if (!level) {
        return {};
    }

    EntityRef ref(FoliageAllocator());
    ref.entity = entity;
    return world.Resolve(ref, level.Value());
}

Result<void> MoveFoliageActor(World& world, ObjectHandle actor, const Transform& place) noexcept {
    auto root =
        world.With<Actor>(actor, [](const Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    if (root.Value().IsNull()) {
        return Result<void>::Success();
    }

    return world.With<SceneComponent>(
        root.Value(), [&place](SceneComponent& component) noexcept -> Result<void> {
            return component.SetWorldTransform(place, TeleportMode::TeleportPhysics);
        });
}

Result<void> CopyFoliageLayers(Span<const SoftObjectRef<Object>> layers,
                               Array<SoftObjectRef<Object>>& out) noexcept {
    for (const SoftObjectRef<Object>& layer : layers) {
        auto copy = layer.TryClone(FoliageAllocator());
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        if (auto pushed = out.TryPushBack(Move(copy.Value())); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool IsSavedFoliageActor(World& world, ObjectHandle actor) noexcept {
    if (world.IsTransientActor(actor) || world.IsEditorPreviewActor(actor) ||
        world.IsPendingDestroy(actor)) {
        return false;
    }

    auto origin = world.Objects().GetOrigin(world.Access(), actor);
    return origin && origin.Value() != ObjectOrigin::Runtime;
}

bool IsSavedFoliageCell(World& world, ObjectHandle actor) noexcept {
    auto origin = world.Objects().GetOrigin(world.Access(), actor);
    return origin && origin.Value() != ObjectOrigin::PrefabNode &&
           IsSavedFoliageActor(world, actor);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
