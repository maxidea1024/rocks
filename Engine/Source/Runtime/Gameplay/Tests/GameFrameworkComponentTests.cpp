#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Components/ControllerComponent.generated.h>
#include <Gameplay/Components/ControllerComponent.h>
#include <Gameplay/Components/GameStateComponent.generated.h>
#include <Gameplay/Components/GameStateComponent.h>
#include <Gameplay/Components/PawnComponent.generated.h>
#include <Gameplay/Components/PawnComponent.h>
#include <Gameplay/Components/PlayerStateComponent.generated.h>
#include <Gameplay/Components/PlayerStateComponent.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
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
#include <World/Component.generated.h>
#include <World/World.h>
#include <stdio.h>
#include <string.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 게임 프레임워크 컴포넌트 시험이다(Docs/Design/ModularGameplay 2.4절, MG1).
namespace rocks::test::game_framework_component_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

// hook이 불린 순서다.
struct EventLog {
    static constexpr uint32 MaxEvents = 32;

    void Add(const char* text) noexcept {
        if (count < MaxEvents) {
            events[count] = text;
        }

        ++count;
    }

    // 기록을 공백으로 이은 것과 비교하고 비운다.
    bool Took(const char* expected) noexcept {
        const char* rest = expected;
        bool same = count <= MaxEvents;
        for (uint32 index = 0; same && index < count; ++index) {
            const usize length = strlen(events[index]);
            same = strncmp(rest, events[index], length) == 0;
            rest += same ? length : 0;
            // 낱말 사이의 공백이다.
            if (same && index + 1 < count) {
                same = *rest == ' ';
                rest += same ? 1 : 0;
            }
        }

        same = same && *rest == 0;
        if (!same) {
            printf("  expected '%s', events:", expected);
            for (uint32 index = 0; index < count && index < MaxEvents; ++index) {
                printf(" %s", events[index]);
            }

            printf("\n");
        }

        count = 0;
        return same;
    }

    const char* events[MaxEvents] = {};
    uint32 count = 0;
};

EventLog events;

// 소유 Actor를 확인하지 않는 평범한 Actor다.
class PlainActor final : public Actor {
    ROCKS_NATIVE_TYPE(PlainActor, Actor, 0x5b0c7e1da4923f68ull, 0xc2f84a6b17d03e95ull)

public:
    explicit PlainActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

class PawnProbe final : public PawnComponent {
    ROCKS_NATIVE_TYPE(PawnProbe, PawnComponent, 0x81d6f20b5c7e4a39ull, 0x3ea94c07b2f15d68ull)

public:
    explicit PawnProbe(Allocator& allocator) noexcept : PawnComponent(allocator) {
    }
};

class PlayerStateProbe final : public PlayerStateComponent {
    ROCKS_NATIVE_TYPE(PlayerStateProbe, PlayerStateComponent, 0x92e7031c6d8f5b4aull,
                      0x4fba5d18c3026e79ull)

public:
    explicit PlayerStateProbe(Allocator& allocator) noexcept : PlayerStateComponent(allocator) {
    }
};

class ControllerProbe final : public ControllerComponent {
    ROCKS_NATIVE_TYPE(ControllerProbe, ControllerComponent, 0xa3f8142d7e906c5bull,
                      0x50cb6e29d4137f8aull)

public:
    explicit ControllerProbe(Allocator& allocator) noexcept : ControllerComponent(allocator) {
    }

    void OnStart() noexcept override {
        events.Add("start");
    }

    bool IsReadyToStart() const noexcept override {
        return ready;
    }

    void OnReceivedPlayer() noexcept override {
        ++received;
        events.Add("player");
        if (onPlayer != nullptr) {
            onPlayer(*this);
        }
    }

    void OnPlayerTick(const TickContext&) noexcept override {
        events.Add(tag);
        if (onTick != nullptr) {
            onTick(*this);
        }
    }

    using Hook = void (*)(ControllerProbe& probe) noexcept;
    static inline Hook onPlayer = nullptr;
    static inline Hook onTick = nullptr;
    const char* tag = "tick";
    uint32 received = 0;
    bool ready = true;
};

class GameStateProbe final : public GameStateComponent {
    ROCKS_NATIVE_TYPE(GameStateProbe, GameStateComponent, 0xb409253e8fa17d6cull,
                      0x61dc7f3ae524809bull)

public:
    explicit GameStateProbe(Allocator& allocator) noexcept : GameStateComponent(allocator) {
    }

    void OnStart() noexcept override {
        events.Add("start");
    }

