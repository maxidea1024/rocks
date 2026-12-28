#include "NetPlayerText.h"

#include "NetWorldReceiver.h"

#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetStateText.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks::net {

namespace {

// 번호와 클래스다. 없으면 none이다.
void AppendNumbered(World& world, ObjectHandle actor, const NetRosterNumbers& numbers,
                    StringBuilderBase& out) noexcept {
    if (actor.IsNull()) {
        out.Append("none");
        return;
    }

    const NetObjectId id = numbers.server != nullptr   ? numbers.server->Find(actor)
                           : numbers.client != nullptr ? numbers.client->Find(actor)
                                                       : NetObjectId{};
    if (id.IsNull()) {
        out.Append("-");
    } else {
        AppendObjectId(out, id);
    }

    const auto type = world.Objects().AcquireType(world.Access(), actor);
    out.AppendFormat(" {}", type ? NetTypeName(type.Value()) : StringView("(gone)"));
}

} // namespace

Result<void> DescribeNetPlayer(World& world, ObjectHandle controller,
                               const NetRosterNumbers& numbers, StringBuilderBase& out) noexcept {
    ObjectHandle state;
    ObjectHandle pawn;
    PlayerController::PossessionView view;
    const auto read =
        world.With<PlayerController>(controller, [&](PlayerController& value) noexcept {
            state = value.PlayerStateHandle();
            pawn = value.PawnHandle();
            view = value.ViewPossession();
        });
    AppendNumbered(world, read ? controller : ObjectHandle{}, numbers, out.Append("  controller "));
    if (!read) {
        out.Append("\n");
        return out.Status();
    }

    out.AppendFormat(", number {}\n", view.serial);
    AppendNumbered(world, state, numbers, out.Append("  player state "));
    (void)world.With<PlayerState>(state, [&](PlayerState& value) noexcept {
        AppendQuoted(out.Append(" "), value.PlayerName());
        out.AppendFormat(", id {}", value.PlayerId());
        out.Append(value.IsSpectator() ? ", spectator" : "");
        out.Append(value.IsBot() ? ", bot" : "");
        out.Append(value.IsInactive() ? ", left the game" : "");
    });
    AppendNumbered(world, pawn, numbers, out.Append("\n  pawn "));
    out.AppendFormat(", possessed {} times\n", view.possessCount);
    if (world.HasAuthority()) {
        return out.Status();
    }

    // 받은 값과 게임이 아는 것이 다르면 그 사이의 단계가 드러난다.
    if (view.linkedPawn != pawn) {
        AppendNumbered(world, view.linkedPawn, numbers, out.Append("  linked to "));
        out.Append(", not to the pawn the server named\n");
    }

    if (!view.isPlaying) {
        out.Append("  the player has not started here; the game knows no pawn\n");
    } else if (view.announcedPawn != view.linkedPawn) {
        AppendNumbered(world, view.announcedPawn, numbers, out.Append("  the game was told of "));
        out.Append("\n");
    }

    return out.Status();
}

Result<void> DescribeNetGameState(World& world, const NetRosterNumbers& numbers,
                                  StringBuilderBase& out) noexcept {
    const auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    const ObjectHandle state = gameplay != nullptr ? gameplay->GameStateHandle() : ObjectHandle{};
    AppendNumbered(world, state, numbers, out.Append("game state "));
    (void)world.With<GameState>(state, [&](GameState& value) noexcept {
        out.AppendFormat(", {} players", value.PlayerStates().Size());
        out.Append(value.HasBegunPlay() ? ", the server has begun play"
                                        : ", waiting to begin play");
        out.Append(value.HasMatchStarted() ? ", started here" : ", not started here");
    });
    out.Append("\n");
    return out.Status();
}

} // namespace rocks::net
