#include "MapPrepareTestSupport.h"
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <string.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 맵 prepare·Director 선택 시험이다(Docs/Design/EngineRuntime 18.5·19.3절, WorldSettings 4.4절 —
// WT3): prepare가 맵 Level을 주 예약해 Director 선택이 맵 WorldSettings의 directorOverride를 보고,
// 우선순위는 여는 쪽 지정 → 맵 override → 프로젝트 기본 → GameDirector(override hook은 마지막
// 경우에 부르지 않는다)이며, 실패하면 PreparedLevel이 예약을 푼 뒤 World를 정리한다.
using namespace rocks;
using gameplay_test::AdoptMap;
using gameplay_test::PreparedMap;
using gameplay_test::PreparedMapDesc;
using gameplay_test::PrepareMap;
namespace gameplay_map_prepare_tests_file {

namespace {

class MapDirectorA final : public GameDirector {
    ROCKS_NATIVE_TYPE(MapDirectorA, GameDirector, 0x5d2a8e61c4f03b97ull, 0xa71c3e9b20d4f658ull)

public:
    explicit MapDirectorA(Allocator& allocator) noexcept : GameDirector(allocator) {
    }
};

class MapDirectorB final : public GameDirector {
    ROCKS_NATIVE_TYPE(MapDirectorB, GameDirector, 0x9e4b17c3a05d6f28ull, 0x3c86f0a2e19b7d45ull)

public:
    explicit MapDirectorB(Allocator& allocator) noexcept : GameDirector(allocator) {
    }
};

// InitGame에서 유효 WorldSettings·주 예약을 적는 Director다.
class SettingsReadingDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(SettingsReadingDirector, GameDirector, 0x27f9c0d38e5a14b6ull,
                      0xd5e83b17a6c4029full)

public:
    explicit SettingsReadingDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
    }

    Result<void> InitGame(StringView mapName, StringView options) noexcept override {
        World& world = GetWorld();
        seenSettings = world.WorldSettingsActor();
        seenReserved = world.ReservedMainLevel();
        auto type = world.WithWorldSettings<WorldSettings>(
            [](WorldSettings& settings) noexcept { return settings.directorOverride.Id(); });
        seenOverride = type ? type.Value() : TypeId{};
        return GameDirector::InitGame(mapName, options);
    }

    static inline ObjectHandle seenSettings;
    static inline ObjectHandle seenReserved;
    static inline TypeId seenOverride{};
};

// InitGame이 실패하는 Director다(그때 맵 Level이 주 예약돼 있는지 적는다).
class FailingInitDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(FailingInitDirector, GameDirector, 0xb3608d4f2e17ca95ull,
                      0x4f1a9c6e03b8d27aull)

public:
    explicit FailingInitDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
    }

    Result<void> InitGame(StringView, StringView) noexcept override {
        reservedDuringInit = !GetWorld().ReservedMainLevel().IsNull();
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    static inline bool reservedDuringInit = false;
};

// 맵을 여는 동안의 동기 구간 상태를 적고 InitGame에서 OpenWorld를 다시 부르는 Director다.
class BlockingProbeDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(BlockingProbeDirector, GameDirector, 0x3fd1c86a94e27b05ull,
                      0xc96b02e7f5a81d34ull)

public:
    explicit BlockingProbeDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
    }

    Result<void> InitGame(StringView mapName, StringView options) noexcept override {
        ++inits;
        initInFrame = engine->IsInFrame();
        initAllowed = engine->IsBlockingAllowed();
        MapDesc again;
        again.name = "Again";
        auto reopened = client->WithInstance(
            [&again](GameInstance& instance) noexcept { return instance.OpenWorld(again); });
        reopenError = reopened ? ErrorCode::None : reopened.Error();
        return GameDirector::InitGame(mapName, options);
    }

    static void Reset(Engine* usedEngine, GameInstanceClient* usedClient) noexcept {
        engine = usedEngine;
        client = usedClient;
        inits = 0;
        prepareInFrame = false;
        prepareAllowed = false;
        initInFrame = false;
        initAllowed = false;
        reopenError = ErrorCode::None;
    }

    static inline Engine* engine = nullptr;
    static inline GameInstanceClient* client = nullptr;
    static inline uint32 inits = 0;
    static inline bool prepareInFrame = false;
    static inline bool prepareAllowed = false;
    static inline bool initInFrame = false;
    static inline bool initAllowed = false;
    static inline ErrorCode reopenError = ErrorCode::None;
};