    void OnGameStarted() noexcept override {
        auto started = GetWorld().With<GameState>(
            GameStateHandle(), [](GameState& state) noexcept { return state.HasMatchStarted(); });
        events.Add(started && started.Value() ? "game" : "game:early");
        if (addAnother) {
            addAnother = false;
            CHECK(GetWorld().AddComponent<GameStateProbe>(GetOwner()).IsOk());
        }
    }

    static inline bool addAnother = false;
};

// 자기에게 GameStateProbe를 붙이는 GameState다.
class ProbedGameState final : public GameState {
    ROCKS_NATIVE_TYPE(ProbedGameState, GameState, 0xc51a364f90b28e7dull, 0x72ed804bf63591acull)

public:
    explicit ProbedGameState(Allocator& allocator) noexcept : GameState(allocator) {
    }

    Result<void> OnAwake() noexcept override {
        auto added = GetWorld().AddComponent<GameStateProbe>(Handle());
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }
};

// 로그인하는 PlayerController에 ControllerProbe를 attachCount개 붙이는 GameDirector다.
class ProbeDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(ProbeDirector, GameDirector, 0xd62b4750a1c39f8eull, 0x83fe915c0746a2bdull)

public:
    explicit ProbeDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
        gameStateType = ObjectTypeIdOf<ProbedGameState>();
    }

    Result<void> InitNewPlayer(ObjectHandle controller) noexcept override {
        for (uint32 index = 0; index < attachCount; ++index) {
            auto added = GetWorld().AddComponent<ControllerProbe>(controller);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (attachDisabled) {
                (void)GetWorld().With<ControllerProbe>(
                    added.Value(),
                    [](ControllerProbe& probe) noexcept { return probe.SetEnabled(false); });
            }
        }

        return Result<void>::Success();
    }

    void PostLogin(ObjectHandle controller) noexcept override {
        events.Add("postlogin");
        GameDirector::PostLogin(controller);
    }

    static inline uint32 attachCount = 0;
    static inline bool attachDisabled = false;
};

// 접속한 사람 자리다.
class RemotePlayer final : public Player {
    ROCKS_NATIVE_TYPE(RemotePlayer, Player, 0xe73c5861b2d4a09full, 0x940fa26d1857b3ceull)

public:
    explicit RemotePlayer(Allocator& allocator) noexcept : Player(allocator) {
    }
};

template <class T>
Result<void> RegisterOne(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<T>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
    using Register = Result<void> (*)(TypeRegistry&) noexcept;
    constexpr Register all[] = {
        &RegisterOne<PlainActor>,      &RegisterOne<PawnProbe>,      &RegisterOne<PlayerStateProbe>,
        &RegisterOne<ControllerProbe>, &RegisterOne<GameStateProbe>, &RegisterOne<ProbedGameState>,
        &RegisterOne<ProbeDirector>,   &RegisterOne<RemotePlayer>,
    };
    for (const Register registerType : all) {
        if (auto registered = registerType(types); !registered) {
            return registered;
        }
    }

    return Result<void>::Success();
}

