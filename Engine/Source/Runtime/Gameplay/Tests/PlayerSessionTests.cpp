#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/Player.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorRegeneration.h>
#include <stdio.h>
#include <string.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 접속한 플레이어의 로그인·퇴장·비활성 PlayerState, GameInstance Subsystem의 World hook, 클라이언트
// World의 시작 시험이다(Docs/Design/EngineRuntime 44.12절, NW4c1). 네트워크 없이 돈다.
using namespace rocks;
namespace gameplay_player_session_tests_file {

namespace {

constexpr uint32 MaxEvents = 48;
const char* events[MaxEvents] = {};
uint32 eventCount = 0;

void Record(const char* text) noexcept {
    if (eventCount < MaxEvents) {
        events[eventCount++] = text;
    }
}

// 기록을 비교하고 비운다.
template <uint32 Count>
bool TookEvents(const char* const (&expected)[Count]) noexcept {
    bool same = eventCount == Count;
    for (uint32 index = 0; same && index < Count; ++index) {
        same = strcmp(events[index], expected[index]) == 0;
    }

    if (!same) {
        printf("  events:");
        for (uint32 index = 0; index < eventCount; ++index) {
            printf(" %s", events[index]);
        }

        printf("\n");
    }

    eventCount = 0;
    return same;
}

// 접속한 사람 자리다(실제 구현은 NetGame의 NetPlayer).
class RemotePlayer final : public Player {
    ROCKS_NATIVE_TYPE(RemotePlayer, Player, 0x4e1b9d72c05f83a6ull, 0xa7306fe8125dbc94ull)

public:
    explicit RemotePlayer(Allocator& allocator) noexcept : Player(allocator) {
    }
};

class SessionDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(SessionDirector, GameDirector, 0x6fd2084ab91e7c35ull, 0x18c5e7a03f9d624bull)

public:
    explicit SessionDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
    }

    Result<void> InitNewPlayer(ObjectHandle controller) noexcept override {
        Record("init");
        if (onInit != nullptr) {
            onInit(GetWorld(), controller);
        }

        return failInit ? Result<void>::Failure(ErrorCode::DependencyFailed)
                        : Result<void>::Success();
    }

    void PostLogin(ObjectHandle controller) noexcept override {
        // 이을 것(Player·이름·계정)이 모두 이어진 뒤다.
        auto named =
            GetWorld().With<PlayerController>(controller, [&](PlayerController& value) noexcept {
                CHECK(!value.PlayerHandle().IsNull());
                auto name = GetWorld().With<PlayerState>(
                    value.PlayerStateHandle(),
                    [](PlayerState& state) noexcept { return !state.PlayerName().IsEmpty(); });
                return name && name.Value();
            });
        Record(named && named.Value() ? "postlogin:named" : "postlogin");
        if (onPostLogin != nullptr) {
            onPostLogin(GetWorld(), controller);
        }

        GameDirector::PostLogin(controller);
    }

    void Logout(ObjectHandle) noexcept override {
        Record("logout");
    }

    void OnPlayerStarted(ObjectHandle controller) noexcept override {
        ++starts;
        startedController = controller;
        if (onStarted != nullptr) {
            onStarted(GetWorld(), controller);
        }
    }

    Result<void> StartPlay() noexcept override {
        if (auto started = GameDirector::StartPlay(); !started) {
            return started;
        }

        return failStart ? Result<void>::Failure(ErrorCode::DependencyFailed)
                         : Result<void>::Success();
    }

    bool KeepInactivePlayerState(ObjectHandle controller) noexcept override {
        // Logout 다음이고 PlayerController는 아직 PlayerState를 안다. Player는 나가는 쪽이 먼저
        // 끊으므로, PlayerController를 직접 파괴했을 때만 아직 이어져 있다.
        auto known =
            GetWorld().With<PlayerController>(controller, [](PlayerController& value) noexcept {
                return !value.PlayerStateHandle().IsNull() &&
                       value.PlayerHandle().IsNull() != destroyedDirectly;
            });
        CHECK(known && known.Value());
        Record("keep?");
        return keep;
    }

    // 시험이 hook 안에서 부를 것이다.
    using Hook = void (*)(World& world, ObjectHandle controller) noexcept;
    static inline Hook onInit = nullptr;
    static inline Hook onPostLogin = nullptr;
    static inline Hook onStarted = nullptr;
    static inline uint32 starts = 0;
    static inline ObjectHandle startedController;
    static inline bool failInit = false;
    // World를 시작한 뒤 실패를 돌려준다.
    static inline bool failStart = false;
    static inline bool keep = true;
    static inline bool destroyedDirectly = false;
};

// World hook을 남기는 Subsystem 둘이다(같은 코드, 이름만 다르다).
template <int Index>
class HookSubsystem final : public GameInstanceSubsystem {
public:
    Result<void> OnWorldOpening(GameInstance& game, World& world,
                                const MapDesc& map) noexcept override {
        Record(Index == 0 ? "a.open" : "b.open");
        CHECK(world.State() == WorldState::Initialized);
        CHECK(game.CurrentWorld() == nullptr);
        CHECK(map.name == world.Name());
        // 여는 중에는 다시 열거나 모드를 바꿀 수 없다.
        MapDesc again;
        again.name = "Again";
        CHECK(game.OpenWorld(again).Error() == ErrorCode::Busy);
        if (game.GetNetMode() != NetMode::DedicatedServer) {
            CHECK(game.SetNetMode(NetMode::Client).Error() == ErrorCode::Busy);
        }

        return failOpen ? Result<void>::Failure(ErrorCode::NotReady) : Result<void>::Success();
    }

    void OnWorldEnding(GameInstance& game, World& world) noexcept override {
        Record(Index == 0 ? "a.end" : "b.end");
        // World가 아직 살아 있다. 시작을 기다리던 클라이언트의 World면 Initialized다.
        CHECK(world.State() == WorldState::Playing || world.State() == WorldState::Initialized);
        CHECK(game.CurrentWorld() == &world);
        MapDesc again;
        again.name = "Again";
        CHECK(!game.OpenWorld(again));
        if (onEnding != nullptr) {
            onEnding(game, world);
        }
    }

    void OnWorldClosing(GameInstance& game, World& world) noexcept override {
        Record(Index == 0 ? "a.close" : "b.close");
        CHECK(world.State() != WorldState::Playing);
        MapDesc again;
        again.name = "Again";
        CHECK(!game.OpenWorld(again));
        if (switchOnClose) {
            // 다음 World의 모드는 옛 World를 닫는 동안까지 정할 수 있다.
            switchOnClose = false;
            CHECK(game.SetNetMode(NetMode::Client).IsOk());
        }
    }

    void OnPlayerJoined(GameInstance& game, World& world,
                        ObjectHandle controller) noexcept override {
        Record(Index == 0 ? "a.joined" : "b.joined");
        CHECK(game.CurrentWorld() == &world);
        // 이을 것은 모두 이어졌고 Pawn은 아직 없다.
        auto linked =
            world.With<PlayerController>(controller, [](PlayerController& value) noexcept {
                return !value.PlayerHandle().IsNull() && !value.PlayerStateHandle().IsNull() &&
                       value.PawnHandle().IsNull();
            });
        CHECK(linked && linked.Value());
        if (leaveOnJoin) {
            leaveOnJoin = false;
            REQUIRE(world.DestroyActor(controller));
        }
    }

    void OnInstanceTick(GameInstance& game) noexcept override {
        ++ticks;
        if (openOnTick) {
            openOnTick = false;
            MapDesc map;
            map.name = "FromTick";
            CHECK(game.OpenWorld(map).IsOk());
            // 미루지 않고 바로 열렸다.
            CHECK(!game.HasPendingOpen() && game.CurrentWorld() != nullptr &&
                  game.CurrentWorld()->Name() == StringView("FromTick"));
        }
    }