// GameDirector가 아닌 Actor다(맵 override에 적으면 열기가 InvalidArgument).
class NotDirectorActor final : public Actor {
    ROCKS_NATIVE_TYPE(NotDirectorActor, Actor, 0x61e5a3b9d0c27f84ull, 0x8b2d4f07c9a316e5ull)

public:
    explicit NotDirectorActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// OverrideDirectorType 호출을 세는 GameInstance다(redirectB면 MapDirectorB를 A로 바꾼다).
class CountingGameInstance final : public GameInstance {
    ROCKS_NATIVE_TYPE(CountingGameInstance, GameInstance, 0xe0c74a2b958d31f6ull,
                      0x16f9b5d3a8e2c740ull)

public:
    explicit CountingGameInstance(Allocator& allocator) noexcept : GameInstance(allocator) {
    }

protected:
    TypeId OverrideDirectorType(TypeId type) noexcept override {
        ++calls;
        lastInput = type;
        if (redirectToActor) {
            return ObjectTypeIdOf<NotDirectorActor>();
        }

        return redirectB && type == ObjectTypeIdOf<MapDirectorB>() ? ObjectTypeIdOf<MapDirectorA>()
                                                                   : type;
    }

public:
    static inline uint32 calls = 0;
    static inline TypeId lastInput{};
    static inline bool redirectB = false;
    static inline bool redirectToActor = false;
};

// BeginFrame(프레임 안)에서 request를 여는 loop hook이다(미룬 요청 — 다음 OnEngineTick에서 실행).
class DeferredOpenHooks final : public EngineLoopHooks {
public:
    void BeginFrame(Engine&) noexcept override {
        if (!pending || client == nullptr) {
            return;
        }

        pending = false;
        requested = client->WithInstance(
            [this](GameInstance& instance) noexcept { return instance.OpenWorld(request); });
    }

    GameInstanceClient* client = nullptr;
    MapDesc request;
    bool pending = false;
    Result<void> requested = Result<void>::Failure(ErrorCode::NotReady);
};

// World 정리(Deinitialize) 때 주 예약이 이미 풀렸는지 적는다(예약 해제 → World 정리 순서).
class ReservationWatcher final : public WorldSubsystem {
public:
    void Deinitialize(World& world) noexcept override {
        ++deinits;
        reservedAtDeinit = reservedAtDeinit || !world.ReservedMainLevel().IsNull();
    }

    static inline uint32 deinits = 0;
    static inline bool reservedAtDeinit = false;
};

const WorldSubsystemType watcherSubsystems[] = {
    MakeSubsystemType<WorldSubsystem, ReservationWatcher>("ReservationWatcher")};

template <class T>
Result<void> RegisterOne(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<T>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

Result<void> RegisterMapTypes(TypeRegistry& types) noexcept {
    Result<void> registered = RegisterOne<MapDirectorA>(types);
    if (registered) {
        registered = RegisterOne<MapDirectorB>(types);
    }

    if (registered) {
        registered = RegisterOne<SettingsReadingDirector>(types);
    }

    if (registered) {
        registered = RegisterOne<FailingInitDirector>(types);
    }

    if (registered) {
        registered = RegisterOne<BlockingProbeDirector>(types);
    }

    if (registered) {
        registered = RegisterOne<NotDirectorActor>(types);
    }

    if (registered) {
        registered = RegisterOne<CountingGameInstance>(types);
    }

    return registered;
}

// Warning·Error 로그의 렌더된 문구를 모은다.
class MapLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 16;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if ((event.level == LogLevel::Warning || event.level == LogLevel::Error) &&
            count < MaxRecords) {
            const usize bytes = event.message.ByteCount() < TextBytes - 1
                                    ? event.message.ByteCount()
                                    : TextBytes - 1;
            memcpy(messages[count], event.message.Data(), bytes);
            messages[count][bytes] = 0;
            levels[count] = event.level;
            ++count;
        }

        return Result<void>::Success();
    }