// Error 문구를 모은다.
class ErrorCapture final : public RuntimeLogSink {
public:
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Error) {
            const usize bytes = event.message.ByteCount() < TextBytes - 1
                                    ? event.message.ByteCount()
                                    : TextBytes - 1;
            memcpy(last, event.message.Data(), bytes);
            last[bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    char last[TextBytes] = {};
    uint32 count = 0;
};

struct ErrorLogs {
    ErrorLogs() noexcept : logs(allocator, MakeConfig()), installed(logs) {
        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    // 지난 확인 뒤 Error가 정확히 하나이고 text를 담았는지다.
    bool TookOne(StringView text) noexcept {
        (void)logs.Pump();
        const bool matched = capture.count == 1 && StringView(capture.last).Contains(text);
        if (!matched) {
            printf("  %u errors, last '%s'\n", capture.count, capture.last);
        }

        capture.count = 0;
        return matched;
    }

    SystemAllocator allocator;
    ErrorCapture capture;
    LogSystem logs;
    LogInstallScope installed;
};

struct Fixture {
    Fixture() noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Arena";
        game.defaultDirectorType = ObjectTypeIdOf<ProbeDirector>();
        config.modules = &ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
        config.registerTypes = &RegisterTestTypes;
        events.count = 0;
    }

    Result<void> Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        if (!madeClient) {
            return Result<void>::Failure(madeClient.Error());
        }

        client = Move(madeClient.Value());
        config.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeEngine) {
            return Result<void>::Failure(madeEngine.Error());
        }

        engine = Move(madeEngine.Value());
        return engine->Initialize(config);
    }

    ~Fixture() {
        for (RootRef<RemotePlayer>& remote : remotes) {
            remote.Reset();
        }

        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
        ProbeDirector::attachCount = 0;
        ProbeDirector::attachDisabled = false;
        ControllerProbe::onPlayer = nullptr;
        ControllerProbe::onTick = nullptr;
        GameStateProbe::addAnother = false;
    }

    World& Current() noexcept {
        auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<World*>(world.Value());
    }

    GameplayWorldSubsystem& Gameplay() noexcept {
        return *Current().GetSubsystem<GameplayWorldSubsystem>();
    }

    ObjectHandle LocalController() noexcept {
        auto controller = client->WithInstance([](GameInstance& instance) noexcept {
            return instance.WithLocalPlayer(
                instance.LocalPlayerAt(0),
                [](LocalPlayer& local) noexcept { return local.PlayerControllerHandle(); });
        });
        return controller ? controller.Value() : ObjectHandle{};
    }

    // T를 actor에 붙인다(실패하면 null).
    template <class T>
    ObjectHandle Add(ObjectHandle actor) noexcept {
        auto added = Current().AddComponent<T>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    template <class T>
    ObjectHandle Spawn() noexcept {
        auto spawned = Current().SpawnActor<T>();
        return spawned ? spawned.Value() : ObjectHandle{};
    }

    Result<void> Login(ObjectHandle player) noexcept {
        return client->WithInstance(
            [player](GameInstance& instance) noexcept { return instance.LoginPlayer(player); });
    }

    Result<void> Possess(ObjectHandle controller, ObjectHandle pawn) noexcept {
        return Current().With<Controller>(
            controller, [pawn](Controller& value) noexcept { return value.Possess(pawn); });
    }

    // 붙인 ControllerProbe의 OnPlayerTick 이름을 정한다.
    ObjectHandle AddTicker(ObjectHandle controller, const char* tag) noexcept {
        const ObjectHandle probe = Add<ControllerProbe>(controller);
        (void)Current().With<ControllerProbe>(
            probe, [tag](ControllerProbe& value) noexcept { value.tag = tag; });
        return probe;
    }

    // 접속한 사람 자리 index를 만든다.
    Result<void> AddRemotePlayer(uint32 index) noexcept {
        ObjectRegistry& objects = engine->Objects();
        auto made =
            objects.NewObject<RemotePlayer>(objects.OwnerAccess(), ObjectTypeIdOf<RemotePlayer>());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        remotes[index] = Move(made.Value());
        return Result<void>::Success();
    }

    // 그 probe가 OnReceivedPlayer를 정확히 count번 받았는지다.
    bool ReceivedTimes(ObjectHandle probe, uint32 count) noexcept {
        auto received = Current().With<ControllerProbe>(
            probe, [](ControllerProbe& value) noexcept { return value.received; });
        return received && received.Value() == count;
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    static constexpr uint32 MaxRemotes = 3;
    RootRef<RemotePlayer> remotes[MaxRemotes];
};

struct HandlePair {
    ObjectHandle from;
    ObjectHandle to;
};

ObjectHandle RemapOne(void* user, ObjectHandle old) noexcept {
    const auto& pair = *static_cast<const HandlePair*>(user);
    return old == pair.from ? pair.to : old;
}

} // namespace

// 2.2절: 맞지 않는 Actor에는 붙지 않고 이유가 남는다. 맞는 Actor의 파생에는 붙는다.
TEST(GameFrameworkComponent_ChecksTheOwner) {
    ErrorLogs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.engine->RunFrame());
    World& world = fixture.Current();
    (void)logs.logs.Pump();
    logs.capture.count = 0;

    const ObjectHandle plain = fixture.Spawn<PlainActor>();
    const ObjectHandle pawn = fixture.Spawn<Pawn>();
    REQUIRE(!plain.IsNull() && !pawn.IsNull());
    CHECK(world.AddComponent<PawnProbe>(plain).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.TookOne("PawnProbe") && StringView(logs.capture.last).Contains("belongs on a Pawn"));
    CHECK(world.AddComponent<ControllerProbe>(pawn).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.TookOne("belongs on a Controller"));
    CHECK(world.AddComponent<PlayerStateProbe>(pawn).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.TookOne("belongs on a PlayerState"));
    CHECK(world.AddComponent<GameStateProbe>(pawn).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.TookOne("belongs on a GameState"));

    CHECK(world.AddComponent<PawnProbe>(pawn).IsOk());
    CHECK(world.AddComponent<ControllerProbe>(fixture.LocalController()).IsOk());
    CHECK(world.AddComponent<ControllerProbe>(fixture.Spawn<AiController>()).IsOk());
    CHECK(world.AddComponent<GameStateProbe>(fixture.Gameplay().GameStateHandle()).IsOk());
    auto state = world.With<Controller>(fixture.LocalController(), [](Controller& value) noexcept {
        return value.PlayerStateHandle();
    });
    REQUIRE(state);
    CHECK(world.AddComponent<PlayerStateProbe>(state.Value()).IsOk());
    (void)logs.logs.Pump();
    CHECK(logs.capture.count == 0);
}

