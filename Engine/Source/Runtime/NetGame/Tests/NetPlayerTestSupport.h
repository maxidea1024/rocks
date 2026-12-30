#pragma once

#include "NetWorldReceiverTestSupport.h"

#include <Base/TypeTraits.h>
#include <Gameplay/Components/ControllerComponent.generated.h>
#include <Gameplay/Components/ControllerComponent.h>
#include <Gameplay/Components/GameStateComponent.generated.h>
#include <Gameplay/Components/GameStateComponent.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <TestSupport/Test.h>

// 받은 플레이어를 잇는 시험의 도구다(Docs/Design/GameNetworking 6.65절). GameInstance 없이 World
// 둘로 한다.
namespace rocks::net::test::player {

// 게임이 받은 알림 하나다.
struct PlayCall {
    const char* hook = nullptr;
    ObjectHandle self;
    // 인자로 받은 handle이다.
    ObjectHandle first;
    ObjectHandle second;
};

// 살아 있는 동안 world의 PlayedPawn과 PlayedController가 받은 알림을 차례대로 적는다.
class PlayLog {
public:
    explicit PlayLog(World& world) noexcept;
    ~PlayLog();

    PlayLog(const PlayLog&) = delete;
    PlayLog& operator=(const PlayLog&) = delete;

    static void Note(World& world, const char* hook, ObjectHandle self, ObjectHandle first = {},
                     ObjectHandle second = {}) noexcept;

    void Clear() noexcept {
        count = 0;
    }

    uint32 Count(const char* hook) const noexcept;
    // hook마다 이름만 차례대로 견준다. 다르면 받은 것을 찍는다.
    bool Is(Span<const char* const> hooks) const noexcept;

    static constexpr uint32 MaxCalls = 128;
    PlayCall calls[MaxCalls];
    uint32 count = 0;
    // 적은 뒤에 부른다. 게임이 hook 안에서 하는 일이다.
    void (*react)(World& world, const PlayCall& call, void* user) noexcept = nullptr;
    void* user = nullptr;
    // OnStart도 적는다. 언제 시작하는지는 조종과 따로라 보통은 뺀다.
    bool starts = false;

private:
    World* world_;
    PlayLog* next_;
    static PlayLog* first_;
};

class PlayedPawn final : public Pawn {
    ROCKS_NATIVE_TYPE(PlayedPawn, Pawn, 0x4d9a2be8c17f6035ull, 0xa86e30f5194cd27bull)

public:
    explicit PlayedPawn(Allocator& allocator) noexcept : Pawn(allocator) {
        autoPossessAi = AutoPossessAi::Disabled;
    }

    // 살아 있는 채로 조종에서 떨어진다.
    void LetGo() noexcept {
        DetachFromControllerPendingDestroy();
    }

    ObjectHandle MovementBaseComponent() const noexcept override {
        return base;
    }

    // 딛고 선 component다. 시험이 정한다.
    ObjectHandle base;

    void OnStart() noexcept override {
        PlayLog::Note(GetWorld(), "pawn.start", Handle());
    }

protected:
    void OnPossessed(ObjectHandle controller) noexcept override {
        PlayLog::Note(GetWorld(), "pawn.possessed", Handle(), controller);
    }

    void OnUnpossessed() noexcept override {
        PlayLog::Note(GetWorld(), "pawn.unpossessed", Handle());
    }

    void OnControllerChanged(ObjectHandle previous, ObjectHandle current) noexcept override {
        PlayLog::Note(GetWorld(), "pawn.controller", Handle(), previous, current);
    }

    void OnRestart() noexcept override {
        PlayLog::Note(GetWorld(), "pawn.restart", Handle());
    }

    void OnSetupPlayerInput(InputComponent&) noexcept override {
        PlayLog::Note(GetWorld(), "pawn.input", Handle());
    }
};

// 붙은 PlayerController가 사람과 이어졌다는 알림을 적는다.
class JoinNoter final : public ControllerComponent {
    ROCKS_NATIVE_TYPE(JoinNoter, ControllerComponent, 0x5be14c97a3d0862full, 0x861d2fb7e94ac053ull)

public:
    explicit JoinNoter(Allocator& allocator) noexcept : ControllerComponent(allocator) {
    }

protected:
    void OnReceivedPlayer() noexcept override {
        PlayLog::Note(GetWorld(), "controller.received", ControllerHandle());
    }
};

class PlayedController final : public PlayerController {
    ROCKS_NATIVE_TYPE(PlayedController, PlayerController, 0x72c8f1036bd54e9aull,
                      0x9b05d7e24a81c36full)

public:
    explicit PlayedController(Allocator& allocator) noexcept : PlayerController(allocator) {
        wantsPlayerState = makesState;
    }