    char messages[MaxRecords][TextBytes]{};
    LogLevel levels[MaxRecords]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다(Engine은 LogSystem을 설치하지 않는다).
struct MapLogs {
    MapLogs() noexcept : logs(allocator, MakeConfig()), installed(logs) {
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

    // level 문구 중 text를 담은 것의 수다.
    uint32 Count(LogLevel level, StringView text) noexcept {
        (void)logs.Pump();
        uint32 found = 0;
        for (uint32 index = 0; index < capture.count; ++index) {
            if (capture.levels[index] == level &&
                StringView(capture.messages[index])
                    .Contains(text, StringComparison::CaseSensitive)) {
                ++found;
            }
        }

        return found;
    }

    SystemAllocator allocator;
    MapLogCapture capture;
    LogSystem logs;
    LogInstallScope installed;
};

struct Fixture {
    Fixture() noexcept {
        game.gameInstanceType = ObjectTypeIdOf<CountingGameInstance>();
        game.timeStep = {1.0 / 60.0, 0.25, 8};
        game.defaultMap.name = "Start";
        game.worldSubsystems = watcherSubsystems;
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
        config.registerTypes = &RegisterMapTypes;
        config.hooks = &hooks;
        CountingGameInstance::calls = 0;
        CountingGameInstance::redirectToActor = false;
        CountingGameInstance::lastInput = TypeId{};
        CountingGameInstance::redirectB = false;
        ReservationWatcher::deinits = 0;
        ReservationWatcher::reservedAtDeinit = false;
        FailingInitDirector::reservedDuringInit = false;
        SettingsReadingDirector::seenSettings = {};
        SettingsReadingDirector::seenReserved = {};
        SettingsReadingDirector::seenOverride = TypeId{};
    }

    Result<void> Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        if (!madeClient) {
            return Result<void>::Failure(madeClient.Error());
        }

        client = Move(madeClient.Value());
        config.client = client.Get();
        hooks.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeEngine) {
            return Result<void>::Failure(madeEngine.Error());
        }

        engine = Move(madeEngine.Value());
        return engine->Initialize(config);
    }