// 찾기 함수는 지금 이어진 것을 돌려준다: 빙의 앞뒤, 다른 Controller로 바뀐 뒤.
TEST(GameFrameworkComponent_FindsLinkedObjects) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.engine->RunFrame());
    World& world = fixture.Current();
    const ObjectHandle controller = fixture.LocalController();
    const ObjectHandle pawn = fixture.Spawn<Pawn>();
    const ObjectHandle ai = fixture.Spawn<AiController>();
    const ObjectHandle onPawn = fixture.Add<PawnProbe>(pawn);
    const ObjectHandle onController = fixture.Add<ControllerProbe>(controller);
    const ObjectHandle onAi = fixture.Add<ControllerProbe>(ai);
    auto state = world.With<Controller>(
        controller, [](Controller& value) noexcept { return value.PlayerStateHandle(); });
    REQUIRE(state && !state.Value().IsNull());
    const ObjectHandle onState = fixture.Add<PlayerStateProbe>(state.Value());
    const ObjectHandle onGame = fixture.Add<GameStateProbe>(fixture.Gameplay().GameStateHandle());
    REQUIRE(!onPawn.IsNull() && !onController.IsNull() && !onAi.IsNull() && !onState.IsNull() &&
            !onGame.IsNull());

    // Pawn 쪽에서 본 Controller·PlayerState다.
    auto pawnSees = [&](ObjectHandle wantedController, ObjectHandle wantedState) noexcept {
        auto seen = world.With<PawnProbe>(onPawn, [&](PawnProbe& probe) noexcept {
            return probe.PawnHandle() == pawn && probe.ControllerHandle() == wantedController &&
                   probe.PlayerStateHandle() == wantedState;
        });
        return seen && seen.Value();
    };
    auto controllerSees = [&](ObjectHandle probe, ObjectHandle wantedPawn) noexcept {
        auto seen = world.With<ControllerProbe>(probe, [&](ControllerProbe& value) noexcept {
            return value.PawnHandle() == wantedPawn;
        });
        return seen && seen.Value();
    };
    auto stateSees = [&](ObjectHandle wantedPawn) noexcept {
        auto seen = world.With<PlayerStateProbe>(onState, [&](PlayerStateProbe& probe) noexcept {
            return probe.PlayerStateHandle() == state.Value() && probe.PawnHandle() == wantedPawn;
        });
        return seen && seen.Value();
    };

    CHECK(pawnSees({}, {}));
    REQUIRE(fixture.Possess(controller, pawn));
    CHECK(pawnSees(controller, state.Value()));
    CHECK(controllerSees(onController, pawn) && stateSees(pawn));
    CHECK(controllerSees(onAi, {}));

    // 다른 Controller가 데려간다. AiController에는 PlayerState가 없다.
    REQUIRE(fixture.Possess(ai, pawn));
    CHECK(pawnSees(ai, {}));
    CHECK(controllerSees(onAi, pawn) && controllerSees(onController, {}) && stateSees({}));

    auto linked = world.With<ControllerProbe>(onController, [&](ControllerProbe& probe) noexcept {
        return probe.ControllerHandle() == controller &&
               probe.PlayerStateHandle() == state.Value() && probe.IsLocalController();
    });
    CHECK(linked && linked.Value());
    const ObjectHandle director = fixture.Gameplay().Director();
    CHECK(!director.IsNull());
    auto owned = world.With<GameStateProbe>(
        onGame, [&](GameStateProbe& probe) noexcept { return probe.DirectorHandle() == director; });
    CHECK(owned && owned.Value());
}

