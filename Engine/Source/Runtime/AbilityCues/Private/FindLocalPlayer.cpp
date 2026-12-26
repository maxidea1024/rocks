#include "FindLocalPlayer.h"

#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

bool IsLocalPlayer(World& world, ObjectHandle controller) noexcept {
    const auto local = world.With<Controller>(controller, [](const Controller& found) noexcept {
        return found.IsLocalPlayerController();
    });
    return local && local.Value();
}

// pawn을 조종하는 Controller다. Pawn이 아니면 null이다.
ObjectHandle ControllerOf(World& world, ObjectHandle pawn) noexcept {
    const auto controller =
        world.With<Pawn>(pawn, [](const Pawn& found) noexcept { return found.ControllerHandle(); });
    return controller ? controller.Value() : ObjectHandle{};
}

} // namespace

ObjectHandle FindLocalPlayer(World& world, ObjectHandle actor) noexcept {
    if (IsLocalPlayer(world, actor)) {
        return actor;
    }

    if (const ObjectHandle own = ControllerOf(world, actor); IsLocalPlayer(world, own)) {
        return own;
    }

    ObjectHandle instigator;
    ObjectHandle owner;
    (void)world.With<Actor>(actor, [&](const Actor& found) noexcept {
        instigator = found.Instigator();
        owner = found.Owner();
    });
    if (!world.Resolve<Pawn>(actor)) {
        const ObjectHandle behind = ControllerOf(world, instigator);
        if (IsLocalPlayer(world, behind)) {
            return behind;
        }
    }

    return world.Resolve<PlayerState>(actor) && IsLocalPlayer(world, owner) ? owner
                                                                            : ObjectHandle{};
}

} // namespace rocks::detail
