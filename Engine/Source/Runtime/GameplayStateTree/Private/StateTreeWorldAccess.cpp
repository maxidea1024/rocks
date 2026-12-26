#include <GameplayStateTree/StateTreeWorldAccess.h>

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

AssetManager* StateTreeWorldAccess::Assets() const noexcept {
    const auto* const loader = world_.GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr ? loader->Manager() : nullptr;
}

StateTreeObjectHome StateTreeWorldAccess::HomeOf(ObjectHandle object) const noexcept {
    if (!world_.Objects().OwnsHandle(object)) {
        AssetManager* const assets = Assets();
        if (assets != nullptr && assets->Registry().OwnsHandle(object)) {
            return {&assets->Registry(), assets->Registry().OwnerAccess()};
        }
    }

    return StateTreeObjectAccess::HomeOf(object);
}

Result<ObjectHandle>
StateTreeWorldAccess::FindLoaded(const SoftObjectRef<Object>& reference) const noexcept {
    using Found = Result<ObjectHandle>;
    const AssetManager* const assets = Assets();
    if (reference.IsNull() || assets == nullptr) {
        return Found::Success(ObjectHandle{});
    }

    auto object = assets->FindLoadedObject(reference.asset, reference.objectPath.View());
    if (!object && object.Error() != ErrorCode::OutOfMemory) {
        return Found::Success(ObjectHandle{});
    }

    return object;
}

Result<void> StateTreeWorldAccess::MakeSoftReference(ObjectHandle object,
                                                     SoftObjectRef<Object>& out) const noexcept {
    auto made = StateTreeObjectAccess::MakeSoftReference(object, out);
    const AssetManager* const assets = Assets();
    if (!made || object.IsNull() || assets == nullptr) {
        return made;
    }

    const auto source = assets->SourceAssetOf(out.asset);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    out.asset = source.Value();
    return made;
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