    ~Fixture() {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    World* Current() noexcept {
        auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return world ? reinterpret_cast<World*>(world.Value()) : nullptr;
    }

    Result<void> Open(const MapDesc& map) noexcept {
        return client->WithInstance(
            [&map](GameInstance& instance) noexcept { return instance.OpenWorld(map); });
    }

    // 현재 World GameState의 Director 타입이다(없으면 빈 값).
    TypeId DirectorTypeOfCurrent() noexcept {
        World* world = Current();
        GameplayWorldSubsystem* gameplay =
            world != nullptr ? world->GetSubsystem<GameplayWorldSubsystem>() : nullptr;
        if (gameplay == nullptr || gameplay->GameStateHandle().IsNull()) {
            return TypeId{};
        }

        auto type =
            world->With<GameState>(gameplay->GameStateHandle(),
                                   [](GameState& state) noexcept { return state.DirectorType(); });
        return type ? type.Value() : TypeId{};
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    DeferredOpenHooks hooks;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

// populate만 있는 맵이 안에서 주 Level을 준비·편입한다(prepare 없이 주 편입 — Warning 경우).
Result<void> PrepareInsidePopulate(World& world, PreparedLevel* prepared, void* context) noexcept {
    CHECK(prepared == nullptr);
    auto made = PrepareMap(world, context);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    return AdoptMap(world, &made.Value(), context);
}

} // namespace

// 맵 directorOverride가 Director를 정한다: prepare가 주 Level을 예약하고, populate는 그
// PreparedLevel을 받아 주 Level로 편입한다(예약이 풀리고 유효 WorldSettings는 맵의 것). override
// hook은 맵 override로 정한 타입을 받는다.
TEST(GameMapPrepare_MapOverrideChoosesDirector) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    CHECK(fixture.DirectorTypeOfCurrent() == ObjectTypeIdOf<GameDirector>());
    PreparedMap map(fixture.allocator);
    map.engine = fixture.engine.Get();
    map.directorOverride = ObjectTypeIdOf<MapDirectorB>();
    CountingGameInstance::calls = 0;
    REQUIRE(fixture.Open(PreparedMapDesc("Arena", map)));
    CHECK(map.prepares == 1 && map.populates == 1 && map.populateGotPrepared);
    CHECK(fixture.DirectorTypeOfCurrent() == ObjectTypeIdOf<MapDirectorB>());
    CHECK(CountingGameInstance::calls == 1 &&
          CountingGameInstance::lastInput == ObjectTypeIdOf<MapDirectorB>());
    World* world = fixture.Current();
    REQUIRE(world != nullptr);
    CHECK(world->MainLevel() == map.level && world->ReservedMainLevel().IsNull());
    CHECK(!map.settings.IsNull() && world->WorldSettingsActor() == map.settings);
    CHECK(world->State() == WorldState::Playing);

    // override hook이 맵 override로 정한 타입을 바꾼다.
    CountingGameInstance::redirectB = true;
    REQUIRE(fixture.Open(PreparedMapDesc("Arena", map)));
    CHECK(fixture.DirectorTypeOfCurrent() == ObjectTypeIdOf<MapDirectorA>());
}

// 우선순위 표(19.3절): 여는 쪽 지정이 맵 override를 덮고, 맵 override가 null이면 프로젝트 기본,
// 모두 비면 GameDirector이고 그때는 override hook을 부르지 않는다.
TEST(GameMapPrepare_DirectorPriorityTable) {
    {
        Fixture fixture;
        fixture.game.defaultDirectorType = ObjectTypeIdOf<MapDirectorA>();
        REQUIRE(fixture.Start());
        PreparedMap overridden(fixture.allocator);
        overridden.engine = fixture.engine.Get();
        overridden.directorOverride = ObjectTypeIdOf<MapDirectorB>();

        // 1: 여는 쪽 지정(MapDirectorA)이 맵 override(B)를 덮는다.
        MapDesc caller = PreparedMapDesc("Caller", overridden);
        caller.directorType = ObjectTypeIdOf<MapDirectorA>();
        CountingGameInstance::calls = 0;
        REQUIRE(fixture.Open(caller));
        CHECK(fixture.DirectorTypeOfCurrent() == ObjectTypeIdOf<MapDirectorA>());
        CHECK(CountingGameInstance::calls == 1);

        // 2: 맵 override(B)가 프로젝트 기본(A)보다 앞선다.
        REQUIRE(fixture.Open(PreparedMapDesc("Map", overridden)));
        CHECK(fixture.DirectorTypeOfCurrent() == ObjectTypeIdOf<MapDirectorB>());

        // 4: override null이면 프로젝트 기본이고 hook을 거친다.
        PreparedMap plain(fixture.allocator);
        plain.engine = fixture.engine.Get();
        CountingGameInstance::calls = 0;
        REQUIRE(fixture.Open(PreparedMapDesc("Plain", plain)));
        CHECK(fixture.DirectorTypeOfCurrent() == ObjectTypeIdOf<MapDirectorA>());
        CHECK(CountingGameInstance::calls == 1 &&
              CountingGameInstance::lastInput == ObjectTypeIdOf<MapDirectorA>());
    }

    // 5: 모두 비면 GameDirector이고 hook을 부르지 않는다(UE raw AGameModeBase).
    Fixture fixture;
    REQUIRE(fixture.Start());
    CHECK(fixture.DirectorTypeOfCurrent() == ObjectTypeIdOf<GameDirector>());
    CHECK(CountingGameInstance::calls == 0);
    PreparedMap plain(fixture.allocator);
    plain.engine = fixture.engine.Get();
    REQUIRE(fixture.Open(PreparedMapDesc("Plain", plain)));
    CHECK(fixture.DirectorTypeOfCurrent() == ObjectTypeIdOf<GameDirector>());
    CHECK(CountingGameInstance::calls == 0);

    // hook이 돌려준 타입도 GameDirector 파생이어야 한다(아니면 InvalidArgument).
    PreparedMap overridden(fixture.allocator);
    overridden.engine = fixture.engine.Get();
    overridden.directorOverride = ObjectTypeIdOf<MapDirectorB>();
    CountingGameInstance::redirectToActor = true;
    CHECK(fixture.Open(PreparedMapDesc("Redirected", overridden)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(fixture.Current() == nullptr && fixture.engine->WorldCount() == 0);
}

// 미룬 요청(프레임 안 OpenWorld — 18.5절): MapDesc 복사에 prepare가 함께 가서 다음 OnEngineTick의
// 열기도 prepare → 예약 → 맵 override Director → 편입이다.
TEST(GameMapPrepare_DeferredRequestPrepares) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    PreparedMap map(fixture.allocator);
    map.engine = fixture.engine.Get();
    map.directorOverride = ObjectTypeIdOf<MapDirectorB>();
    fixture.hooks.request = PreparedMapDesc("Deferred", map);
    fixture.hooks.pending = true;
    REQUIRE(fixture.engine->RunFrame());
    CHECK(fixture.hooks.requested.IsOk());
    CHECK(map.prepares == 1 && map.populates == 1 && map.populateGotPrepared);
    World* world = fixture.Current();
    REQUIRE(world != nullptr);
    CHECK(world->MainLevel() == map.level && world->ReservedMainLevel().IsNull());
    CHECK(fixture.DirectorTypeOfCurrent() == ObjectTypeIdOf<MapDirectorB>());

    // prepare만 있는 미룬 요청은 요청 때 거부한다(현재 World 그대로).
    MapDesc noPopulate = PreparedMapDesc("DeferredNoPopulate", map);
    noPopulate.populate = nullptr;
    fixture.hooks.request = noPopulate;
    fixture.hooks.pending = true;
    REQUIRE(fixture.engine->RunFrame());
    CHECK(fixture.hooks.requested.Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.Current() == world && map.prepares == 1);
}

// 프레임 안 맵 이동: prepare만 엔진 동기 구간 안이다(Docs/Design/WorldStreaming 4.7.2절). Director
// InitGame과 편입 뒤 World 시작은 구간 밖이고, 여는 도중 InitGame이 부른 OpenWorld는 Busy다.
TEST(GameMapPrepare_DeferredPrepareRunsInBlockingSection) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    PreparedMap map(fixture.allocator);
    map.engine = fixture.engine.Get();
    map.directorOverride = ObjectTypeIdOf<BlockingProbeDirector>();
    BlockingProbeDirector::Reset(fixture.engine.Get(), fixture.client.Get());
    map.onPrepare = []() noexcept {
        const Engine& engine = *BlockingProbeDirector::engine;
        BlockingProbeDirector::prepareInFrame = engine.IsInFrame();
        BlockingProbeDirector::prepareAllowed = engine.IsBlockingAllowed();
    };
    fixture.hooks.request = PreparedMapDesc("Travel", map);
    fixture.hooks.pending = true;
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.hooks.requested.IsOk());
    REQUIRE(map.prepares == 1 && BlockingProbeDirector::inits == 1);
    CHECK(BlockingProbeDirector::prepareInFrame && BlockingProbeDirector::prepareAllowed);
    CHECK(BlockingProbeDirector::initInFrame && !BlockingProbeDirector::initAllowed);
    CHECK(BlockingProbeDirector::reopenError == ErrorCode::Busy);
    CHECK(!fixture.engine->IsBlockingAllowed());
    World* world = fixture.Current();
    REQUIRE(world != nullptr);
    CHECK(world->MainLevel() == map.level && world->State() == WorldState::Playing);