    // 시험이 OnWorldEnding 안에서 부를 것이다.
    static inline void (*onEnding)(GameInstance& game, World& world) noexcept = nullptr;
    static inline bool failOpen = false;
    static inline bool openOnTick = false;
    static inline bool switchOnClose = false;
    static inline bool leaveOnJoin = false;
    static inline uint32 ticks = 0;
};

using HookA = HookSubsystem<0>;
using HookB = HookSubsystem<1>;

const GameInstanceSubsystemType hookSubsystems[] = {
    MakeSubsystemType<GameInstanceSubsystem, HookA>("HookA"),
    MakeSubsystemType<GameInstanceSubsystem, HookB>("HookB")};

GameInstanceClient* activeClient = nullptr;

// OnWorldEnding 안에서 볼 플레이어와 쓸 엔진이다.
ObjectHandle endingPlayer;
Engine* endingEngine = nullptr;

// 플레이어가 아직 살아 있는지 보고 여느 때처럼 내보낸다.
void LogoutWhileEnding(GameInstance& game, World& world) noexcept {
    ObjectHandle controller;
    CHECK(game.WithPlayer(endingPlayer, [&controller](Player& value) noexcept {
        controller = value.PlayerControllerHandle();
    }));
    auto state = world.GetActorState(controller);
    CHECK(state && state.Value() == ActorState::Playing);
    CHECK(game.LogoutPlayer(endingPlayer));
    state = world.GetActorState(controller);
    CHECK(state && state.Value() == ActorState::PendingDestroy);
}

void DestroyWhileEnding(GameInstance& game, World& world) noexcept {
    CHECK(endingEngine->DestroyWorld(&world, EndPlayReason::Quit));
    CHECK(game.CurrentWorld() == nullptr);
}

// 초기화할 때 본 World의 권한과 스트리밍 방식을 남긴다.
class ModeProbeSubsystem final : public WorldSubsystem {
public:
    Result<void> Initialize(World& world) noexcept override {
        authority = world.HasAuthority();
        streaming = world.StreamingMode();
        return Result<void>::Success();
    }

    static inline bool authority = false;
    static inline WorldStreamingMode streaming = WorldStreamingMode::BySources;
};

const WorldSubsystemType modeProbe[] = {
    MakeSubsystemType<WorldSubsystem, ModeProbeSubsystem>("ModeProbe")};

// 시작할 때 다른 World를 열려고 하는 Actor다.
class StartActor final : public Actor {
    ROCKS_NATIVE_TYPE(StartActor, Actor, 0x9b4c27e1d8f05a63ull, 0x3e60b1f7a2894dc5ull)

public:
    explicit StartActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void OnStart() noexcept override {
        Record("start");
        if (reopen) {
            auto opened = activeClient->WithInstance([](GameInstance& game) noexcept {
                MapDesc map;
                map.name = "FromStart";
                return game.OpenWorld(map);
            });
            CHECK(opened.Error() == ErrorCode::Busy);
        }
    }

    static inline bool reopen = false;
};

Result<void> PopulateStart(World& world, PreparedLevel*, void* context) noexcept {
    if (context != nullptr) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    auto spawned = world.SpawnActor<StartActor>();
    return spawned ? Result<void>::Success() : Result<void>::Failure(spawned.Error());
}

Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
    if (auto player = RegisterNativeClass<RemotePlayer>(types); !player) {
        return Result<void>::Failure(player.Error());
    }

    if (auto actor = RegisterNativeClass<StartActor>(types); !actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto director = RegisterNativeClass<SessionDirector>(types);
    return director ? Result<void>::Success() : Result<void>::Failure(director.Error());
}

struct Fixture {
    Fixture() noexcept {
        game.timeStep = {1.0 / 60.0, 0.25, 8};
        game.netMode = NetMode::DedicatedServer;
        game.defaultMap.name = "Arena";
        game.defaultDirectorType = ObjectTypeIdOf<SessionDirector>();
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
        config.registerTypes = &RegisterTestTypes;
        eventCount = 0;
        SessionDirector::starts = 0;
        SessionDirector::startedController = {};
    }

    Result<void> Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        if (!madeClient) {
            return Result<void>::Failure(madeClient.Error());
        }

        client = Move(madeClient.Value());
        activeClient = client.Get();
        config.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeEngine) {
            return Result<void>::Failure(madeEngine.Error());
        }

        engine = Move(madeEngine.Value());
        return engine->Initialize(config);
    }

    ~Fixture() {
        ReleasePlayers();
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
        activeClient = nullptr;
        SessionDirector::failInit = false;
        SessionDirector::failStart = false;
        SessionDirector::keep = true;
        HookA::onEnding = nullptr;
        HookB::onEnding = nullptr;
        endingPlayer = {};
        endingEngine = nullptr;
        HookA::failOpen = false;
        HookB::failOpen = false;
        HookA::openOnTick = false;
        HookA::switchOnClose = false;
        HookA::leaveOnJoin = false;
        SessionDirector::destroyedDirectly = false;
        SessionDirector::onInit = nullptr;
        SessionDirector::onPostLogin = nullptr;
        SessionDirector::onStarted = nullptr;
        StartActor::reopen = false;
    }

    // 시험이 Shutdown을 직접 부르기 바로 앞에 부른다. root가 남아 있으면 Registry가 Busy다. 다음 GC
    // 전까지 객체는 살아 있어 끝내는 hook이 본다.
    void ReleasePlayers() noexcept {
        for (RootRef<RemotePlayer>& root : roots) {
            root.Reset();
        }
    }

    template <class Function>
    auto With(Function&& function) noexcept {
        return client->WithInstance(static_cast<Function&&>(function));
    }

    World* Current() noexcept {
        auto world = With([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return world ? reinterpret_cast<World*>(world.Value()) : nullptr;
    }

    Result<void> Open(const char* name) noexcept {
        MapDesc map;
        map.name = name;
        return With([&map](GameInstance& instance) noexcept { return instance.OpenWorld(map); });
    }

    GameplayWorldSubsystem* Gameplay() noexcept {
        World* world = Current();
        return world != nullptr ? world->GetSubsystem<GameplayWorldSubsystem>() : nullptr;
    }

    // 접속한 사람을 만든다. account가 비면 확인하지 않은 접속이다.
    ObjectHandle Join(StringView account, StringView name) noexcept {
        ObjectRegistry& objects = engine->Objects();
        auto made =
            objects.NewObject<RemotePlayer>(objects.OwnerAccess(), ObjectTypeIdOf<RemotePlayer>());
        if (!made || rootCount == MaxRoots) {
            return {};
        }

        roots[rootCount] = Move(made.Value());
        const ObjectHandle player = roots[rootCount++].Handle();
        PlayerJoinInfo info;
        info.accountId = account;
        info.displayName = name;
        info.options = "?team=red";
        info.address = "127.0.0.1:7777";
        info.admin = true;
        auto set = With([&](GameInstance& instance) noexcept {
            return instance.WithPlayer(
                player, [&info](Player& value) noexcept { return value.SetJoinInfo(info); });
        });
        return set ? player : ObjectHandle{};
    }

    Result<void> Login(ObjectHandle player) noexcept {
        return With(
            [player](GameInstance& instance) noexcept { return instance.LoginPlayer(player); });
    }

    Result<void> Logout(ObjectHandle player) noexcept {
        return With(
            [player](GameInstance& instance) noexcept { return instance.LogoutPlayer(player); });
    }

    // 접속한 사람이 처음 상태를 다 받았다.
    ErrorCode NotifyStarted(ObjectHandle player) noexcept {
        return With([player](GameInstance& instance) noexcept {
                   return instance.NotifyPlayerStarted(player);
               })
            .Error();
    }

    ObjectHandle ControllerOf(ObjectHandle player) noexcept {
        auto controller = With([player](GameInstance& instance) noexcept {
            return instance.WithPlayer(
                player, [](Player& value) noexcept { return value.PlayerControllerHandle(); });
        });
        return controller ? controller.Value() : ObjectHandle{};
    }

    ObjectHandle StateOf(ObjectHandle player) noexcept {
        auto state = Current()->With<PlayerController>(
            ControllerOf(player),
            [](PlayerController& value) noexcept { return value.PlayerStateHandle(); });
        return state ? state.Value() : ObjectHandle{};
    }

    int32 IdOf(ObjectHandle state) noexcept {
        auto id = Current()->With<PlayerState>(
            state, [](PlayerState& value) noexcept { return value.PlayerId(); });
        return id ? id.Value() : -1;
    }

    usize InactiveCount() noexcept {
        auto count =
            Current()->With<GameDirector>(Gameplay()->Director(), [](GameDirector& value) noexcept {
                return value.InactivePlayerStates().Size();
            });
        return count ? count.Value() : 0;
    }

    usize ActiveCount() noexcept {
        auto count = Current()->With<GameState>(
            Gameplay()->GameStateHandle(),
            [](GameState& value) noexcept { return value.PlayerStates().Size(); });
        return count ? count.Value() : 0;
    }

    static constexpr uint32 MaxRoots = 24;

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    RootRef<RemotePlayer> roots[MaxRoots];
    uint32 rootCount = 0;
};

} // namespace