// 권한: 접속한 클라이언트만 거짓이다.
TEST(GameFrameworkComponent_AuthorityFollowsTheNetMode) {
    constexpr NetMode modes[] = {NetMode::Standalone, NetMode::DedicatedServer,
                                 NetMode::ListenServer, NetMode::Client};
    for (const NetMode mode : modes) {
        Fixture fixture;
        fixture.game.netMode = mode;
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        const ObjectHandle probe = fixture.Add<PawnProbe>(fixture.Spawn<Pawn>());
        auto authority = world.With<PawnProbe>(
            probe, [](PawnProbe& value) noexcept { return value.HasAuthority(); });
        REQUIRE(authority);
        CHECK(authority.Value() == (mode != NetMode::Client));

        // 클라이언트에는 GameDirector가 없다.
        if (mode == NetMode::Client) {
            const ObjectHandle onGame = fixture.Add<GameStateProbe>(fixture.Spawn<GameState>());
            auto director = world.With<GameStateProbe>(
                onGame, [](GameStateProbe& value) noexcept { return value.DirectorHandle(); });
            CHECK(director && director.Value().IsNull());
        }
    }
}

// 2.1절: 카메라가 한 번도 갱신되지 않았으면 보는 대상의 위치다(눈 높이를 더하지 않는다).
TEST(GameFrameworkComponent_ViewPointBeforeTheCameraIsTheTarget) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle controller = fixture.LocalController();
    const ObjectHandle pawn = fixture.Spawn<Pawn>();
    REQUIRE(fixture.Possess(controller, pawn));
    auto camera = world.With<PlayerController>(
        controller, [](PlayerController& value) noexcept { return value.CameraDirectorHandle(); });
    REQUIRE(camera);
    auto waiting = world.With<CameraDirector>(camera.Value(), [&](CameraDirector& value) noexcept {
        return !value.HasView() && value.ViewTarget() == pawn;
    });
    REQUIRE(waiting && waiting.Value());
    Vec3d location;
    Rotator<double> rotation;
    auto seen = world.With<PlayerController>(controller, [&](PlayerController& value) noexcept {
        return value.PlayerViewPoint(location, rotation);
    });
    REQUIRE(seen && seen.Value());
    auto placed =
        world.With<Pawn>(pawn, [](Pawn& value) noexcept { return value.ActorLocation(); });
    REQUIRE(placed);
    CHECK(location == placed.Value());
}

// 2.3절: 시점은 카메라가 정해진 뒤 카메라의 것이다. AiController는 조종 Pawn의 눈이다.
TEST(GameFrameworkComponent_ViewPointFollowsTheCamera) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.engine->RunFrame());
    World& world = fixture.Current();
    const ObjectHandle controller = fixture.LocalController();
    const ObjectHandle probe = fixture.Add<ControllerProbe>(controller);
    auto camera = world.With<PlayerController>(
        controller, [](PlayerController& value) noexcept { return value.CameraDirectorHandle(); });
    REQUIRE(camera);
    auto view = world.With<CameraDirector>(
        camera.Value(), [](CameraDirector& value) noexcept { return value.View(); });
    REQUIRE(view);
    Vec3d location;
    Rotator<double> rotation;
    auto seen = world.With<ControllerProbe>(probe, [&](ControllerProbe& value) noexcept {
        return value.PlayerViewPoint(location, rotation);
    });
    CHECK(seen && seen.Value());
    CHECK(location == view.Value().location && rotation == view.Value().rotation);

    // Pawn이 없는 AiController는 볼 자리가 없다.
    const ObjectHandle ai = fixture.Spawn<AiController>();
    const ObjectHandle onAi = fixture.Add<ControllerProbe>(ai);
    const Vec3d before = location;
    seen = world.With<ControllerProbe>(onAi, [&](ControllerProbe& value) noexcept {
        return value.PlayerViewPoint(location, rotation);
    });
    CHECK(seen && !seen.Value());
    CHECK(location == before);
    REQUIRE(fixture.Possess(ai, fixture.Spawn<Pawn>()));
    seen = world.With<ControllerProbe>(onAi, [&](ControllerProbe& value) noexcept {
        return value.PlayerViewPoint(location, rotation);
    });
    CHECK(seen && seen.Value());
}

// OnReceivedPlayer: 로그인 전에 붙으면 잇는 때에 PostLogin보다 먼저 한 번이다.
TEST(ControllerComponent_ReceivesThePlayerAtLogin) {
    Fixture fixture;
    ProbeDirector::attachCount = 1;
    static bool linked = false;
    linked = false;
    ControllerProbe::onPlayer = [](ControllerProbe& probe) noexcept {
        // Player·이름까지 이어진 뒤다.
        auto ready = probe.GetWorld().With<PlayerController>(
            probe.ControllerHandle(),
            [](PlayerController& value) noexcept { return !value.PlayerHandle().IsNull(); });
        linked = ready && ready.Value() && !probe.PlayerStateHandle().IsNull();
    };
    REQUIRE(fixture.Start());
    REQUIRE(fixture.engine->RunFrame());
    CHECK(linked);
    // GameStateProbe의 시작과 섞이므로 순서만 본다.
    uint32 player = EventLog::MaxEvents;
    uint32 postLogin = EventLog::MaxEvents;
    uint32 players = 0;
    for (uint32 index = 0; index < events.count && index < EventLog::MaxEvents; ++index) {
        if (strcmp(events.events[index], "player") == 0) {
            player = index;
            ++players;
        } else if (strcmp(events.events[index], "postlogin") == 0) {
            postLogin = index;
        }
    }

    CHECK(players == 1 && player < postLogin);
}

