#include <GameplayStateTree/StateTreeWorldAccess.h>

#include <AssetRuntime/AssetLoader.h>
#include <AssetRuntime/AssetManager.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/StateTreeBuildContext.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::StateTreeWorldAccess)

namespace rocks {

StateTreeWorldAccess::StateTreeWorldAccess(World& world, ObjectHandle owner) noexcept
    : StateTreeObjectAccess(world.Objects(), world.Access()), world_(world), owner_(owner) {
}

const StateTreeWorldAccess&
StateTreeWorldAccess::Of(const StateTreeExecutionContext& context) noexcept {
    const StateTreeObjectAccess* const objects = context.ObjectAccess();
    const StateTreeWorldAccess* const access =
        objects != nullptr ? objects->FindService<StateTreeWorldAccess>() : nullptr;
    if (access == nullptr) {
        platform::Fatal("StateTreeWorldAccess::Of needs StateTreeWorldAccess::Require");
    }

    return *access;
}

Result<void> StateTreeWorldAccess::Require(StateTreeBuildContext& context) noexcept {
    return context.RequireObjectService<StateTreeWorldAccess>("StateTreeWorldAccess");
}

StateTreeObjectState StateTreeWorldAccess::Inspect(ObjectHandle object) const noexcept {
    const StateTreeObjectState state = StateTreeObjectAccess::Inspect(object);
    if (state != StateTreeObjectState::Alive || !world_.IsPendingDestroy(object)) {
        return state;
    }

    return IsLeaving(object) ? StateTreeObjectState::Alive : StateTreeObjectState::Missing;
}

bool StateTreeWorldAccess::IsLeaving(ObjectHandle object) const noexcept {
    if (!exiting_) {
        return false;
    }

    const ObjectHandle actor = world_.GetOwningActor(object);
    return !actor.IsNull() && (actor == owner_ || actor == exitActor_);
}

Result<ObjectHandle>
StateTreeWorldAccess::FindLoaded(const SoftObjectRef<Object>& reference) const noexcept {
    using Found = Result<ObjectHandle>;
    const auto* const assets = world_.GetSubsystem<ComponentAssetLoader>();
    if (reference.IsNull() || assets == nullptr || assets->Manager() == nullptr) {
        return Found::Success(ObjectHandle{});
    }

    const auto package = assets->Manager()->Loader().FindPackage(reference.asset);
    if (!package) {
        return Found::Success(ObjectHandle{});
    }

    auto object =
        world_.Objects().FindObject(world_.Access(), package.Value(), reference.objectPath.View());
    if (!object && object.Error() != ErrorCode::OutOfMemory) {
        return Found::Success(ObjectHandle{});
    }

    return object;
}

Vec3d StateTreeWorldAccess::ActorLocation(ObjectHandle actor) const noexcept {
    if (!IsValid(actor)) {
        return Vec3d();
    }

    const auto location = world_.With<Actor>(
        actor, [](const Actor& value) noexcept { return value.ActorLocation(); });
    return location ? location.Value() : Vec3d();
}

const void* StateTreeWorldAccess::FindServiceByKey(const void* key) const noexcept {
    return key == TypeKeyOf<StateTreeWorldAccess>() ? this : nullptr;
}

} // namespace rocks