// 44.5절: 접속한 사람도 LocalPlayer와 같은 Login 순서를 지난다. PlayerController는 이 프로세스가
// 조종하지 않는 것이고, PlayerState가 이름과 계정을 갖는다. 나가면 Pawn까지 없어진다.
TEST(PlayerSession_RemoteLoginLinksThePlayerAndLogoutRemovesThePawn) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle player = fixture.Join("acct-1", "Mina");
    REQUIRE(!player.IsNull());
    CHECK(fixture.ControllerOf(player).IsNull());
    CHECK(fixture
              .With([player](GameInstance& game) noexcept {
                  return game.WithPlayer(player, [](Player& value) noexcept {
                      const PlayerJoinInfo info = value.JoinInfo();
                      return !value.IsLocal() && info.accountId == StringView("acct-1") &&
                             info.options == StringView("?team=red") &&
                             info.address == StringView("127.0.0.1:7777") && info.admin &&
                             !info.developer;
                  });
              })
              .Value());

    eventCount = 0;
    REQUIRE(fixture.Login(player));
    const char* const loggedIn[] = {"init", "postlogin:named"};
    CHECK(TookEvents(loggedIn));
    CHECK(fixture.Login(player).Error() == ErrorCode::AlreadyExists);

    World& world = *fixture.Current();
    const ObjectHandle controller = fixture.ControllerOf(player);
    ObjectHandle pawn;
    auto linked = world.With<PlayerController>(controller, [&](PlayerController& value) noexcept {
        pawn = value.PawnHandle();
        return value.PlayerHandle() == player && !value.IsLocalController() &&
               !value.IsLocalPlayerController();
    });
    CHECK(linked && linked.Value());
    CHECK(!pawn.IsNull() && world.HasActor(pawn));
    auto state = world.With<PlayerState>(fixture.StateOf(player), [](PlayerState& value) noexcept {
        return value.PlayerName() == StringView("Mina") &&
               value.AccountId() == StringView("acct-1") && !value.IsInactive();
    });
    CHECK(state && state.Value());
    CHECK(fixture.ActiveCount() == 1);

    // 연결이 먼저 끊기고, 파괴는 프레임 끝에 정리된다.
    REQUIRE(fixture.Logout(player));
    CHECK(fixture.ControllerOf(player).IsNull());
    REQUIRE(fixture.engine->RunFrame());
    const char* const loggedOut[] = {"logout", "keep?"};
    CHECK(TookEvents(loggedOut));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(!world.HasActor(controller) && !world.HasActor(pawn));
    CHECK(fixture.ActiveCount() == 0 && fixture.InactiveCount() == 1);
    // 이미 나갔으면 아무 일도 없다.
    CHECK(fixture.Logout(player).IsOk());
    CHECK(fixture.Logout(ObjectHandle{}).Error() == ErrorCode::StaleHandle);
}

// PlayerState가 받지 못할 긴 이름과 계정은 접속 값부터 거절하고, 있던 값은 그대로다.
TEST(PlayerSession_JoinInfoHasLimits) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    char text[PlayerState::MaxAccountIdBytes + 1];
    for (char& letter : text) {
        letter = 'n';
    }

    const auto fits = [&](usize account, usize name) noexcept {
        return !fixture.Join(StringView(text, account), StringView(text, name)).IsNull();
    };
    CHECK(fits(PlayerState::MaxAccountIdBytes, PlayerState::MaxNameBytes));
    CHECK(!fits(PlayerState::MaxAccountIdBytes + 1, 1));
    CHECK(!fits(1, PlayerState::MaxNameBytes + 1));

    const ObjectHandle player = fixture.Join("acct-1", "Mina");
    REQUIRE(!player.IsNull());
    auto kept = fixture.With([&](GameInstance& game) noexcept {
        return game.WithPlayer(player, [&](Player& value) noexcept {
            PlayerJoinInfo info;
            info.accountId = "acct-2";
            info.displayName = StringView(text, PlayerState::MaxNameBytes + 1);
            CHECK(value.SetJoinInfo(info).Error() == ErrorCode::InvalidArgument);
            return value.JoinInfo().accountId == StringView("acct-1") &&
                   value.JoinInfo().displayName == StringView("Mina");
        });
    });
    CHECK((kept && kept.Value()));
}

// 로그인할 수 없는 때(World 없음·Director 없음)와 실패한 로그인의 되돌리기다.
TEST(PlayerSession_LoginRefusalsLeaveNothingBehind) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle player = fixture.Join("acct-1", "Mina");
    CHECK(fixture.Login(ObjectHandle{}).Error() == ErrorCode::StaleHandle);

    SessionDirector::failInit = true;
    eventCount = 0;
    CHECK(fixture.Login(player).Error() == ErrorCode::DependencyFailed);
    SessionDirector::failInit = false;
    CHECK(fixture.ControllerOf(player).IsNull());
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.engine->RunFrame());
    // PostLogin까지 가지 않았으므로 Logout도 없다.
    const char* const refused[] = {"init"};
    CHECK(TookEvents(refused));
    CHECK(fixture.Gameplay()->Controllers().Size() == 0);
    CHECK(fixture.ActiveCount() == 0 && fixture.InactiveCount() == 0);

    // 편집 World에는 Director가 없다.
    MapDesc editor;
    editor.name = "Editing";
    editor.kind = WorldKind::Editor;
    REQUIRE(fixture.With([&](GameInstance& game) noexcept { return game.OpenWorld(editor); }));
    CHECK(fixture.Login(player).Error() == ErrorCode::NotReady);
    REQUIRE(fixture.engine->DestroyWorld(fixture.Current(), EndPlayReason::Quit));
    CHECK(fixture.Current() == nullptr);
    CHECK(fixture.Login(player).Error() == ErrorCode::NotReady);
}