// 이미 이어진 PlayerController에 붙으면 OnStart 바로 앞이다. AiController에서는 부르지 않는다.
TEST(ControllerComponent_LateComponentReceivesThePlayerBeforeStart) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.engine->RunFrame());
    World& world = fixture.Current();
    events.count = 0;
    const ObjectHandle probe = fixture.Add<ControllerProbe>(fixture.LocalController());
    REQUIRE(!probe.IsNull());
    CHECK(events.count == 0);
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("player start tick"));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("tick"));
    CHECK(fixture.ReceivedTimes(probe, 1));

    // 꺼진 채 붙은 것은 켜져 시작할 때 받는다. 켜고 끄기를 되풀이해도 한 번이다.
    const ObjectHandle ai = fixture.Spawn<AiController>();
    REQUIRE(!fixture.Add<ControllerProbe>(ai).IsNull());
    const ObjectHandle off = fixture.Add<ControllerProbe>(fixture.LocalController());
    REQUIRE(world.With<ControllerProbe>(
        off, [](ControllerProbe& value) noexcept { return value.SetEnabled(false); }));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("start tick")); // AiController의 시작과 첫 probe의 Tick이다.
    CHECK(fixture.ReceivedTimes(off, 0));
    REQUIRE(world.With<ControllerProbe>(
        off, [](ControllerProbe& value) noexcept { return value.SetEnabled(true); }));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("player start tick tick"));
    CHECK(fixture.ReceivedTimes(off, 1));
}

// OnStart 앞의 hook이 자신을 끄거나 파괴하면 시작하지 않는다.
TEST(ControllerComponent_ReceivedPlayerCanStopTheStart) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.engine->RunFrame());
    World& world = fixture.Current();
    ControllerProbe::onPlayer = [](ControllerProbe& probe) noexcept {
        CHECK(probe.SetEnabled(false).IsOk());
    };
    const ObjectHandle probe = fixture.Add<ControllerProbe>(fixture.LocalController());
    events.count = 0;
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("player"));
    REQUIRE(world.With<ControllerProbe>(
        probe, [](ControllerProbe& value) noexcept { return value.SetEnabled(true); }));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("start tick"));

    REQUIRE(world.DestroyComponent(probe));
    ControllerProbe::onPlayer = [](ControllerProbe& value) noexcept {
        CHECK(value.Destroy().IsOk());
    };
    const ObjectHandle doomed = fixture.Add<ControllerProbe>(fixture.LocalController());
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("player"));
    CHECK(!world.GetComponentState(doomed));
}

// OnStart 앞의 hook이 읽기를 시작하면 준비될 때까지 기다린다. 알림은 다시 오지 않는다.
TEST(ControllerComponent_ReceivedPlayerCanDelayTheStart) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.engine->RunFrame());
    ControllerProbe::onPlayer = [](ControllerProbe& probe) noexcept { probe.ready = false; };
    const ObjectHandle probe = fixture.Add<ControllerProbe>(fixture.LocalController());
    events.count = 0;
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("player"));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took(""));
    REQUIRE(fixture.Current().With<ControllerProbe>(
        probe, [](ControllerProbe& value) noexcept { value.ready = true; }));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("start tick"));
}

// 꺼진 컴포넌트도 로그인 때 받는다. 켜져 시작할 때 다시 받지 않는다.
TEST(ControllerComponent_DisabledComponentReceivesThePlayer) {
    Fixture fixture;
    fixture.game.netMode = NetMode::DedicatedServer;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.engine->RunFrame());
    ProbeDirector::attachCount = 1;
    ProbeDirector::attachDisabled = true;
    static ObjectHandle probe;
    ControllerProbe::onPlayer = [](ControllerProbe& value) noexcept { probe = value.Handle(); };
    REQUIRE(fixture.AddRemotePlayer(0));
    events.count = 0;
    REQUIRE(fixture.Login(fixture.remotes[0].Handle()));
    CHECK(events.Took("player postlogin"));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took(""));
    REQUIRE(fixture.Current().With<ControllerProbe>(
        probe, [](ControllerProbe& value) noexcept { return value.SetEnabled(true); }));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("start tick"));
}