    // prepare가 실패해도 구간은 닫힌다.
    map.prepareError = ErrorCode::DependencyFailed;
    fixture.hooks.request = PreparedMapDesc("Broken", map);
    fixture.hooks.pending = true;
    (void)fixture.engine->RunFrame();
    CHECK(map.prepares == 2 && fixture.Current() == nullptr);
    CHECK(!fixture.engine->IsBlockingAllowed());
    BlockingProbeDirector::Reset(nullptr, nullptr);
}

// Director InitGame에서 유효 WorldSettings는 맵의 것(주 예약)이고 그 override가 보인다.
TEST(GameMapPrepare_InitGameSeesMapWorldSettings) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World* start = fixture.Current();
    REQUIRE(start != nullptr);
    PreparedMap map(fixture.allocator);
    map.engine = fixture.engine.Get();
    map.directorOverride = ObjectTypeIdOf<SettingsReadingDirector>();
    REQUIRE(fixture.Open(PreparedMapDesc("Arena", map)));
    CHECK(fixture.DirectorTypeOfCurrent() == ObjectTypeIdOf<SettingsReadingDirector>());
    CHECK(!map.settings.IsNull() && SettingsReadingDirector::seenSettings == map.settings);
    CHECK(SettingsReadingDirector::seenReserved == map.level);
    CHECK(SettingsReadingDirector::seenOverride == ObjectTypeIdOf<SettingsReadingDirector>());
}