// 비활성 PlayerState(44.12절): 같은 계정이 돌아오면 같은 객체와 번호를 잇는다. 다른 계정과 계정
// 없는 접속은 새것이다. hook이 거절하면 남기지 않는다.
TEST(PlayerSession_ReturningAccountResumesItsPlayerState) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Join("acct-1", "Mina");
    REQUIRE(fixture.Login(first));
    const ObjectHandle kept = fixture.StateOf(first);
    const int32 id = fixture.IdOf(kept);
    REQUIRE(fixture.Logout(first));
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.InactiveCount() == 1);
    World& world = *fixture.Current();
    auto inactive = world.With<PlayerState>(kept, [](PlayerState& value) noexcept {
        return value.IsInactive() && value.Owner().IsNull() && value.PawnHandle().IsNull() &&
               value.InitialLifeSpan() == GameDirector::InactivePlayerStateLifeSpan;
    });
    CHECK(inactive && inactive.Value());

    // 다른 계정은 잇지 않는다.
    const ObjectHandle other = fixture.Join("acct-2", "Joon");
    REQUIRE(fixture.Login(other));
    CHECK(fixture.StateOf(other) != kept && fixture.InactiveCount() == 1);

    // 실패한 로그인은 PlayerState를 목록으로 돌려놓는다.
    const ObjectHandle returned = fixture.Join("acct-1", "Mina2");
    SessionDirector::failInit = true;
    CHECK(!fixture.Login(returned));
    SessionDirector::failInit = false;
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.InactiveCount() == 1);
    CHECK(world.HasActor(kept));

    REQUIRE(fixture.Login(returned));
    CHECK(fixture.StateOf(returned) == kept && fixture.IdOf(kept) == id);
    CHECK(fixture.InactiveCount() == 0 && fixture.ActiveCount() == 2);
    const ObjectHandle controller = fixture.ControllerOf(returned);
    auto resumed = world.With<PlayerState>(kept, [controller](PlayerState& value) noexcept {
        return !value.IsInactive() && value.Owner() == controller &&
               value.PlayerName() == StringView("Mina2") && value.InitialLifeSpan() == 0.0 &&
               !value.PawnHandle().IsNull();
    });
    CHECK(resumed && resumed.Value());

    // 거절하면 PlayerState도 함께 없어진다.
    SessionDirector::keep = false;
    REQUIRE(fixture.Logout(returned));
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.engine->RunFrame());
    CHECK(fixture.InactiveCount() == 0 && !world.HasActor(kept));
    SessionDirector::keep = true;

    // 계정이 없으면 묻지도 않는다.
    const ObjectHandle guest = fixture.Join("", "Guest");
    REQUIRE(fixture.Login(guest));
    eventCount = 0;
    REQUIRE(fixture.Logout(guest));
    REQUIRE(fixture.engine->RunFrame());
    const char* const guestOut[] = {"logout"};
    CHECK(TookEvents(guestOut));
    CHECK(fixture.InactiveCount() == 0);
}

// 나간 프레임에 다시 들어와도(옛 PlayerController의 정리는 프레임 끝이다) 같은 PlayerState를
// 잇는다. 게임이 PlayerController를 직접 파괴한 프레임의 재로그인도 같다.
TEST(PlayerSession_RejoinBeforeCleanupResumesThePlayerState) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.Current();
    const ObjectHandle player = fixture.Join("acct-1", "Mina");
    REQUIRE(fixture.Login(player));
    const ObjectHandle state = fixture.StateOf(player);
    eventCount = 0;
    REQUIRE(fixture.Logout(player));
    const char* const left[] = {"logout", "keep?"};
    CHECK(TookEvents(left));
    CHECK(fixture.InactiveCount() == 1);
    REQUIRE(fixture.Login(player));
    CHECK(fixture.StateOf(player) == state && fixture.InactiveCount() == 0);

    const ObjectHandle second = fixture.ControllerOf(player);
    REQUIRE(world.DestroyActor(second));
    REQUIRE(fixture.Login(player));
    CHECK(fixture.ControllerOf(player) != second && fixture.StateOf(player) == state);
    eventCount = 0;
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.engine->RunFrame());
    // Logout은 이미 불렀다.
    CHECK(eventCount == 0);
    CHECK(fixture.InactiveCount() == 0 && fixture.ActiveCount() == 1);
    CHECK(world.HasActor(state) && !world.HasActor(second));
    CHECK(fixture.Gameplay()->Controllers().Size() == 1);
}

namespace {

ObjectHandle hookPlayer;
ObjectHandle hookOther;

void LogoutInHook(World&, ObjectHandle) noexcept {
    auto left = activeClient->WithInstance(
        [](GameInstance& game) noexcept { return game.LogoutPlayer(hookPlayer); });
    CHECK(left.IsOk());
}

void LoginAgainInHook(World&, ObjectHandle) noexcept {
    SessionDirector::onInit = nullptr;
    auto again = activeClient->WithInstance(
        [](GameInstance& game) noexcept { return game.LoginPlayer(hookPlayer); });
    CHECK(again.Error() == ErrorCode::Busy);
    // 다른 사람은 로그인시킬 수 있고, 바깥 로그인의 PlayerState를 가져가지 않는다.
    auto other = activeClient->WithInstance(
        [](GameInstance& game) noexcept { return game.LoginPlayer(hookOther); });
    CHECK(other.IsOk());
}

void OpenInHook(World&, ObjectHandle) noexcept {
    auto opened = activeClient->WithInstance([](GameInstance& game) noexcept {
        MapDesc map;
        map.name = "FromLogin";
        return game.OpenWorld(map);
    });
    CHECK(opened.IsOk());
}

void CheckRemoteInHook(World& world, ObjectHandle controller) noexcept {
    auto local = world.With<PlayerController>(
        controller, [](PlayerController& value) noexcept { return value.IsLocalController(); });
    CHECK(local && !local.Value());
}

} // namespace

// 로그인 hook 안의 퇴장·중첩 로그인·월드 전환이다(44.12절).
TEST(PlayerSession_HooksCanLeaveNestAndTravel) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World* const world = fixture.Current();
    const ObjectHandle player = fixture.Join("acct-1", "Mina");
    hookPlayer = player;
    hookOther = fixture.Join("acct-2", "Joon");

    // 접속한 사람의 것은 처음부터 로컬이 아니다.
    SessionDirector::onInit = &CheckRemoteInHook;
    REQUIRE(fixture.Login(player));
    REQUIRE(fixture.Logout(player));
    REQUIRE(fixture.engine->RunFrame());

    // InitNewPlayer와 PostLogin 안에서 내보내면 로그인이 끝날 때 나간다. PlayerState는 간직된다.
    for (uint32 step = 0; step < 2; ++step) {
        SessionDirector::onInit = step == 0 ? &LogoutInHook : nullptr;
        SessionDirector::onPostLogin = step == 1 ? &LogoutInHook : nullptr;
        CHECK(fixture.Login(player).Error() == ErrorCode::Cancelled);
        CHECK(fixture.ControllerOf(player).IsNull());
        REQUIRE(fixture.engine->RunFrame());
        REQUIRE(fixture.engine->RunFrame());
        CHECK(fixture.Gameplay()->Controllers().Size() == 0);
        CHECK(fixture.ActiveCount() == 0 && fixture.InactiveCount() == 1);
    }

    SessionDirector::onPostLogin = nullptr;
    SessionDirector::onInit = &LoginAgainInHook;
    REQUIRE(fixture.Login(player));
    CHECK(fixture.Gameplay()->Controllers().Size() == 2);
    CHECK(fixture.InactiveCount() == 0 && fixture.ActiveCount() == 2);
    CHECK(fixture.StateOf(player) != fixture.StateOf(hookOther));
    REQUIRE(fixture.Logout(player));
    REQUIRE(fixture.engine->RunFrame());

    // 월드 전환은 로그인이 끝난 뒤로 미룬다.
    SessionDirector::onPostLogin = &OpenInHook;
    REQUIRE(fixture.Login(player));
    CHECK(fixture.Current() == world);
    CHECK(fixture.With([](GameInstance& game) noexcept { return game.HasPendingOpen(); }).Value());
    SessionDirector::onPostLogin = nullptr;
    REQUIRE(fixture.engine->RunFrame());
    CHECK(fixture.Current()->Name() == StringView("FromLogin"));
    CHECK(fixture.ControllerOf(player).IsNull() && fixture.ControllerOf(hookOther).IsNull());
}