// 접속한 사람과 이어질 때도 받는다. hook이 그 연결을 끊으면 남은 컴포넌트는 받지 않는다.
TEST(ControllerComponent_RemotePlayerIsReceivedUntilItIsUnlinked) {
    Fixture fixture;
    fixture.game.netMode = NetMode::DedicatedServer;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.engine->RunFrame());
    ProbeDirector::attachCount = 2;
    ControllerProbe::onPlayer = [](ControllerProbe& probe) noexcept {
        CHECK(!probe.IsLocalController());
    };
    for (uint32 index = 0; index < Fixture::MaxRemotes; ++index) {
        REQUIRE(fixture.AddRemotePlayer(index));
    }

    events.count = 0;
    REQUIRE(fixture.Login(fixture.remotes[0].Handle()));
    CHECK(events.Took("player player postlogin"));

    ControllerProbe::onPlayer = [](ControllerProbe& probe) noexcept {
        CHECK(probe.GetWorld()
                  .With<PlayerController>(
                      probe.ControllerHandle(),
                      [](PlayerController& value) noexcept { value.ClearPlayer(); })
                  .IsOk());
    };
    REQUIRE(fixture.Login(fixture.remotes[1].Handle()));
    CHECK(events.Took("player postlogin"));

    // 플레이어를 내보내도 같다. 로그인은 끝까지 가고 나서 되돌린다.
    static GameInstanceClient* client = nullptr;
    static ObjectHandle leaving;
    client = fixture.client.Get();
    leaving = fixture.remotes[2].Handle();
    ControllerProbe::onPlayer = [](ControllerProbe&) noexcept {
        CHECK(client->WithInstance(
            [](GameInstance& instance) noexcept { return instance.LogoutPlayer(leaving); }));
    };
    CHECK(fixture.Login(leaving).Error() == ErrorCode::Cancelled);
    CHECK(events.Took("player postlogin"));
}

// OnPlayerTick: 붙은 순서, pause와 꺼짐은 건너뜀, hook 안의 파괴와 추가.
TEST(ControllerComponent_PlayerTickOrderAndChanges) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle controller = fixture.LocalController();
    const ObjectHandle first = fixture.AddTicker(controller, "a");
    const ObjectHandle second = fixture.AddTicker(controller, "b");
    const ObjectHandle third = fixture.AddTicker(controller, "c");
    REQUIRE(!first.IsNull() && !second.IsNull() && !third.IsNull());
    REQUIRE(fixture.engine->RunFrame());
    events.count = 0;
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("a b c"));

    world.SetPaused(true);
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took(""));
    world.SetPaused(false);
    REQUIRE(world.With<ControllerProbe>(
        second, [](ControllerProbe& value) noexcept { return value.SetEnabled(false); }));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("a c"));
    REQUIRE(world.With<ControllerProbe>(
        second, [](ControllerProbe& value) noexcept { return value.SetEnabled(true); }));

    // a가 자신과 c를 지우고 d를 더한다. c는 이번에 받지 않고 d는 다음 프레임부터다.
    static ObjectHandle doomed;
    doomed = third;
    ControllerProbe::onTick = [](ControllerProbe& probe) noexcept {
        if (strcmp(probe.tag, "a") != 0) {
            return;
        }

        World& playing = probe.GetWorld();
        CHECK(playing.DestroyComponent(doomed).IsOk());
        CHECK(probe.Destroy().IsOk());
        auto added = playing.AddComponent<ControllerProbe>(probe.GetOwner());
        REQUIRE(added);
        (void)playing.With<ControllerProbe>(
            added.Value(), [](ControllerProbe& value) noexcept { value.tag = "d"; });
    };
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("a b"));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("player start b d"));

    // hook이 PlayerController를 끄면 남은 컴포넌트도 꺼져 받지 않는다. PlayerController의 Tick이
    // 멈추므로 시험이 다시 켠다.
    ControllerProbe::onTick = [](ControllerProbe& probe) noexcept {
        CHECK(probe.GetWorld()
                  .With<PlayerController>(
                      probe.GetOwner(),
                      [](PlayerController& value) noexcept { return value.SetEnabled(false); })
                  .IsOk());
    };
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("b"));
    ControllerProbe::onTick = nullptr;
    REQUIRE(world.With<PlayerController>(
        controller, [](PlayerController& value) noexcept { return value.SetEnabled(true); }));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("b d"));

    // hook이 PlayerController를 지우면 남은 컴포넌트는 받지 않는다.
    ControllerProbe::onTick = [](ControllerProbe& probe) noexcept {
        CHECK(probe.GetWorld().DestroyActor(probe.GetOwner()).IsOk());
    };
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("b"));
}