// 파생 아닌 override는 Error 한 줄 뒤 InvalidArgument로 열기가 실패하고(다음 순위로 내려가지
// 않는다) 새 World를 정리한다.
TEST(GameMapPrepare_NonDirectorOverrideFails) {
    MapLogs logs;
    Fixture fixture;
    fixture.game.defaultDirectorType = ObjectTypeIdOf<MapDirectorA>();
    REQUIRE(fixture.Start());
    PreparedMap map(fixture.allocator);
    map.engine = fixture.engine.Get();
    map.directorOverride = ObjectTypeIdOf<NotDirectorActor>();
    CHECK(fixture.Open(PreparedMapDesc("Wrong", map)).Error() == ErrorCode::InvalidArgument);
    CHECK(map.prepares == 1 && map.populates == 0);
    CHECK(fixture.Current() == nullptr && fixture.engine->WorldCount() == 0);
    CHECK(logs.Count(LogLevel::Error, "not a GameDirector") == 1);
    CHECK(!ReservationWatcher::reservedAtDeinit);
}

// 실패 정리(18.5절): Director·populate·검사 실패면 PreparedLevel 소멸이 주 예약을 풀고 그다음
// World를 정리한다(Busy 없이 바로 — WorldCount 0). prepare 실패·주 아닌 준비는 populate 전에
// 실패하고, prepare만 있고 populate가 없으면 요청 때 거부해 현재 World가 그대로다.
TEST(GameMapPrepare_FailureCleanup) {
    MapLogs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    const uint32 startDeinits = ReservationWatcher::deinits;

    // Director 실패: InitGame 동안은 예약돼 있었고, World 정리 때는 풀려 있다.
    PreparedMap failing(fixture.allocator);
    failing.engine = fixture.engine.Get();
    failing.directorOverride = ObjectTypeIdOf<FailingInitDirector>();
    CHECK(fixture.Open(PreparedMapDesc("FailInit", failing)).Error() ==
          ErrorCode::DependencyFailed);
    CHECK(FailingInitDirector::reservedDuringInit);
    CHECK(failing.populates == 0);
    CHECK(fixture.Current() == nullptr && fixture.engine->WorldCount() == 0);
    // 시작 World 정리 + 실패한 World 정리다.
    CHECK(ReservationWatcher::deinits == startDeinits + 2);
    CHECK(!ReservationWatcher::reservedAtDeinit);

    // populate 실패.
    PreparedMap map(fixture.allocator);
    map.engine = fixture.engine.Get();
    map.populateError = ErrorCode::DependencyFailed;
    CHECK(fixture.Open(PreparedMapDesc("FailPopulate", map)).Error() ==
          ErrorCode::DependencyFailed);
    CHECK(map.populates == 1 && fixture.engine->WorldCount() == 0);

    // populate가 편입하지 않음: InvalidArgument와 Error 한 줄.
    map.populateError = ErrorCode::None;
    map.adopt = false;
    CHECK(fixture.Open(PreparedMapDesc("NoAdopt", map)).Error() == ErrorCode::InvalidArgument);
    CHECK(map.populates == 2 && fixture.engine->WorldCount() == 0);
    CHECK(logs.Count(LogLevel::Error, "did not adopt the prepared level") == 1);

    // 옮기기만 하고 편입하지 않은 populate(prepared는 비었지만 주 Level이 아님): InvalidArgument.
    map.adopt = true;
    map.discard = true;
    CHECK(fixture.Open(PreparedMapDesc("Discard", map)).Error() == ErrorCode::InvalidArgument);
    CHECK(map.populates == 3 && fixture.engine->WorldCount() == 0);
    CHECK(logs.Count(LogLevel::Error, "did not adopt the prepared level") == 2);
    CHECK(!ReservationWatcher::reservedAtDeinit);
    map.discard = false;

    // 주가 아닌 준비: populate 전에 InvalidArgument.
    map.prepareMain = false;
    CHECK(fixture.Open(PreparedMapDesc("NotMain", map)).Error() == ErrorCode::InvalidArgument);
    CHECK(map.populates == 3 && fixture.engine->WorldCount() == 0);
    CHECK(logs.Count(LogLevel::Error, "did not return a prepared main level") == 1);

    // prepare 실패는 그 오류다.
    map.prepareMain = true;
    map.prepareError = ErrorCode::NotFound;
    CHECK(fixture.Open(PreparedMapDesc("FailPrepare", map)).Error() == ErrorCode::NotFound);
    CHECK(map.populates == 3 && fixture.engine->WorldCount() == 0);
    CHECK(!ReservationWatcher::reservedAtDeinit);

    // 정리 뒤 같은 맵을 다시 열 수 있다.
    map.prepareError = ErrorCode::None;
    REQUIRE(fixture.Open(PreparedMapDesc("Good", map)));
    World* good = fixture.Current();
    REQUIRE(good != nullptr);
    CHECK(good->MainLevel() == map.level && map.populates == 4);

    // prepare만 있고 populate가 없으면 요청 때 거부한다(현재 World 그대로, prepare 안 부름).
    MapDesc noPopulate = PreparedMapDesc("NoPopulate", map);
    noPopulate.populate = nullptr;
    noPopulate.populateContext = nullptr;
    const uint32 prepares = map.prepares;
    CHECK(fixture.Open(noPopulate).Error() == ErrorCode::InvalidArgument);
    CHECK(map.prepares == prepares && fixture.Current() == good);
    CHECK(logs.Count(LogLevel::Error, "has prepare but no populate") == 1);
}