namespace {

struct StageLogin {
    Fixture* fixture = nullptr;
    ObjectHandle player;
    bool login = true;
    bool pending = true;
};

Result<void> LoginInStage(World&, const TickContext&, void* user) noexcept {
    StageLogin& stage = *static_cast<StageLogin*>(user);
    if (!stage.pending) {
        return Result<void>::Success();
    }

    stage.pending = false;
    return stage.login ? stage.fixture->Login(stage.player) : stage.fixture->Logout(stage.player);
}

struct Replaced {
    ObjectHandle from;
    ObjectHandle to;
};

ObjectHandle RemapOne(void* user, ObjectHandle old) noexcept {
    const Replaced& pair = *static_cast<const Replaced*>(user);
    return old == pair.from ? pair.to : old;
}

// hot reload처럼 actor를 같은 타입의 새 Actor로 바꾼다.
ObjectHandle Regenerate(Fixture& fixture, ObjectHandle actor) noexcept {
    World& world = *fixture.Current();
    ActorRegenerationRecord record(fixture.allocator);
    const ObjectHandle batch[] = {actor};
    if (!world.CaptureActorRegeneration(actor, record) || !world.EndActorsForRegeneration(batch)) {
        return {};
    }

    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    if (!fresh) {
        return {};
    }

    Replaced pair{actor, fresh.Value()};
    if (!world.RestoreActorRegeneration(fresh.Value(), record, &RemapOne, &pair) ||
        !world.RemapRegeneratedHandles(&RemapOne, &pair) || !world.FinishSpawning(fresh.Value())) {
        return {};
    }

    world.ReleaseRegenerationSlot(actor);
    return fresh.Value();
}

} // namespace

// NetReceive 단계(World Tick 안)에서 로그인하고 내보낸다. NetGame이 부르는 자리다.
TEST(PlayerSession_LoginAndLogoutInsideNetReceive) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.Current();
    StageLogin stage;
    stage.fixture = &fixture;
    stage.player = fixture.Join("acct-1", "Mina");
    eventCount = 0;
    REQUIRE(world.SetEngineStage(EngineStage::NetReceive, &LoginInStage, &stage));
    REQUIRE(fixture.engine->RunFrame());
    const char* const loggedIn[] = {"init", "postlogin:named"};
    CHECK(TookEvents(loggedIn));
    const ObjectHandle controller = fixture.ControllerOf(stage.player);
    CHECK(world.HasActor(controller));
    stage.login = false;
    stage.pending = true;
    REQUIRE(fixture.engine->RunFrame());
    const char* const loggedOut[] = {"logout", "keep?"};
    CHECK(TookEvents(loggedOut));
    CHECK(!world.HasActor(controller) && fixture.InactiveCount() == 1);
    world.ClearEngineStage(EngineStage::NetReceive);
}

// hot reload(41.2절): PlayerController나 PlayerState의 클래스가 바뀌어도 접속은 이어진다. Logout은
// 없고 PlayerState의 번호·계정·이름이 남는다. 간직하던 PlayerState도 목록에 남는다.
TEST(PlayerSession_RegenerationKeepsPlayersConnected) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.Current();
    const ObjectHandle player = fixture.Join("acct-1", "Mina");
    REQUIRE(fixture.Login(player));
    const ObjectHandle state = fixture.StateOf(player);
    const int32 id = fixture.IdOf(state);
    CHECK(world.With<PlayerState>(
        state, [](PlayerState& value) noexcept { value.SetIsOnlySpectator(true); }));
    REQUIRE(world.With<PlayerController>(
        fixture.ControllerOf(player), [](PlayerController& value) noexcept {
            CHECK(value.SetStreamingOrigin(Vec3d(10.0, 20.0, 30.0)));
        }));
    eventCount = 0;

    const ObjectHandle controller = Regenerate(fixture, fixture.ControllerOf(player));
    REQUIRE(!controller.IsNull());
    // 새것도 같은 둘레의 셀을 읽는다.
    REQUIRE(world.With<PlayerController>(controller, [](PlayerController& value) noexcept {
        CHECK((value.HasStreamingOrigin() && value.StreamingOrigin() == Vec3d(10.0, 20.0, 30.0)));
    }));
    CHECK(eventCount == 0);
    CHECK(fixture.ControllerOf(player) == controller && fixture.StateOf(player) == state);
    auto linked = world.With<PlayerController>(controller, [&](PlayerController& value) noexcept {
        return value.PlayerHandle() == player && !value.IsLocalController();
    });
    CHECK(linked && linked.Value());
    REQUIRE(fixture.engine->RunFrame());
    CHECK(world.HasActor(state) && fixture.ActiveCount() == 1 && fixture.InactiveCount() == 0);

    const ObjectHandle fresh = Regenerate(fixture, state);
    REQUIRE(!fresh.IsNull());
    CHECK(fixture.StateOf(player) == fresh && fixture.IdOf(fresh) == id);
    const auto keepsIdentity = [&world](ObjectHandle handle) noexcept {
        auto same = world.With<PlayerState>(handle, [](PlayerState& value) noexcept {
            return value.AccountId() == StringView("acct-1") &&
                   value.PlayerName() == StringView("Mina") && value.IsOnlySpectator();
        });
        return same && same.Value();
    };
    CHECK(keepsIdentity(fresh));
    CHECK(fixture.ActiveCount() == 1);

    REQUIRE(fixture.Logout(player));
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.InactiveCount() == 1);
    const ObjectHandle kept = Regenerate(fixture, fresh);
    REQUIRE(!kept.IsNull());
    CHECK(keepsIdentity(kept) && fixture.IdOf(kept) == id);
    CHECK(fixture.InactiveCount() == 1 && fixture.ActiveCount() == 0);
    REQUIRE(fixture.Login(player));
    CHECK(fixture.StateOf(player) == kept);
}

// 맵 options의 SpectatorOnly는 그 프로세스의 로컬 플레이어에만 듣는다. 접속한 사람은 여느
// 플레이어다.
TEST(PlayerSession_SpectatorOnlyMapLeavesRemotePlayersAlone) {
    Fixture fixture;
    fixture.game.defaultMap.options = "?SpectatorOnly=1";
    REQUIRE(fixture.Start());
    const ObjectHandle player = fixture.Join("acct-1", "Mina");
    REQUIRE(fixture.Login(player));
    auto pawn = fixture.Current()->With<PlayerController>(
        fixture.ControllerOf(player),
        [](PlayerController& value) noexcept { return value.PawnHandle(); });
    CHECK(pawn && !pawn.Value().IsNull());
}

// World를 직접 파괴해도 접속한 사람이 낡은 PlayerController를 가리키지 않는다.
TEST(PlayerSession_DestroyedWorldForgetsItsPlayers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle player = fixture.Join("acct-1", "Mina");
    REQUIRE(fixture.Login(player));
    REQUIRE(fixture.engine->DestroyWorld(fixture.Current(), EndPlayReason::Quit));
    CHECK(fixture.Current() == nullptr && fixture.ControllerOf(player).IsNull());
}

// 상한 16개를 넘으면 가장 먼저 나간 것부터, LifeSpan 300초가 지나면 저절로 없어진다.
TEST(PlayerSession_InactiveStatesAreCappedAndExpire) {
    Fixture fixture;
    // World가 한 프레임을 0.4초로 자르므로 배율 50을 곱해 프레임 하나가 게임 시간 20초다.
    fixture.game.timeStep = {1.0, 1.0, 32};
    fixture.config.fixedFrameDeltaSeconds = 1.0;
    REQUIRE(fixture.Start());
    World& world = *fixture.Current();
    REQUIRE(world.Clock().SetTimeScale(50.0));
    ObjectHandle states[18];
    for (uint32 index = 0; index < 18; ++index) {
        const char account[] = {'a', static_cast<char>('a' + index), '\0'};
        const ObjectHandle player = fixture.Join(account, "Player");
        REQUIRE(!player.IsNull());
        REQUIRE(fixture.Login(player));
        states[index] = fixture.StateOf(player);
        REQUIRE(fixture.Logout(player));
    }

    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.engine->RunFrame());
    CHECK(fixture.InactiveCount() == GameDirector::MaxInactivePlayerStates);
    CHECK(!world.HasActor(states[0]) && !world.HasActor(states[1]));
    CHECK(world.HasActor(states[2]) && world.HasActor(states[17]));

    const double before = world.Clock().GameTimeSeconds();
    for (uint32 frame = 0; frame < 10; ++frame) {
        REQUIRE(fixture.engine->RunFrame());
    }

    const double passed = world.Clock().GameTimeSeconds() - before;
    CHECK(passed > 199.0 && passed < 201.0);
    CHECK(fixture.InactiveCount() == GameDirector::MaxInactivePlayerStates);
    for (uint32 frame = 0; frame < 8; ++frame) {
        REQUIRE(fixture.engine->RunFrame());
    }

    CHECK(fixture.InactiveCount() == 0 && !world.HasActor(states[17]));
}