// OnGameStarted: 시작 전에 붙은 것은 시작이 성공한 뒤, 나중에 붙은 것은 OnStart 앞에서 한 번이다.
TEST(GameStateComponent_LearnsThatTheGameStarted) {
    Fixture fixture;
    GameStateProbe::addAnother = true;
    REQUIRE(fixture.Start());
    // World BeginPlay가 이미 시작한 Actor를 시작시킨 뒤 알린다. hook 안에서 붙은 것은 다음
    // 시작이다.
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("postlogin start game game start"));
    REQUIRE(!fixture.Add<GameStateProbe>(fixture.Gameplay().GameStateHandle()).IsNull());
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("game start"));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took(""));

    // 이미 시작한 GameState를 다시 시작하면 거부하고 알리지 않는다.
    auto again = fixture.Current().With<GameState>(
        fixture.Gameplay().GameStateHandle(),
        [](GameState& state) noexcept { return state.HandleBeginPlay(); });
    CHECK(again.Error() == ErrorCode::WrongContext);
    CHECK(events.Took(""));
}

// 재생성한 GameState는 이미 시작한 게임의 것이다. 새 컴포넌트가 다시 안다.
TEST(GameStateComponent_RegeneratedGameStateStaysStarted) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.engine->RunFrame());
    World& world = fixture.Current();
    const ObjectHandle old = fixture.Gameplay().GameStateHandle();
    ActorRegenerationRecord record(fixture.allocator);
    const ObjectHandle ended[] = {old};
    REQUIRE(world.CaptureActorRegeneration(old, record));
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(ended, 1)));
    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(fresh);
    HandlePair pair{old, fresh.Value()};
    REQUIRE(world.RestoreActorRegeneration(fresh.Value(), record, &RemapOne, &pair));
    REQUIRE(world.RemapRegeneratedHandles(&RemapOne, &pair));
    events.count = 0;
    REQUIRE(world.FinishSpawning(fresh.Value()));
    auto kept = world.With<GameState>(fresh.Value(), [](GameState& state) noexcept {
        return state.HasBegunPlay() && state.HasMatchStarted() &&
               state.DirectorType() == ObjectTypeIdOf<ProbeDirector>();
    });
    CHECK(kept && kept.Value());
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("game start"));
}

// 시작이 실패하면 알리지 않는다.
TEST(GameStateComponent_FailedStartIsNotAnnounced) {
    Fixture fixture;
    fixture.game.netMode = NetMode::Client;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle state = fixture.Spawn<GameState>();
    REQUIRE(!fixture.Add<GameStateProbe>(state).IsNull());
    events.count = 0;
    // World BeginPlay 밖이라 시작할 수 없다.
    auto begun = world.With<GameState>(
        state, [](GameState& value) noexcept { return value.HandleBeginPlay(); });
    CHECK(!begun);
    CHECK(events.Took(""));
    auto reverted = world.With<GameState>(state, [](GameState& value) noexcept {
        return !value.HasBegunPlay() && !value.HasMatchStarted();
    });
    CHECK(reverted && reverted.Value());
}

// 재생성한 컴포넌트는 새 객체로 다시 이어진다: 목록에 한 번만 들고 플레이어를 다시 받는다.
TEST(ControllerComponent_RegeneratedComponentIsListedOnce) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle controller = fixture.LocalController();
    const ObjectHandle old = fixture.Add<ControllerProbe>(controller);
    REQUIRE(fixture.engine->RunFrame());
    ComponentRegenerationRecord record(fixture.allocator);
    const ObjectHandle ended[] = {old};
    REQUIRE(world.CaptureComponentRegeneration(old, record));
    REQUIRE(world.EndComponentsForRegeneration(Span<const ObjectHandle>(ended, 1)));
    auto fresh = world.AddComponentForRegeneration(controller, record.type, record);
    REQUIRE(fresh);
    HandlePair pair{old, fresh.Value()};
    REQUIRE(world.RestoreComponentRegeneration(fresh.Value(), record, &RemapOne, &pair));
    REQUIRE(world.RemapRegeneratedHandles(&RemapOne, &pair));
    REQUIRE(world.FinishComponentRegeneration(fresh.Value()));
    events.count = 0;
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("player start tick"));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(events.Took("tick"));
}

} // namespace rocks::test::game_framework_component_tests_file
