#include <Ai/ActorNavAgent.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.h>
#include <World/World.h>

namespace rocks {

Optional<NavAgentProperties> FindActorNavAgent(World& world, ObjectHandle actor) noexcept {
    ObjectHandle pawn = actor;
    if (auto controlled = world.With<Controller>(
            actor, [](Controller& controller) noexcept { return controller.PawnHandle(); })) {
        pawn = controlled.Value();
    }

    auto movement = world.With<Pawn>(
        pawn, [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    if (!movement || movement.Value().IsNull()) {
        return {};
    }

    auto properties = world.With<NavMovementComponent>(
        movement.Value(),
        [](NavMovementComponent& value) noexcept { return value.NavAgentPropertiesForPaths(); });
    if (!properties) {
        return {};
    }

    return properties.Value();
}

} // namespace rocks
