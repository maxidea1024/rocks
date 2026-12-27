// 클라이언트가 받은 조종을 잇고 게임에 알린다(Docs/Design/GameNetworking 6.65절). 서버의 Possess와
// 같은 순서로 부르고, 권한 쪽 hook(OnPossess·OnPossessed·OnUnPossess·OnUnpossessed)만 뺀다.
#include <Core/Diagnostics/Log.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <World/World.h>

namespace rocks {

namespace received_possession {

bool IsLive(World& world, ObjectHandle actor) noexcept {
    const auto state = world.GetActorState(actor);
    return state && state.Value() != ActorState::PendingDestroy;
}

} // namespace received_possession

void GameplayWorldSubsystem::ChooseReceivedController() noexcept {
    ObjectHandle chosen = received_possession::IsLive(*world_, receivedController_)
                              ? receivedController_
                              : ObjectHandle{};
    for (const ObjectHandle controller : controllers_) {
        const auto serial = world_->With<PlayerController>(
            controller, [](PlayerController& value) noexcept { return value.playerSerial_; });
        if (!serial || !received_possession::IsLive(*world_, controller)) {
            continue;
        }

        // 고른 것이 없어졌다가 같은 객체로 다시 올 수 있다(서버가 복제를 껐다 켰다).
        const bool returned =
            chosen.IsNull() && receivedSerial_ != 0 && serial.Value() == receivedSerial_;
        if (serial.Value() > receivedSerial_ || returned) {
            chosen = controller;
            receivedSerial_ = serial.Value();
        }
    }

    if (chosen == receivedController_) {
        return;
    }

    const ObjectHandle previous = receivedController_;
    receivedController_ = chosen;
    // 새것이 잇기 전에 옛것을 끝까지 푼다. 같은 Pawn이면 입력 컴포넌트를 새것이 다시 만든다. 옛것이
    // 남아 있는 동안 같은 입력을 함께 받지 않게 이쪽 사람도 뗀다.
    (void)world_->With<PlayerController>(previous, [](PlayerController& value) noexcept {
        value.ReleaseReplicated();
        value.ClearPlayer();
    });
}

void PlayerController::SetPlayerSerial(uint32 serial) noexcept {
    playerSerial_ = serial;
    ROCKS_NET_DIRTY(playerSerial_);
}

PlayerController::PossessionView PlayerController::ViewPossession() const noexcept {
    return {playerSerial_, possessCount_, linkedPawn_, announcedPawn_, playerReady_ && HasPlayer()};
}

void PlayerController::BeginReplicatedPlay() noexcept {
    playerReady_ = true;
    LinkReplicated({});
}

void PlayerController::LinkReplicated(ObjectHandle ending) noexcept {
    World& world = GetWorld();
    auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (world.HasAuthority() || gameplay == nullptr) {
        return;
    }

    gameplay->ChooseReceivedController();
    const ObjectHandle chosen = gameplay->receivedController_;
    if (chosen == Handle()) {
        endingPawn_ = ending.IsNull() ? endingPawn_ : ending;
        SyncPossession();
    } else {
        (void)world.With<PlayerController>(
            chosen, [](PlayerController& value) noexcept { value.SyncPossession(); });
    }
}

void PlayerController::ReleaseReplicated() noexcept {
    // 다시 고르는 일은 없다. 이제부터 이을 Pawn은 없는 것으로 본다.
    releasing_ = true;
    LinkReceivedPawn();
    AnnounceRelease();
}

ObjectHandle PlayerController::ReceivedPawn() const noexcept {
    const ObjectHandle pawn = PawnHandle();
    return releasing_ || pawn == endingPawn_ || !received_possession::IsLive(GetWorld(), pawn)
               ? ObjectHandle{}
               : pawn;
}

void PlayerController::LinkReceivedPawn() noexcept {
    World& world = GetWorld();
    const ObjectHandle self = Handle();
    const ObjectHandle pawn = ReceivedPawn();
    if (linkedPawn_ != pawn) {
        if (!linkedPawn_.IsNull()) {
            RemovePawnTickDependency(linkedPawn_);
            (void)world.With<Pawn>(linkedPawn_, [self](Pawn& value) noexcept {
                value.controller_ = value.controller_ == self ? ObjectHandle{} : value.controller_;
            });
        }

        linkedPawn_ = pawn;
        if (!pawn.IsNull()) {
            AddPawnTickDependency(pawn);
        }
    }

    if (!pawn.IsNull()) {
        (void)world.With<Pawn>(pawn, [self](Pawn& value) noexcept { value.controller_ = self; });
    }
}

void PlayerController::SyncPossession() noexcept {
    resyncPossession_ = true;
    if (syncingPossession_) {
        LinkReceivedPawn();
        return;
    }

    syncingPossession_ = true;
    for (uint32 round = 0; resyncPossession_; ++round) {
        if (round == MaxPossessionRounds) {
            Log::Error(LogGameplay,
                       "The game changed the pawn of a player {Count} times while it was told "
                       "about the change; it is told again when the server sends another change",
                       round);
            break;
        }

        resyncPossession_ = false;
        LinkReceivedPawn();
        AnnouncePossession();
    }

    resyncPossession_ = false;
    syncingPossession_ = false;
    // 끝나는 중이라는 말은 이번에만 듣는다. 살아 있는 Pawn이 스스로 떨어진 것이면 서버가 다시 잡게
    // 할 수 있다.
    endingPawn_ = {};
}

bool PlayerController::IsAnnouncing(uint32 ticket, ObjectHandle pawn) const noexcept {
    return announceTicket_ == ticket && linkedPawn_ == pawn && ReceivedPawn() == pawn &&
           received_possession::IsLive(GetWorld(), Handle());
}

void PlayerController::AnnouncePossession() noexcept {
    const ObjectHandle pawn = linkedPawn_;
    const ObjectHandle previous = announcedPawn_;
    if (previous == pawn && (pawn.IsNull() || announcedCount_ == possessCount_)) {
        return;
    }

    const uint32 ticket = announceTicket_ + (previous.IsNull() ? 0 : 1);
    AnnounceRelease();
    // hook이 이 PlayerController나 Pawn을 없앴거나 조종을 바꿨으면 다음 차례가 새 값으로 한다.
    if (pawn.IsNull() || !playerReady_ || !HasPlayer() || !IsAnnouncing(ticket, pawn)) {
        return;
    }

    AnnounceControl(previous, pawn);
}

void PlayerController::AnnounceRelease() noexcept {
    const ObjectHandle pawn = announcedPawn_;
    if (pawn.IsNull()) {
        return;
    }

    announcedPawn_ = {};
    const uint32 ticket = ++announceTicket_;
    const ObjectHandle self = Handle();
    World& world = GetWorld();
    if (pawn == endingPawn_ || !received_possession::IsLive(world, pawn)) {
        SetState(ControllerState::Inactive);
    }

    (void)world.With<Pawn>(pawn, [self](Pawn& value) noexcept { value.ReleaseReceived(self); });
    EndControl();
    if (announceTicket_ == ticket) {
        OnNewPawn({});
    }

    if (announceTicket_ == ticket) {
        OnPossessedPawnChanged(pawn, {});
    }
}

void PlayerController::AnnounceControl(ObjectHandle previous, ObjectHandle pawn) noexcept {
    announcedPawn_ = pawn;
    announcedCount_ = possessCount_;
    const uint32 ticket = ++announceTicket_;
    const ObjectHandle self = Handle();
    (void)GetWorld().With<Pawn>(pawn, [self](Pawn& value) noexcept {
        value.controller_ = self; // 놓기가 비웠을 수 있다
        value.OnControllerChanged({}, self);
    });
    if (IsAnnouncing(ticket, pawn)) {
        RestartPawn(pawn);
    }

    if (IsAnnouncing(ticket, pawn)) {
        BeginControl(pawn);
    }

    // hook이 Pawn이나 자신을 없앴으면 남은 것을 부르지 않는다. 놓기는 끝날 때 온다.
    // 같은 Pawn을 다시 잡은 것은 서버의 Possess도 바뀐 것으로 알리지 않는다.
    if (IsAnnouncing(ticket, pawn) && previous != pawn) {
        OnNewPawn(pawn);
    }

    if (IsAnnouncing(ticket, pawn) && previous != pawn) {
        OnPossessedPawnChanged(previous, pawn);
    }
}

void Pawn::ReleaseReceived(ObjectHandle controller) noexcept {
    if (!controller_.IsNull() && controller_ != controller) {
        return;
    }

    DestroyPlayerInput();
    controller_ = {};
    OnControllerChanged(controller, {});
    (void)ConsumeMovementInputVector();
}

void Pawn::OnPlayerStateReplicated(const WeakObjectRef<PlayerState>& previous) noexcept {
    // 두 Pawn이 PlayerState를 주고받으면 알림의 순서가 정해져 있지 않다. 자기를 가리킬 때만 비운다.
    World& world = GetWorld();
    const ObjectHandle self = Handle();
    (void)world.With<PlayerState>(previous.Handle(), [self](PlayerState& state) noexcept {
        state.pawn_ = state.pawn_ == self ? ObjectHandle{} : state.pawn_;
    });
    (void)world.With<PlayerState>(PlayerStateHandle(),
                                  [self](PlayerState& state) noexcept { state.pawn_ = self; });
}

} // namespace rocks
