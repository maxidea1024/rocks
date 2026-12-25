#include "ConsoleTarget.h"

#include "AbilityText.h"

#include <Abilities/FindAbilitySystem.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Optional.h>
#include <Core/Text/NumberText.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Object/Object.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// 콘솔에 적은 Actor의 이름이다.
struct ActorName {
    // 비었으면 어느 클래스든 맞는다.
    StringView type{};
    // 비었으면 어느 객체든 맞는다.
    Optional<uint32> slot{};
};

// "#" 뒤가 수가 아니면 비었다.
Optional<ActorName> ParseActorName(StringView text) noexcept {
    ActorName name;
    StringView digits;
    if (!text.Split("#", name.type, digits)) {
        return ActorName{.type = text};
    }

    const auto slot = TryParseUInt32(digits);
    if (!slot) {
        return {};
    }

    name.slot = slot.Value();
    return name;
}

bool IsNamed(World& world, ObjectHandle actor, const ActorName& name) noexcept {
    if (name.slot.HasValue() && actor.slot != name.slot.Value()) {
        return false;
    }

    if (world.IsDestroyRequested(actor)) {
        return false;
    }

    const auto matches = world.With<Object>(actor, [&](Object& object) noexcept {
        const TypeLease type = object.GetType();
        return name.type.IsEmpty() || EqualsIgnoringAsciiCase(type.Name(), name.type) ||
               EqualsIgnoringAsciiCase(ShortTypeName(type.Name()), name.type);
    });
    return matches && matches.Value();
}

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

    const Optional<ActorName> name = ParseActorName(text);
    if (!name.HasValue()) {
        out.AppendFormat("\"{}\" is not the name of an Actor; write Hero#12, #12 or Hero\n", text);
        return {};
    }

    Array<ObjectHandle> found(out.GetAllocator());
    ObjectHandle system;
    ErrorCode error = ErrorCode::None;
    bool exists = false;
    world.ForEachActor([&](ObjectHandle candidate) noexcept {
        if (!IsNamed(world, candidate, name.Value())) {
            return;
        }

        exists = true;
        const ObjectHandle attached = FindAbilitySystem(world, candidate);
        if (attached.IsNull()) {
            return;
        }

        system = attached;
        if (auto added = found.TryPushBack(candidate); !added) {
            error = added.Error();
        }
    });
    if (error != ErrorCode::None) {
        out.AppendFormat("can't look for the Actor ({})\n", ErrorCodeName(error));
        return {};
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

    out.AppendFormat("more than one Actor matches \"{}\", so choose one of these:\n", text);
    for (const ObjectHandle candidate : found) {
        out.Append("  ");
        AppendObjectName(world, candidate, out);
        out.Append("\n");
    }

    return {};
}

} // namespace rocks::detail
