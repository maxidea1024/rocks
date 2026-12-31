#include <FoliageTools/Actors/FoliageActorProbe.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Math/BoxSphereBounds.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 밑동으로 보는 상자의 넓이를 원으로 바꾼다. UE도 상자의 대각선을 쓴다.
FoliageFootprint FoliageFootprintOf(const ComponentBounds& bounds) noexcept {
    FoliageFootprint footprint;
    footprint.center = Vec2d(bounds.origin.x, bounds.origin.y);
    footprint.radius = Vec3d(bounds.boxExtent.x, bounds.boxExtent.y, 0.0).Length();
    return footprint;
}

bool IsEditorOnlyFoliagePart(World& world, ObjectHandle component) noexcept {
    auto type = world.Objects().AcquireType(world.Access(), component);
    return !type || HasFlag(type.Value().Schema().flags, TypeFlags::EditorOnly);
}

} // namespace

FoliageActorProbe::FoliageActorProbe(World& world, ObjectHandle actor) noexcept
    : world_(&world), actor_(actor) {
}

FoliageActorProbe::FoliageActorProbe(FoliageActorProbe&& other) noexcept
    : world_(other.world_), actor_(other.actor_) {
    other.actor_ = ObjectHandle{};
}

FoliageActorProbe::~FoliageActorProbe() noexcept {
    if (!actor_.IsNull()) {
        // World가 먼저 지웠으면 이미 없다.
        (void)world_->DestroyActor(actor_);
    }
}

Result<FoliageActorProbe> FoliageActorProbe::Begin(World& world,
                                                   const ClassRef<Actor>& actorClass) noexcept {
    using Out = Result<FoliageActorProbe>;
    if (actorClass.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    SpawnParams params = SpawnParams::At(Transform{});
    params.replacesRootTransform = true;
    params.editorPreview = true;
    auto actor = world.SpawnActorDeferred(actorClass.Id(), params);
    if (!actor) {
        return Out::Failure(actor.Error());
    }

    FoliageActorProbe probe(world, actor.Value());
    // 한 프레임도 보이지 않게 끝내기 전에 숨긴다.
    auto hidden = world.With<Actor>(
        actor.Value(), [](Actor& value) noexcept { value.SetTemporarilyHiddenInEditor(true); });
    if (hidden) {
        hidden = world.FinishSpawning(actor.Value());
    }

    return hidden ? Out::Success(Move(probe)) : Out::Failure(hidden.Error());
}

Result<FoliageFitShape> FoliageActorProbe::Measure() const noexcept {
    using Out = Result<FoliageFitShape>;
    const ComponentAssetLoader* loader = world_->GetSubsystem<ComponentAssetLoader>();
    if (loader != nullptr && loader->HasPendingAssets()) {
        return Out::Failure(ErrorCode::NotReady);
    }

    auto root = world_->With<Actor>(
        actor_, [](const Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Out::Failure(root.Error());
    }

    FoliageFitShape shape;
    Array<ObjectHandle> parts(FoliageAllocator());
    if (!root.Value().IsNull()) {
        if (auto pushed = parts.TryPushBack(root.Value()); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    bool isMeasured = false;
    for (usize index = 0; index < parts.Size(); ++index) {
        const ObjectHandle part = parts[index];
        const bool isEditorOnly = IsEditorOnlyFoliagePart(*world_, part);
        auto read = world_->With<SceneComponent>(part, [&](const SceneComponent& value) noexcept {
            if (!isEditorOnly && !value.IsHiddenInGame()) {
                shape.bounds = isMeasured ? UnionBoxSphereBounds(shape.bounds, value.Bounds())
                                          : value.Bounds();
                isMeasured = true;
            }

            return parts.TryAppend(value.Children());
        });
        if (!read) {
            return Out::Failure(read.Error());
        }
    }

    shape.footprint = FoliageFootprintOf(shape.bounds);
    return Out::Success(shape);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