// prepare 없이 populate가 주 Level을 편입하면 그 directorOverride는 쓰이지 않는다: override가
// 있으면 Warning 한 줄이고, null이면 내지 않는다.
TEST(GameMapPrepare_WarnsWhenMainAdoptedWithoutPrepare) {
    MapLogs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    PreparedMap map(fixture.allocator);
    map.engine = fixture.engine.Get();
    map.directorOverride = ObjectTypeIdOf<MapDirectorB>();
    MapDesc late;
    late.name = "Late";
    late.populate = &PrepareInsidePopulate;
    late.populateContext = &map;
    REQUIRE(fixture.Open(late));
    // Director는 맵 편입 전에 정해져 맵 override를 쓰지 않았다.
    CHECK(fixture.DirectorTypeOfCurrent() == ObjectTypeIdOf<GameDirector>());
    World* world = fixture.Current();
    REQUIRE(world != nullptr);
    CHECK(world->MainLevel() == map.level && world->WorldSettingsActor() == map.settings);
    CHECK(logs.Count(LogLevel::Warning, "adopted a main level without prepare") == 1);

    PreparedMap plain(fixture.allocator);
    plain.engine = fixture.engine.Get();
    late.populateContext = &plain;
    REQUIRE(fixture.Open(late));
    CHECK(fixture.Current()->MainLevel() == plain.level);
    CHECK(logs.Count(LogLevel::Warning, "adopted a main level without prepare") == 1);

    // 여는 쪽 지정이 있으면 override는 prepare가 있었어도 쓰이지 않으므로 내지 않는다.
    late.populateContext = &map;
    late.directorType = ObjectTypeIdOf<MapDirectorA>();
    REQUIRE(fixture.Open(late));
    CHECK(fixture.DirectorTypeOfCurrent() == ObjectTypeIdOf<MapDirectorA>());
    CHECK(logs.Count(LogLevel::Warning, "adopted a main level without prepare") == 1);

    // Director를 만들지 않는 World(편집)도 내지 않는다.
    late.directorType = TypeId{};
    late.kind = WorldKind::Editor;
    REQUIRE(fixture.Open(late));
    CHECK(fixture.Current()->MainLevel() == map.level);
    CHECK(logs.Count(LogLevel::Warning, "adopted a main level without prepare") == 1);
}

} // namespace gameplay_map_prepare_tests_file