// 21.3절: World를 바꾸면 접속한 사람의 PlayerController도 Director가 살아 있을 때 Logout을 받고,
// Player는 새 World에 다시 로그인할 수 있다. 끝나는 World는 PlayerState를 간직하지 않는다.
TEST(PlayerSession_WorldChangeLogsOutRemotePlayers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Join("acct-1", "Mina");
    const ObjectHandle second = fixture.Join("acct-2", "Joon");
    REQUIRE(fixture.Login(first));
    REQUIRE(fixture.Login(second));
    eventCount = 0;
    REQUIRE(fixture.Open("Next"));
    const char* const changed[] = {"logout", "logout"};
    CHECK(TookEvents(changed));
    CHECK(fixture.ControllerOf(first).IsNull() && fixture.ControllerOf(second).IsNull());
    REQUIRE(fixture.Login(first));
    CHECK(fixture.InactiveCount() == 0 && fixture.ActiveCount() == 1);
}

// 44.4절: hook은 초기화 순서로 열고 역순으로 닫으며, 연 World마다 닫기가 정확히 한 번이다.
TEST(PlayerSession_WorldHooksPairForEveryWorld) {
    Fixture fixture;
    fixture.game.subsystems = hookSubsystems;
    REQUIRE(fixture.Start());
    const char* const opened[] = {"a.open", "b.open"};
    CHECK(TookEvents(opened));

    REQUIRE(fixture.Open("Next"));
    const char* const changed[] = {"b.end", "a.end", "b.close", "a.close", "a.open", "b.open"};
    CHECK(TookEvents(changed));

    // 게임 World가 아니면 부르지 않는다.
    MapDesc preview;
    preview.name = "Preview";
    preview.kind = WorldKind::Preview;
    REQUIRE(fixture.With([&](GameInstance& game) noexcept { return game.OpenWorld(preview); }));
    const char* const ended[] = {"b.end", "a.end", "b.close", "a.close"};
    CHECK(TookEvents(ended));

    // 뒤 Subsystem이 거절하면 앞의 것만 닫고 World는 없다.
    HookB::failOpen = true;
    CHECK(fixture.Open("Refused").Error() == ErrorCode::NotReady);
    const char* const refused[] = {"a.open", "b.open", "a.close"};
    CHECK(TookEvents(refused));
    CHECK(fixture.Current() == nullptr);
    HookB::failOpen = false;

    // 맵을 채우지 못해도 닫는다.
    MapDesc broken;
    broken.name = "Broken";
    broken.populate = &PopulateStart;
    broken.populateContext = &fixture;
    CHECK(
        fixture.With([&](GameInstance& game) noexcept { return game.OpenWorld(broken); }).Error() ==
        ErrorCode::DependencyFailed);
    const char* const failed[] = {"a.open", "b.open", "b.close", "a.close"};
    CHECK(TookEvents(failed));

    // 누가 World를 직접 파괴해도 한 번 닫는다. 끝내기 전 알림은 없다.
    const char* const closed[] = {"b.close", "a.close"};
    REQUIRE(fixture.Open("Destroyed"));
    eventCount = 0;
    REQUIRE(fixture.engine->DestroyWorld(fixture.Current(), EndPlayReason::Quit));
    CHECK(TookEvents(closed));

    // 엔진 종료.
    REQUIRE(fixture.Open("Last"));
    eventCount = 0;
    REQUIRE(fixture.engine->Shutdown());
    CHECK(TookEvents(ended));
}

// 44.4절: 끝내기 전 알림 때 접속한 사람이 살아 있고, 그 안의 LogoutPlayer는 World를 바꿀 때도
// 엔진을 끝낼 때도 PlayerController까지 내보낸다.
TEST(PlayerSession_EndingHookSeesLivePlayersAndCanLogThemOut) {
    Fixture fixture;
    fixture.game.subsystems = hookSubsystems;
    REQUIRE(fixture.Start());
    endingPlayer = fixture.Join("acct-1", "Mina");
    HookB::onEnding = &LogoutWhileEnding;
    REQUIRE(fixture.Login(endingPlayer));
    REQUIRE(fixture.engine->RunFrame());
    eventCount = 0;
    REQUIRE(fixture.Open("Next"));
    const char* const changed[] = {"b.end",   "logout",  "keep?",  "a.end",
                                   "b.close", "a.close", "a.open", "b.open"};
    CHECK(TookEvents(changed));

    REQUIRE(fixture.Login(endingPlayer));
    REQUIRE(fixture.engine->RunFrame());
    eventCount = 0;
    fixture.ReleasePlayers();
    REQUIRE(fixture.engine->Shutdown());
    const char* const ended[] = {"b.end", "logout", "keep?", "a.end", "b.close", "a.close"};
    CHECK(TookEvents(ended));
}

// 호스트의 끝내기 전 알림(EngineLoopHooks::OnWorldEnding)은 게임 쪽 알림과 Logout보다
// 먼저다(16.11절): 맵을 옮길 때와 엔진을 끝낼 때 모두 플레이어의 Actor가 살아 있고 World마다 한
// 번이다.
TEST(PlayerSession_HostHearsTheEndingBeforePlayersLeave) {
    struct HostHooks final : EngineLoopHooks {
        void OnWorldEnding(Engine& engine, World& world) noexcept override {
            Record("host");
            CHECK(world.State() == WorldState::Playing);
            CHECK(engine.IsWorldEnding(world));
            auto state = world.GetActorState(controller);
            CHECK(state && state.Value() == ActorState::Playing);
        }

        ObjectHandle controller;
    };

    HostHooks hooks;
    Fixture fixture;
    fixture.game.subsystems = hookSubsystems;
    fixture.config.hooks = &hooks;
    REQUIRE(fixture.Start());
    const ObjectHandle player = fixture.Join("acct-1", "Mina");
    const auto enter = [&]() noexcept {
        CHECK(fixture.Login(player));
        CHECK(fixture.engine->RunFrame());
        CHECK(fixture.With([&](GameInstance& game) noexcept {
            return game.WithPlayer(player, [&](Player& value) noexcept {
                hooks.controller = value.PlayerControllerHandle();
            });
        }));
        CHECK(!hooks.controller.IsNull());
        CHECK(!fixture.engine->IsWorldEnding(*fixture.Current()));
        eventCount = 0;
    };
    enter();
    REQUIRE(fixture.Open("Next"));
    REQUIRE(eventCount > 2);
    CHECK(strcmp(events[0], "host") == 0 && strcmp(events[1], "b.end") == 0);
    usize heard = 0;
    for (usize index = 0; index < eventCount; ++index) {
        heard += strcmp(events[index], "host") == 0 ? 1 : 0;
    }

    CHECK(heard == 1);

    enter();
    fixture.ReleasePlayers();
    REQUIRE(fixture.engine->Shutdown());
    CHECK(strcmp(events[0], "host") == 0 && strcmp(events[1], "b.end") == 0);
    heard = 0;
    for (usize index = 0; index < eventCount; ++index) {
        heard += strcmp(events[index], "host") == 0 ? 1 : 0;
    }

    CHECK(heard == 1);
}

