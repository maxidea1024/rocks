#include <GameplayStateTree/StateTreeWorldAccess.h>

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
    return state == StateTreeObjectState::Alive && world_.IsPendingDestroy(object)
               ? StateTreeObjectState::Missing
               : state;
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
