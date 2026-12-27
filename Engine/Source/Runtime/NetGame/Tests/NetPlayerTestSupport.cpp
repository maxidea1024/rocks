#include "NetPlayerTestSupport.h"

#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Private/ReceivedPlayTestAccess.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <stdio.h>
#include <string.h>

namespace rocks::net::test::player {

using rocks::detail::ReceivedPlayTestAccess;

PlayLog* PlayLog::first_ = nullptr;
bool PlayedController::makesState = true;
bool PlayedController::notesJoins = false;

PlayLog::PlayLog(World& world) noexcept : world_(&world), next_(first_) {
    first_ = this;
}

PlayLog::~PlayLog() {
    PlayLog** link = &first_;
    while (*link != this) {
        link = &(*link)->next_;
    }

    *link = next_;
}

void PlayLog::Note(World& world, const char* hook, ObjectHandle self, ObjectHandle first,
                   ObjectHandle second) noexcept {
    for (PlayLog* log = first_; log != nullptr; log = log->next_) {
        if (log->world_ != &world || (!log->starts && strcmp(hook, "pawn.start") == 0)) {
            continue;
        }

        const PlayCall call{hook, self, first, second};
        CHECK(log->count < MaxCalls);
        if (log->count < MaxCalls) {
            log->calls[log->count++] = call;
        }

        if (log->react != nullptr) {
            log->react(world, call, log->user);
        }
    }
}

uint32 PlayLog::Count(const char* hook) const noexcept {
    uint32 found = 0;
    for (uint32 index = 0; index < count; ++index) {
        found += strcmp(calls[index].hook, hook) == 0;
    }

    return found;
}

bool PlayLog::Is(Span<const char* const> hooks) const noexcept {
    bool same = count == hooks.Size();
    for (uint32 index = 0; same && index < count; ++index) {
        same = strcmp(calls[index].hook, hooks[index]) == 0;
    }

    if (!same) {
        printf("  calls:");
        for (uint32 index = 0; index < count; ++index) {
            printf(" %s", calls[index].hook);
        }

        printf("\n");
    }

    return same;
}

Result<void> RegisterPlayerTypes(TypeRegistry& types) noexcept {
    if (auto pawn = RegisterNativeClass<PlayedPawn>(types); !pawn) {
        return Result<void>::Failure(pawn.Error());
    }

    if (auto noter = RegisterNativeClass<JoinNoter>(types); !noter) {
        return Result<void>::Failure(noter.Error());
    }

    if (auto controller = RegisterNativeClass<PlayedController>(types); !controller) {
        return Result<void>::Failure(controller.Error());
    }

    auto counter = RegisterNativeClass<StartCounter>(types);
    return counter ? Result<void>::Success() : Result<void>::Failure(counter.Error());
}

Span<const WorldSubsystemType> PlayerSubsystems() noexcept {
    static const WorldSubsystemType types[] = {GameplayWorldSubsystem::Type()};
    return types;
}

ObjectHandle PawnOf(World& world, ObjectHandle controller) noexcept {
    return Read<Controller>(world, controller,
                            [](Controller& value) noexcept { return value.PawnHandle(); });
}

ObjectHandle StateOf(World& world, ObjectHandle controller) noexcept {
    return Read<Controller>(world, controller,
                            [](Controller& value) noexcept { return value.PlayerStateHandle(); });
}

ObjectHandle ControllerOf(World& world, ObjectHandle pawn) noexcept {
    return Read<Pawn>(world, pawn, [](Pawn& value) noexcept { return value.ControllerHandle(); });
}

ObjectHandle PawnStateOf(World& world, ObjectHandle pawn) noexcept {
    return Read<Pawn>(world, pawn, [](Pawn& value) noexcept { return value.PlayerStateHandle(); });
}

ObjectHandle StatePawnOf(World& world, ObjectHandle state) noexcept {
    return Read<PlayerState>(world, state,
                             [](PlayerState& value) noexcept { return value.PawnHandle(); });
}

ObjectHandle InputOf(World& world, ObjectHandle pawn) noexcept {
    return Read<Pawn>(world, pawn,
                      [](Pawn& value) noexcept { return value.PlayerInputComponent(); });
}

ObjectHandle ViewTargetOf(World& world, ObjectHandle controller) noexcept {
    const ObjectHandle camera =
        Read<PlayerController>(world, controller, [](PlayerController& value) noexcept {
            return value.CameraDirectorHandle();
        });
    return Read<CameraDirector>(world, camera,
                                [](CameraDirector& value) noexcept { return value.ViewTarget(); });
}

ControllerState PhaseOf(World& world, ObjectHandle controller) noexcept {
    return Read<Controller>(world, controller,
                            [](Controller& value) noexcept { return value.State(); });
}

PlayerLink::PlayerLink(bool playing) noexcept
    : link(playing, PlayerSubsystems(), nullptr, {}, WorldTypes::Engine) {
}

ObjectHandle PlayerLink::Login() noexcept {
    controller = LoginOther();
    ++serial;
    CHECK(Server().With<PlayerController>(controller, [this](PlayerController& value) noexcept {
        ReceivedPlayTestAccess::SetSerial(value, serial);
    }));
    Sync();
    return controller;
}

ObjectHandle PlayerLink::LoginOther() noexcept {
    auto made = Server().SpawnActor<PlayedController>();
    CHECK(made);
    const ObjectHandle spawned = made ? made.Value() : ObjectHandle{};
    // 접속한 사람 대신 자신을 적는다. 비어 있지만 않으면 된다.
    CHECK(Server().With<PlayerController>(
        spawned, [spawned](PlayerController& value) noexcept { value.SetRemotePlayer(spawned); }));
    return spawned;
}

ObjectHandle PlayerLink::SpawnPawn() noexcept {
    auto made = Server().SpawnActor<PlayedPawn>();
    CHECK(made);
    return made ? made.Value() : ObjectHandle{};
}

void PlayerLink::Possess(ObjectHandle who, ObjectHandle pawn) noexcept {
    CHECK(Server().With<Controller>(who, [pawn](Controller& value) noexcept {
        if (pawn.IsNull()) {
            value.UnPossess();
        } else {
            CHECK(value.Possess(pawn));
        }
    }));
    Sync();
}

void PlayerLink::Sync() noexcept {
    const bool live = Server().HasActor(controller) && !Server().IsPendingDestroy(controller);
    link.server.replication->SyncPlayer(link.connection, live ? controller : ObjectHandle{},
                                        live ? PawnOf(Server(), controller) : ObjectHandle{});
}

void PlayerLink::Settle() noexcept {
    // 등록한 frame 뒤에 연결이 정해지고, 그다음 frame에 도착한다.
    for (uint32 step = 0; step < 4; ++step) {
        Sync();
        CHECK(link.Step());
    }

    CHECK(link.error == ErrorCode::None);
}

void PlayerLink::Begin() noexcept {
    const ObjectHandle mine = Mine();
    REQUIRE(!mine.IsNull());
    CHECK(Client().With<PlayerController>(mine, [mine](PlayerController& value) noexcept {
        value.SetPlayer(mine, nullptr, 0);
        ReceivedPlayTestAccess::Begin(value);
    }));
}

bool PlayerLink::IsLinked(ObjectHandle pawn) noexcept {
    const ObjectHandle mine = Remote(controller);
    const ObjectHandle state = Remote(StateOf(Server(), controller));
    const ObjectHandle body = Remote(pawn);
    if (mine.IsNull() || state.IsNull() || (body.IsNull() && !pawn.IsNull())) {
        return false;
    }

    bool same = Mine() == mine && PawnOf(Client(), mine) == body &&
                StateOf(Client(), mine) == state && StatePawnOf(Client(), state) == body;
    if (!body.IsNull()) {
        same = same && ControllerOf(Client(), body) == mine && PawnStateOf(Client(), body) == state;
    }

    return same;
}

} // namespace rocks::net::test::player