// 끝내기 전 알림 안에서 World를 파괴해도 닫기는 한 번이고, 남은 Subsystem은 없어진 World를 받지
// 않는다.
TEST(PlayerSession_EndingHookCanDestroyTheWorld) {
    Fixture fixture;
    fixture.game.subsystems = hookSubsystems;
    REQUIRE(fixture.Start());
    endingEngine = fixture.engine.Get();
    HookB::onEnding = &DestroyWhileEnding;
    eventCount = 0;
    REQUIRE(fixture.Open("Next"));
    const char* const changed[] = {"b.end", "b.close", "a.close", "a.open", "b.open"};
    CHECK(TookEvents(changed));
    REQUIRE(fixture.Current() != nullptr);
    CHECK(fixture.Current()->Name() == StringView("Next"));

    // 시작한 뒤 실패해 버릴 때도 같다.
    SessionDirector::failStart = true;
    CHECK(fixture.Open("Broken").Error() == ErrorCode::DependencyFailed);
    const char* const broken[] = {"b.end",  "b.close", "a.close", "a.open",
                                  "b.open", "b.end",   "b.close", "a.close"};
    CHECK(TookEvents(broken));
    CHECK(fixture.Current() == nullptr);
    SessionDirector::failStart = false;

    REQUIRE(fixture.Open("Last"));
    eventCount = 0;
    REQUIRE(fixture.engine->Shutdown());
    const char* const ended[] = {"b.end", "b.close", "a.close"};
    CHECK(TookEvents(ended));
}

// StartPlay가 World를 시작한 뒤 실패하면 보통 닫기와 같은 순서로 끝낸다: 끝내기 전 알림 → Logout →
// 닫기.
TEST(PlayerSession_FailedStartAfterPlayingClosesInOrder) {
    Fixture fixture;
    fixture.game.netMode = NetMode::Standalone;
    fixture.game.subsystems = hookSubsystems;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.engine->DestroyWorld(fixture.Current(), EndPlayReason::Quit));
    SessionDirector::failStart = true;
    eventCount = 0;
    CHECK(fixture.Open("Broken").Error() == ErrorCode::DependencyFailed);
    const char* const failed[] = {"a.open", "b.open", "init",   "a.joined", "b.joined", "postlogin",
                                  "b.end",  "a.end",  "logout", "b.close",  "a.close"};
    CHECK(TookEvents(failed));
    CHECK(fixture.Current() == nullptr);
    SessionDirector::failStart = false;
    REQUIRE(fixture.Open("Next"));
    CHECK(fixture.Current()->State() == WorldState::Playing);
}

// 44.9절: WorldSubsystem은 초기화할 때부터 맞는 권한과 스트리밍 방식을 본다.
TEST(PlayerSession_WorldSubsystemsInitializeWithTheMode) {
    const struct {
        NetMode mode;
        bool authority;
        WorldStreamingMode streaming;
    } cases[] = {
        {NetMode::Client, false, WorldStreamingMode::BySources},
        {NetMode::DedicatedServer, true, WorldStreamingMode::AllCellsWithoutClientOnly},
        {NetMode::Standalone, true, WorldStreamingMode::BySources},
    };
    for (const auto& entry : cases) {
        ModeProbeSubsystem::authority = !entry.authority;
        Fixture fixture;
        fixture.game.netMode = entry.mode;
        fixture.game.worldSubsystems = modeProbe;
        REQUIRE(fixture.Start());
        CHECK(ModeProbeSubsystem::authority == entry.authority);
        CHECK(ModeProbeSubsystem::streaming == entry.streaming);
        CHECK(fixture.Current()->HasAuthority() == entry.authority);
    }
}

// OnPlayerJoined는 Player를 이은 뒤 PostLogin 앞에 초기화 순서로 부르고, 거절당한 로그인에는
// 부르지 않는다. hook이 PlayerController를 없애도 견딘다.
TEST(PlayerSession_JoinHookRunsBeforePostLogin) {
    Fixture fixture;
    fixture.game.subsystems = hookSubsystems;
    REQUIRE(fixture.Start());
    const ObjectHandle player = fixture.Join("acct-1", "Mina");
    REQUIRE(!player.IsNull());
    eventCount = 0;
    REQUIRE(fixture.Login(player));
    const char* const joined[] = {"init", "a.joined", "b.joined", "postlogin:named"};
    CHECK(TookEvents(joined));

    const ObjectHandle refused = fixture.Join("acct-2", "Joon");
    REQUIRE(!refused.IsNull());
    SessionDirector::failInit = true;
    CHECK(!fixture.Login(refused));
    const char* const failed[] = {"init"};
    CHECK(TookEvents(failed));
    SessionDirector::failInit = false;

    // 앞의 hook이 내보낸 플레이어는 뒤의 Subsystem에 오지 않는다.
    const ObjectHandle leaving = fixture.Join("acct-3", "Sora");
    REQUIRE(!leaving.IsNull());
    eventCount = 0;
    HookA::leaveOnJoin = true;
    SessionDirector::destroyedDirectly = true;
    (void)fixture.Login(leaving);
    CHECK(eventCount >= 2 && strcmp(events[1], "a.joined") == 0);
    for (uint32 index = 0; index < eventCount; ++index) {
        CHECK(strcmp(events[index], "b.joined") != 0);
    }

    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.engine->RunFrame());
    CHECK(fixture.ActiveCount() == 1);
}

// OnInstanceTick은 World가 없어도 돌고, 그 안의 OpenWorld는 미루지 않는다.
TEST(PlayerSession_InstanceTickRunsWithoutAWorldAndOpensAtOnce) {
    Fixture fixture;
    fixture.game.subsystems = hookSubsystems;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.engine->DestroyWorld(fixture.Current(), EndPlayReason::Quit));
    CHECK(fixture.Current() == nullptr);
    const uint32 before = HookA::ticks;
    REQUIRE(fixture.engine->RunFrame());
    CHECK(HookA::ticks == before + 1 && HookB::ticks != 0);
    HookA::openOnTick = true;
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.Current() != nullptr);
    CHECK(fixture.Current()->Name() == StringView("FromTick"));
}

// ERD193·ERD194: 모드는 다음 OpenWorld부터 듣고, 월드 이름은 설정이 맵으로 바꾼다.
TEST(PlayerSession_NetModeSwitchAndMapNames) {
    {
        Fixture server;
        REQUIRE(server.Start());
        CHECK(
            server
                .With([](GameInstance& game) noexcept { return game.SetNetMode(NetMode::Client); })
                .Error() == ErrorCode::InvalidArgument);
    }

    Fixture fixture;
    fixture.game.netMode = NetMode::Standalone;
    REQUIRE(fixture.Start());
    auto checked = fixture.With([](GameInstance& game) noexcept {
        CHECK(game.SetNetMode(NetMode::DedicatedServer).Error() == ErrorCode::InvalidArgument);
        CHECK(game.SetNetMode(NetMode::Client).IsOk());
        auto known = game.FindMap("Arena");
        CHECK(known && known.Value().name == StringView("Arena"));
        CHECK(game.FindMap("../secret").Error() == ErrorCode::NotFound);
        CHECK(game.FindMap("").Error() == ErrorCode::NotFound);
        return game.GetNetMode() == NetMode::Client;
    });
    CHECK(checked && checked.Value());
    // 도는 World의 권한은 그대로다.
    CHECK(fixture.Gameplay()->HasAuthority());
    REQUIRE(fixture.Open("Arena"));
    CHECK(!fixture.Gameplay()->HasAuthority());
    // 클라이언트가 스스로 만든 Actor는 이쪽이 맡는다(복제 클래스가 섞이지 않았다 — 44.9절).
    auto visitor = fixture.Current()->SpawnActor<Actor>();
    REQUIRE(visitor);
    auto authority = fixture.Current()->With<Actor>(
        visitor.Value(), [](const Actor& actor) noexcept { return actor.HasAuthority(); });
    CHECK(authority && authority.Value());
    CHECK(
        fixture
            .With([](GameInstance& game) noexcept { return game.SetNetMode(NetMode::Standalone); })
            .IsOk());
    REQUIRE(fixture.Open("Arena"));
    CHECK(fixture.Gameplay()->HasAuthority() && fixture.Current()->State() == WorldState::Playing);

    // 옛 World를 닫는 hook이 정한 모드는 바로 여는 World부터 듣는다.
    {
        Fixture switching;
        switching.game.netMode = NetMode::Standalone;
        switching.game.subsystems = hookSubsystems;
        REQUIRE(switching.Start());
        HookA::switchOnClose = true;
        REQUIRE(switching.Open("Joined"));
        CHECK(!switching.Gameplay()->HasAuthority());
    }

    Fixture resolved;
    resolved.game.resolveMap = [](StringView name, void* context) noexcept -> Result<MapDesc> {
        if (name != StringView("Keep")) {
            return Result<MapDesc>::Failure(ErrorCode::NotFound);
        }

        MapDesc map;
        map.name = static_cast<const char*>(context);
        return Result<MapDesc>::Success(map);
    };
    char target[] = "KeepWorld";
    resolved.game.resolveMapContext = target;
    REQUIRE(resolved.Start());
    auto found = resolved.With([](GameInstance& game) noexcept {
        CHECK(game.FindMap("Arena").Error() == ErrorCode::NotFound);
        auto map = game.FindMap("Keep");
        return map && map.Value().name == StringView("KeepWorld");
    });
    CHECK(found && found.Value());
}

