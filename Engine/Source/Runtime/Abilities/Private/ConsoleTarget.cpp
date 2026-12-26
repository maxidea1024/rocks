#include "ConsoleTarget.h"

#include <Abilities/FindAbilitySystem.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Optional.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <World/ObjectName.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// 첫 로컬 플레이어의 능력 컴포넌트다. 없으면 null이다.
ObjectHandle FindOwnAbilitySystem(World& world) noexcept {
    const auto* const gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return {};
    }

    for (const ObjectHandle controller : gameplay->Controllers()) {
        ObjectHandle pawn;
        ObjectHandle playerState;
        const auto local =
            world.With<Controller>(controller, [&](const Controller& found) noexcept {
                pawn = found.PawnHandle();
                playerState = found.PlayerStateHandle();
                return found.IsLocalPlayerController();
            });
        if (local && local.Value()) {
            // Pawn이 있으면 그 Pawn이 PlayerState도 알지만, 아직 없는 때가 있다.
            const ObjectHandle own = FindAbilitySystem(world, pawn);
            return own.IsNull() ? FindAbilitySystem(world, playerState) : own;
        }
    }

    return {};
}

} // namespace

ObjectHandle FindConsoleTarget(World& world, StringView actor, StringBuilderBase& out) noexcept {
    const StringView text = actor.TrimAscii();
    if (text.IsEmpty()) {
        const ObjectHandle own = FindOwnAbilitySystem(world);
        if (own.IsNull()) {
            out.Append("there is no local player with an ability system, so name an Actor "
                       "(game.abilities.list prints them)\n");
        }

        return own;
    }

    const Optional<ActorName> name = ActorName::Parse(text);
    if (!name.HasValue()) {
        out.AppendFormat("\"{}\" is not the name of an Actor; write Hero#12, #12 or Hero\n", text);
        return {};
    }

    Array<ObjectHandle> found(out.GetAllocator());
    if (auto listed = FindNamedActors(world, name.Value(), found); !listed) {
        out.AppendFormat("can't look for the Actor ({})\n", ErrorCodeName(listed.Error()));
        return {};
    }

    const bool exists = !found.IsEmpty();
    ObjectHandle system;
    for (usize index = found.Size(); index > 0; --index) {
        const ObjectHandle attached = FindAbilitySystem(world, found[index - 1]);
        if (attached.IsNull()) {
            (void)found.TryRemoveAt(index - 1);
        } else {
            system = attached;
        }
    }

    if (found.IsEmpty()) {
        out.AppendFormat(exists ? StringView("\"{}\" has no ability system\n")
                                : StringView("there is no Actor \"{}\"\n"),
                         text);
        return {};
    }

    if (found.Size() == 1) {
        return system;
    }

    AppendActorChoices(world, text, found.View(), out);
    return {};
}

} // namespace rocks::detail