    // 거짓인 동안 만든 것은 PlayerState가 없다.
    static bool makesState;
    // 참인 동안 만든 것에는 JoinNoter가 붙는다.
    static bool notesJoins;

    Result<void> OnAwake() noexcept override {
        if (!notesJoins) {
            return Result<void>::Success();
        }

        auto added = GetWorld().AddComponent<JoinNoter>(Handle());
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

protected:
    void OnNewPawn(ObjectHandle pawn) noexcept override {
        PlayLog::Note(GetWorld(), "controller.new", Handle(), pawn);
    }

    void OnPossessedPawnChanged(ObjectHandle previous, ObjectHandle current) noexcept override {
        PlayLog::Note(GetWorld(), "controller.changed", Handle(), previous, current);
    }
};

// 경기가 시작했다는 알림을 센다. 생성자가 스스로 붙이지 않으므로 시험이 붙인다.
class StartCounter final : public GameStateComponent {
    ROCKS_NATIVE_TYPE(StartCounter, GameStateComponent, 0x18e5b7d40c93fa62ull,
                      0xd43f926ab07e581cull)

public:
    explicit StartCounter(Allocator& allocator) noexcept : GameStateComponent(allocator) {
    }

    uint32 started = 0;

protected:
    void OnGameStarted() noexcept override {
        ++started;
    }
};

// 위의 타입을 등록한다. 엔진과 말하는 두 쪽의 타입 표가 같아야 하므로 net_game의 시험 타입에 든다.
Result<void> RegisterPlayerTypes(TypeRegistry& types) noexcept;

// GameplayWorldSubsystem 하나다. World가 끝날 때까지 있다.
Span<const WorldSubsystemType> PlayerSubsystems() noexcept;

// actor의 T에서 값을 읽는다. 없으면 실패로 적고 기본값이다.
template <class T, class Function>
auto Read(World& world, ObjectHandle actor, Function&& function) noexcept {
    auto read = world.With<T>(actor, static_cast<Function&&>(function));
    CHECK(read);
    using Value = RemoveCvRefT<decltype(read.Value())>;
    return read ? read.Value() : Value{};
}

ObjectHandle PawnOf(World& world, ObjectHandle controller) noexcept;
ObjectHandle StateOf(World& world, ObjectHandle controller) noexcept;
ObjectHandle ControllerOf(World& world, ObjectHandle pawn) noexcept;
ObjectHandle PawnStateOf(World& world, ObjectHandle pawn) noexcept;
ObjectHandle StatePawnOf(World& world, ObjectHandle state) noexcept;
ObjectHandle InputOf(World& world, ObjectHandle pawn) noexcept;
ObjectHandle ViewTargetOf(World& world, ObjectHandle controller) noexcept;
ControllerState PhaseOf(World& world, ObjectHandle controller) noexcept;

// 서버와 클라이언트 World, 그리고 이 연결의 플레이어다.
struct PlayerLink {
    explicit PlayerLink(bool playing = true) noexcept;

    // 이 연결의 PlayerController를 만들고 번호를 적는다. PlayerState도 함께 생긴다.
    ObjectHandle Login() noexcept;
    // 다른 플레이어의 것이다. 이 연결에는 PlayerController가 가지 않는다.
    ObjectHandle LoginOther() noexcept;
    ObjectHandle SpawnPawn() noexcept;
    // 서버의 Possess다. pawn이 null이면 놓는다. 세션이 하듯 소유와 조종을 연결에 맞춘다.
    void Possess(ObjectHandle who, ObjectHandle pawn) noexcept;
    void Sync() noexcept;

    // 몇 frame을 돌아 모두 도착하게 한다.
    void Settle() noexcept;

    // 받은 PlayerController를 이쪽 사람과 잇는다.
    void Begin() noexcept;

    ObjectHandle Remote(ObjectHandle actor) noexcept {
        return link.Remote(actor);
    }

    // 이쪽이 고른 PlayerController다.
    ObjectHandle Mine() noexcept {
        return Gameplay().ReceivedPlayerController();
    }

    World& Server() noexcept {
        return *link.server.world;
    }

    World& Client() noexcept {
        return *link.client.world;
    }

    GameplayWorldSubsystem& Gameplay() noexcept {
        return *Client().GetSubsystem<GameplayWorldSubsystem>();
    }

    // 이쪽의 PlayerController·Pawn·PlayerState가 서버와 똑같이 이어졌는지다.
    bool IsLinked(ObjectHandle pawn) noexcept;

    WorldLink link;
    // 서버의 것이다.
    ObjectHandle controller;
    uint32 serial = 0;
};

} // namespace rocks::net::test::player