// 셀을 기다리는 자리에 불린 것을 적는다(WorldStreamingSubsystem 대신).
void RecordStreamingBlock(void*, World& world, StreamingBlockScope scope) noexcept {
    Record(scope != StreamingBlockScope::AllCells     ? "streaming:slow"
           : world.State() == WorldState::Initialized ? "streaming"
                                                      : "streaming:late");
}

// 44.6절: 클라이언트 World는 서버의 시작을 받은 다음 프레임에 셀을 기다리고 한 번 시작한다. 시작
// 전에도 World를 바꾸거나 엔진을 끝낼 수 있다.
TEST(PlayerSession_ClientWorldWaitsForTheServerToBeginPlay) {
    Fixture fixture;
    fixture.game.netMode = NetMode::Client;
    fixture.game.defaultMap.populate = &PopulateStart;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Current()->SetStreamingBlocker(&RecordStreamingBlock, nullptr));
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(fixture.engine->RunFrame());
    }

    CHECK(eventCount == 0);
    CHECK(fixture.Current()->State() == WorldState::Initialized);
    CHECK(fixture.Gameplay()->ReplicatedBeginPlay() == ReplicatedBeginPlayState::None);

    // 시작 hook 안의 OpenWorld는 시작 중인 World를 지우지 않고 Busy다.
    StartActor::reopen = true;
    fixture.Gameplay()->RequestReplicatedBeginPlay();
    fixture.Gameplay()->RequestReplicatedBeginPlay();
    CHECK(fixture.Current()->State() == WorldState::Initialized);
    REQUIRE(fixture.engine->RunFrame());
    const char* const started[] = {"streaming", "start"};
    CHECK(TookEvents(started));
    CHECK(fixture.Current()->State() == WorldState::Playing);
    CHECK(fixture.Gameplay()->ReplicatedBeginPlay() == ReplicatedBeginPlayState::Started);
    StartActor::reopen = false;
    fixture.Gameplay()->RequestReplicatedBeginPlay();
    REQUIRE(fixture.engine->RunFrame());
    CHECK(eventCount == 0);

    // 시작을 요청한 채로 World를 바꾸면 그 요청은 옛 World와 함께 없어진다.
    REQUIRE(fixture.Open("Next"));
    fixture.Gameplay()->RequestReplicatedBeginPlay();
    REQUIRE(fixture.Open("Later"));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(fixture.Current()->State() == WorldState::Initialized);
    REQUIRE(fixture.engine->Shutdown());

    // 편집 World는 시작하지 않는다.
    {
        Fixture editing;
        editing.game.netMode = NetMode::Client;
        editing.game.defaultMap.kind = WorldKind::Editor;
        REQUIRE(editing.Start());
        editing.Gameplay()->RequestReplicatedBeginPlay();
        CHECK(editing.Gameplay()->ReplicatedBeginPlay() == ReplicatedBeginPlayState::None);
    }

    // 권한 World는 요청을 무시한다.
    Fixture server;
    REQUIRE(server.Start());
    server.Gameplay()->RequestReplicatedBeginPlay();
    CHECK(server.Gameplay()->ReplicatedBeginPlay() == ReplicatedBeginPlayState::None);
}

// 접속한 사람의 시작은 NetHost가 알릴 때, 이 기기 사람의 시작은 로그인 바로 뒤에 온다.
TEST(PlayerSession_StartsAreToldToTheDirector) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle player = fixture.Join("acct-1", "Mina");
    CHECK(fixture.NotifyStarted(player) == ErrorCode::NotReady); // 로그인하지 않았다
    CHECK(fixture.NotifyStarted({}) == ErrorCode::StaleHandle);
    REQUIRE(fixture.Login(player));
    CHECK(SessionDirector::starts == 0);

    // hook이 연 World는 다음 tick에 열린다.
    SessionDirector::onStarted = [](World& world, ObjectHandle) noexcept {
        CHECK(activeClient->WithInstance([&world](GameInstance& game) noexcept {
            MapDesc map;
            map.name = "Next";
            CHECK((game.OpenWorld(map) && game.HasPendingOpen()));
            CHECK(game.CurrentWorld() == &world);
        }));
    };
    CHECK(fixture.NotifyStarted(player) == ErrorCode::None);
    CHECK(SessionDirector::starts == 1);
    CHECK(SessionDirector::startedController == fixture.ControllerOf(player));
    SessionDirector::onStarted = nullptr;
    REQUIRE(fixture.engine->RunFrame());
    CHECK(fixture.Current()->Name() == StringView("Next"));
    CHECK(fixture.NotifyStarted(player) == ErrorCode::NotReady); // World와 함께 로그아웃했다

    // hook이 그 사람을 내보내도 된다.
    REQUIRE(fixture.Login(player));
    SessionDirector::onStarted = [](World& world, ObjectHandle controller) noexcept {
        auto leaving = world.With<PlayerController>(
            controller, [](PlayerController& value) noexcept { return value.PlayerHandle(); });
        REQUIRE(leaving);
        CHECK(activeClient->WithInstance(
            [&](GameInstance& game) noexcept { return game.LogoutPlayer(leaving.Value()); }));
    };
    CHECK(fixture.NotifyStarted(player) == ErrorCode::None);
    CHECK((SessionDirector::starts == 2 && fixture.ControllerOf(player).IsNull()));
    CHECK(fixture.NotifyStarted(player) == ErrorCode::NotReady);
    CHECK(SessionDirector::starts == 2);
}

TEST(PlayerSession_LocalPlayersStartWhenTheyLogIn) {
    for (const bool leaves : {false, true}) {
        Fixture fixture;
        fixture.game.netMode = NetMode::Standalone;
        SessionDirector::onPostLogin = [](World& world, ObjectHandle) noexcept {
            CHECK(SessionDirector::starts == 0);
            CHECK(world.State() == WorldState::Initialized);
        };
        if (leaves) {
            SessionDirector::onPostLogin = [](World& world, ObjectHandle controller) noexcept {
                CHECK(world.DestroyActor(controller));
            };
        }

        REQUIRE(fixture.Start());
        CHECK(SessionDirector::starts == (leaves ? 0u : 1u));
        const ObjectHandle local =
            fixture.With([](GameInstance& game) noexcept { return game.LocalPlayerAt(0); }).Value();
        CHECK((leaves || SessionDirector::startedController == fixture.ControllerOf(local)));
        REQUIRE(fixture.engine->RunFrame());
        CHECK(SessionDirector::starts == (leaves ? 0u : 1u));
    }
}

} // namespace gameplay_player_session_tests_file
