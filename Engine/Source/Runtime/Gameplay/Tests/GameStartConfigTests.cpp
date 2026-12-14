#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameInstanceSubsystemCatalog.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayClassesSettings.generated.h>
#include <Gameplay/GameplayClassesSettings.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayerSubsystemCatalog.h>
#include <HostConfig/HostSettings.h>
#include <LevelAssets/MapsSettings.generated.h>
#include <LevelAssets/MapsSettings.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>
#include <string.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 게임 시작 설명 시험이다(Docs/Design/EngineRuntime 40장 SP-GM1): 설정의 클래스 이름 칸(타입 도구
// 이름·TypeId 텍스트·none)을 GameInstanceClient가 Engine 시작 때 엔진 TypeRegistry로 해석하고
// (ERD133), 해석하지 못하면 엔진 초기화가 실패한다(ERD134). 호스트 설정 부트가 게임 시작 섹션
// ("Maps"·"DefaultClasses")을 안다. 엔진 모듈이 World Subsystem을 catalog에 올리고
// moduleSubsystems로 시작한 게임이 그것을 모은다(ERD135).
using namespace rocks;
namespace gameplay_game_start_config_tests_file {

namespace {

class StartGame final : public GameInstance {
    ROCKS_NATIVE_TYPE(StartGame, GameInstance, 0x47535443a1b20001ull, 0x5d1e70c4b98a3f21ull)

public:
    explicit StartGame(Allocator& allocator) noexcept : GameInstance(allocator) {
    }
};

class StartPlayer final : public LocalPlayer {
    ROCKS_NATIVE_TYPE(StartPlayer, LocalPlayer, 0x47535443a1b20002ull, 0x6e2f81d5ca9b4032ull)

public:
    explicit StartPlayer(Allocator& allocator) noexcept : LocalPlayer(allocator) {
    }
};

class StartDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(StartDirector, GameDirector, 0x47535443a1b20003ull, 0x7f3092e6dbac5143ull)

public:
    explicit StartDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
    }
};

class OfferedGameSubsystem final : public GameInstanceSubsystem {};

class OfferedPlayerSubsystem final : public LocalPlayerSubsystem {};

class OfferedWorldSubsystem final : public WorldSubsystem {};

// 목록 어디에도 없는 Subsystem에 필수로 기대는 World Subsystem이다.
class UnlistedWorldSubsystem final : public WorldSubsystem {};

class NeedyWorldSubsystem final : public WorldSubsystem {};

class LateWorldSubsystem final : public WorldSubsystem {};

class NeedyGameSubsystem final : public GameInstanceSubsystem {};

class NeedyPlayerSubsystem final : public LocalPlayerSubsystem {};

Result<void> RegisterStartTypes(TypeRegistry& types) noexcept {
    auto game = RegisterNativeClass<StartGame>(types);
    if (!game) {
        return Result<void>::Failure(game.Error());
    }

    auto player = RegisterNativeClass<StartPlayer>(types);
    if (!player) {
        return Result<void>::Failure(player.Error());
    }

    auto director = RegisterNativeClass<StartDirector>(types);
    return director ? Result<void>::Success() : Result<void>::Failure(director.Error());
}

// TypeId 텍스트(36자 Guid 표기)다.
String IdText(Allocator& allocator, TypeId type) noexcept {
    auto text = TryFormat(allocator, "{}", type);
    CHECK(text);
    return text ? Move(text.Value()) : String(allocator);
}

// Error 로그의 렌더된 문구를 모은다.
class StartLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 8;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Error && count < MaxRecords) {
            const usize bytes = event.message.ByteCount() < TextBytes - 1
                                    ? event.message.ByteCount()
                                    : TextBytes - 1;
            memcpy(messages[count], event.message.Data(), bytes);
            messages[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    char messages[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다.
struct StartLogs {
    StartLogs() noexcept : logs(allocator, MakeConfig()) {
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

    // 모은 Error 문구 중 parts를 모두 담은 것이 있는지다.
    bool AnyErrorHas(StringView first, StringView second, StringView third) noexcept {
        (void)logs.Pump();
        for (uint32 index = 0; index < capture.count; ++index) {
            const StringView message(capture.messages[index]);
            if (message.Contains(first, StringComparison::CaseSensitive) &&
                message.Contains(second, StringComparison::CaseSensitive) &&
                message.Contains(third, StringComparison::CaseSensitive)) {
                return true;
            }
        }

        return false;
    }

    SystemAllocator allocator;
    StartLogCapture capture;
    LogSystem logs;
};

// 게임 엔진 하나다(설정 game을 고친 뒤 Start).
struct StartFixture {
    StartFixture() noexcept {
        game.timeStep = {1.0 / 60.0, 0.25, 8};
        game.defaultMap.name = "Arena";
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
        config.registerTypes = &RegisterStartTypes;
    }

    ~StartFixture() {
        if (engine && engine->State() == EngineState::Running) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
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

    // handle 객체의 클래스다(없으면 빈 값).
    TypeId TypeOf(ObjectHandle handle) noexcept {
        ObjectRegistry& objects = engine->Objects();
        auto lease = objects.AcquireType(objects.OwnerAccess(), handle);
        return lease ? lease.Value().Id() : TypeId{};
    }

    TypeId FirstPlayerType() noexcept {
        auto player = client->WithInstance(
            [](GameInstance& instance) noexcept { return instance.LocalPlayerAt(0); });
        return player ? TypeOf(player.Value()) : TypeId{};
    }

    // 현재 게임 World의 GameState가 기록한 Director 클래스다(없으면 빈 값).
    TypeId DirectorType() noexcept {
        auto type = client->WithInstance([](GameInstance& instance) noexcept {
            World* world = instance.CurrentWorld();
            GameplayWorldSubsystem* gameplay =
                world != nullptr ? world->GetSubsystem<GameplayWorldSubsystem>() : nullptr;
            if (gameplay == nullptr || gameplay->GameStateHandle().IsNull()) {
                return TypeId{};
            }

            auto director =
                world->With<GameState>(gameplay->GameStateHandle(), [](GameState& state) noexcept {
                    return state.DirectorType();
                });
            return director ? director.Value() : TypeId{};
        });
        return type ? type.Value() : TypeId{};
    }

    HostServices& Services() noexcept {
        return engine->Modules()->Services();
    }

    // 현재 게임 World에 T가 있는지다.
    template <class T>
    bool WorldHas() noexcept {
        auto found = client->WithInstance([](GameInstance& instance) noexcept {
            World* world = instance.CurrentWorld();
            return world != nullptr && world->GetSubsystem<T>() != nullptr;
        });
        return found && found.Value();
    }

    template <class T>
    bool InstanceHas() noexcept {
        auto found = client->WithInstance(
            [](GameInstance& instance) noexcept { return instance.GetSubsystem<T>() != nullptr; });
        return found && found.Value();
    }

    template <class T>
    bool FirstPlayerHas() noexcept {
        auto found = client->WithInstance([](GameInstance& instance) noexcept {
            auto inner = instance.WithLocalPlayer(
                instance.LocalPlayerAt(0),
                [](LocalPlayer& player) noexcept { return player.GetSubsystem<T>() != nullptr; });
            return inner && inner.Value();
        });
        return found && found.Value();
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

// 작업 디렉터리 아래 시험 전용 엔진 폴더(<root>/Engine/Config)다. 소멸 때 지운다.
struct StartEngineTree {
    static constexpr usize PathBytes = 256;

    StartEngineTree() noexcept {
        FixedStringBuilder text{Span<char>(root)};
        ready = text.TryAppendFormat("rocks-gamestart-{}-{}", platform::CurrentProcessId(),
                                     platform::MonotonicTicks())
                    .IsOk();
        rootBytes = text.ByteCount();
        FixedStringBuilder engine{Span<char>(engineDir)};
        ready = ready && engine.TryAppendFormat("{}/Engine", StringView(root, rootBytes));
        engineBytes = engine.ByteCount();
        char config[PathBytes];
        FixedStringBuilder configText{Span<char>(config)};
        ready = ready &&
                configText.TryAppendFormat("{}/Config", StringView(engineDir, engineBytes)) &&
                platform::MakeDirectoryTree(platform::PhysicalFileSystem(), config,
                                            configText.ByteCount());
    }

    ~StartEngineTree() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
    }

    StartEngineTree(const StartEngineTree&) = delete;
    StartEngineTree& operator=(const StartEngineTree&) = delete;

    // <root>/Engine/Config/Engine.json5에 text를 쓴다.
    bool WriteEngineFile(StringView text) const noexcept {
        char path[PathBytes];
        FixedStringBuilder pathText{Span<char>(path)};
        if (!pathText.TryAppendFormat("{}/Config/Engine.json5",
                                      StringView(engineDir, engineBytes))) {
            return false;
        }

        platform::File file;
        return file.Open(path, platform::FileOpenMode::CreateAlways) &&
               file.WriteAll(text.Data(), text.ByteCount()).status && file.Close();
    }

    StringView EngineDir() const noexcept {
        return StringView(engineDir, engineBytes);
    }

    char root[128]{};
    usize rootBytes = 0;
    char engineDir[160]{};
    usize engineBytes = 0;
    bool ready = false;
};

// 엔진 모듈이 World catalog에 올리는 World Subsystem 이름이다(40.3절 표의 "넣음").
constexpr const char* EngineOfferedWorldSubsystems[] = {"Physics",
                                                        "BodyMaterialResolver",
                                                        "RenderScene",
                                                        "Audio",
                                                        "ComponentAssetLoader",
                                                        "Navigation",
                                                        "LineBatch",
                                                        "AiSystem",
                                                        "AiPerceptionSystem",
                                                        "LevelLoader",
                                                        "Prefab"};

template <class Types>
uint32 CountName(const Types& types, StringView name) noexcept {
    uint32 count = 0;
    for (const auto& type : types) {
        count += StringView(type.name) == name ? 1 : 0;
    }

    return count;
}

template <class Base>
bool SameNames(Span<const SubsystemType<Base>> left,
               Span<const SubsystemType<Base>> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (StringView(left[index].name) != StringView(right[index].name)) {
            return false;
        }
    }

    return true;
}

// 서비스 표에서 World catalog를 잠시 뗐다가 소멸 때 다시 올린다(시험 중단에도 되돌린다).
struct DetachedWorldCatalog {
    explicit DetachedWorldCatalog(HostServices& table) noexcept
        : services(table), catalog(table.Find<WorldSubsystemCatalog>()) {
        detached = catalog != nullptr && services.Unregister(*catalog);
    }

    ~DetachedWorldCatalog() {
        if (detached) {
            CHECK(services.Register(*catalog));
        }
    }

    DetachedWorldCatalog(const DetachedWorldCatalog&) = delete;
    DetachedWorldCatalog& operator=(const DetachedWorldCatalog&) = delete;

    HostServices& services;
    WorldSubsystemCatalog* catalog;
    bool detached = false;
};

bool HasName(const Array<WorldSubsystemType>& types, StringView name) noexcept {
    for (const WorldSubsystemType& type : types) {
        if (StringView(type.name) == name) {
            return true;
        }
    }

    return false;
}

// 시험 owner가 세 catalog에 올리는 설명이다.
const GameInstanceSubsystemType OfferedGameTypes[] = {
    MakeSubsystemType<GameInstanceSubsystem, OfferedGameSubsystem>("OfferedGame")};
const LocalPlayerSubsystemType OfferedPlayerTypes[] = {
    MakeSubsystemType<LocalPlayerSubsystem, OfferedPlayerSubsystem>("OfferedPlayer")};
const WorldSubsystemType OfferedWorldTypes[] = {
    MakeSubsystemType<WorldSubsystem, OfferedWorldSubsystem>("OfferedWorld")};

// 실행 중인 엔진(host)의 catalog에 시험 owner "StartTests"로 세 설명을 올린다(소멸 때 뺀다).
struct TestOffers {
    explicit TestOffers(StartFixture& host) noexcept {
        HostServices& services = host.Services();
        ready = games.Offer(services.Find<GameInstanceSubsystemCatalog>(), "StartTests",
                            Span<const GameInstanceSubsystemType>(OfferedGameTypes)) &&
                players.Offer(services.Find<LocalPlayerSubsystemCatalog>(), "StartTests",
                              Span<const LocalPlayerSubsystemType>(OfferedPlayerTypes)) &&
                worlds.Offer(services.Find<WorldSubsystemCatalog>(), "StartTests",
                             Span<const WorldSubsystemType>(OfferedWorldTypes));
    }

    SubsystemCatalogOffer<GameInstanceSubsystemCatalog> games;
    SubsystemCatalogOffer<LocalPlayerSubsystemCatalog> players;
    SubsystemCatalogOffer<WorldSubsystemCatalog> worlds;
    bool ready = false;
};

} // namespace

// 이름 칸(TypeId 텍스트)으로 GameInstance·LocalPlayer·Director 클래스가 정해지고, 기본 클래스의
// 도구 이름·none은 기본 클래스다. 세 클래스 각각 TypeId 칸과 이름 칸이 함께 차면(이름 칸이
// none이어도) InvalidArgument로 시작이 실패하고 GameInstance가 남지 않는다.
TEST(GameStart_ResolvesClassNames) {
    {
        StartFixture fixture;
        const String game = IdText(fixture.allocator, ObjectTypeIdOf<StartGame>());
        const String player = IdText(fixture.allocator, ObjectTypeIdOf<StartPlayer>());
        const String director = IdText(fixture.allocator, ObjectTypeIdOf<StartDirector>());
        fixture.game.gameInstanceClass = game.View();
        fixture.game.localPlayerClass = player.View();
        fixture.game.defaultDirectorClass = director.View();
        REQUIRE(fixture.Start());
        CHECK(fixture.TypeOf(fixture.client->Instance()) == ObjectTypeIdOf<StartGame>());
        CHECK(fixture.FirstPlayerType() == ObjectTypeIdOf<StartPlayer>());
        CHECK(fixture.DirectorType() == ObjectTypeIdOf<StartDirector>());
    }

    {
        StartFixture fixture;
        fixture.game.gameInstanceClass = "GameInstance";
        fixture.game.localPlayerClass = "none";
        fixture.game.defaultDirectorClass = "gamedirector";
        REQUIRE(fixture.Start());
        CHECK(fixture.TypeOf(fixture.client->Instance()) == ObjectTypeIdOf<GameInstance>());
        CHECK(fixture.FirstPlayerType() == ObjectTypeIdOf<LocalPlayer>());
        CHECK(fixture.DirectorType() == ObjectTypeIdOf<GameDirector>());
    }

    const struct {
        StringView field;
        StringView name;
    } both[] = {{"gameInstance", "GameInstance"},
                {"localPlayer", "LocalPlayer"},
                {"defaultDirector", "none"}};
    for (const auto& item : both) {
        StartLogs logs;
        LogInstallScope installed(logs.logs);
        StartFixture fixture;
        if (item.field == StringView("gameInstance")) {
            fixture.game.gameInstanceType = ObjectTypeIdOf<StartGame>();
            fixture.game.gameInstanceClass = item.name;
        } else if (item.field == StringView("localPlayer")) {
            fixture.game.localPlayerType = ObjectTypeIdOf<StartPlayer>();
            fixture.game.localPlayerClass = item.name;
        } else {
            fixture.game.defaultDirectorType = ObjectTypeIdOf<StartDirector>();
            fixture.game.defaultDirectorClass = item.name;
        }

        CHECK(fixture.Start().Error() == ErrorCode::InvalidArgument);
        CHECK(fixture.engine->State() == EngineState::Failed);
        CHECK(fixture.client->Instance().IsNull());
        CHECK(logs.AnyErrorHas("sets both", item.field, item.name));
    }
}

// 해석하지 못한 이름은 시작 실패다(기본 클래스로 대신하지 않는다 — ERD134): 미등록 NotFound, Base
// 밖 클래스·이름 형식 아님 InvalidArgument. Error 로그가 칸·값·이유를 담고 GameInstance가 남지
// 않는다.
TEST(GameStart_UnresolvedClassFailsStart) {
    SystemAllocator allocator;
    const String wrongBase = IdText(allocator, ObjectTypeIdOf<StartGame>());
    const struct {
        StringView gameInstance;
        StringView localPlayer;
        StringView director;
        ErrorCode error;
        StringView field;
        StringView value;
        StringView reason;
    } cases[] = {
        {"NoSuchGame",
         {},
         {},
         ErrorCode::NotFound,
         "gameInstance",
         "NoSuchGame",
         "no such class is registered"},
        {{},
         wrongBase.View(),
         {},
         ErrorCode::InvalidArgument,
         "localPlayer",
         wrongBase.View(),
         "not derived from the expected base class"},
        {{},
         {},
         "Not A Name",
         ErrorCode::InvalidArgument,
         "defaultDirector",
         "Not A Name",
         "not a type tool name or TypeId"},
        {{},
         {},
         "LocalPlayer",
         ErrorCode::InvalidArgument,
         "defaultDirector",
         "LocalPlayer",
         "not derived from the expected base class"},
    };
    for (const auto& item : cases) {
        StartLogs logs;
        LogInstallScope installed(logs.logs);
        StartFixture fixture;
        fixture.game.gameInstanceClass = item.gameInstance;
        fixture.game.localPlayerClass = item.localPlayer;
        fixture.game.defaultDirectorClass = item.director;
        CHECK(fixture.Start().Error() == item.error);
        CHECK(fixture.engine->State() == EngineState::Failed);
        CHECK(fixture.client->Instance().IsNull());
        CHECK(logs.AnyErrorHas(item.field, item.value, item.reason));
    }
}

// 시험 모듈 로더 전체(Gameplay·LevelAssets 포함)로 부팅한 호스트 설정이 엔진 층 Engine.json5의
// "Maps"·"DefaultClasses" 섹션을 안다(UnknownSection 없음 — Gameplay RegisterSettings의 타입
// closure 등록 경로, 40장 GM1a). 값이 그대로 읽힌다.
TEST(GameStart_HostSettingsReadsGameSections) {
    StartEngineTree tree;
    REQUIRE(tree.ready);
    REQUIRE(tree.WriteEngineFile(R"({
        "Maps": {
            "gameDefaultMap": "/Game/Maps/Arena",
            "serverDefaultMap": "/Game/Maps/ServerArena",
            "globalDefaultDirector": "ArenaDirector",
            "globalDefaultServerDirector": "ServerDirector",
            "gameInstanceClass": "ArenaGame"
        },
        "DefaultClasses": { "localPlayerClass": "ArenaPlayer" }
    })"));

    SystemAllocator allocator;
    HostSettings settings(allocator);
    HostSettingsOptions options;
    options.modules = &test::ProcessModules();
    options.engineDir = tree.EngineDir();
    REQUIRE(settings.Initialize(options));
    REQUIRE(settings.LoadFiles());
    REQUIRE(settings.CompleteStartup());

    config::ConfigContext& context = settings.Context();
    const auto& maps = context.Get<MapsSettings>();
    CHECK(maps.gameDefaultMap.View() == StringView("/Game/Maps/Arena"));
    CHECK(maps.serverDefaultMap.View() == StringView("/Game/Maps/ServerArena"));
    CHECK(maps.globalDefaultDirector.View() == StringView("ArenaDirector"));
    CHECK(maps.globalDefaultServerDirector.View() == StringView("ServerDirector"));
    CHECK(maps.gameInstanceClass.View() == StringView("ArenaGame"));
    const auto& classes = context.Get<GameplayClassesSettings>();
    CHECK(classes.localPlayerClass.View() == StringView("ArenaPlayer"));
}

// 시험 모듈 로더의 엔진 묶음이 시작하면 World catalog에 엔진 모듈의 World Subsystem 열한 개가 있고
// Script는 없다(호스트 연결이 필요해 올리지 않는다 — 40.3절 표).
TEST(GameStart_EngineModulesOfferWorldSubsystems) {
    StartFixture fixture;
    REQUIRE(fixture.Start());
    const WorldSubsystemCatalog* catalog = fixture.Services().Find<WorldSubsystemCatalog>();
    REQUIRE(catalog != nullptr);
    CHECK(fixture.Services().Find<GameInstanceSubsystemCatalog>() != nullptr);
    CHECK(fixture.Services().Find<LocalPlayerSubsystemCatalog>() != nullptr);
    Array<WorldSubsystemType> types(fixture.allocator);
    REQUIRE(catalog->Collect(types));
    for (const char* name : EngineOfferedWorldSubsystems) {
        CHECK(HasName(types, name));
    }

    CHECK(!HasName(types, "Script"));
    CHECK(catalog->OwnerOf(SubsystemKeyOf<PhysicsWorldSubsystem>()) == StringView("Physics"));
}

// moduleSubsystems로 시작하면 게임 World에 엔진 모듈·시험 owner의 World Subsystem이 있고, 시험
// owner가 올린 GameInstance·LocalPlayer Subsystem이 초기화된다. 두 Engine이 같은 catalog에서 각자
// 같은 목록을 얻는다. 끄면(기본) 설정 목록만이다.
TEST(GameStart_ModuleSubsystemsCollected) {
    StartFixture host;
    REQUIRE(host.Start());
    TestOffers offers(host);
    REQUIRE(offers.ready);
    {
        StartFixture first;
        first.game.moduleSubsystems = true;
        REQUIRE(first.Start());
        StartFixture second;
        second.game.moduleSubsystems = true;
        REQUIRE(second.Start());
        StartFixture* const fixtures[] = {&first, &second};
        for (StartFixture* fixture : fixtures) {
            CHECK(fixture->WorldHas<PhysicsWorldSubsystem>());
            CHECK(fixture->WorldHas<OfferedWorldSubsystem>());
            CHECK(fixture->WorldHas<GameplayWorldSubsystem>());
            CHECK(fixture->InstanceHas<OfferedGameSubsystem>());
            CHECK(fixture->FirstPlayerHas<OfferedPlayerSubsystem>());
            const Span<const WorldSubsystemType> worlds = fixture->client->WorldSubsystemTypes();
            for (const char* name : EngineOfferedWorldSubsystems) {
                CHECK(CountName(worlds, name) == 1);
            }

            CHECK(CountName(worlds, "OfferedWorld") == 1);
            CHECK(CountName(worlds, GameplayWorldSubsystem::Type().name) == 1);
            CHECK(CountName(fixture->client->InstanceSubsystemTypes(), "OfferedGame") == 1);
            CHECK(CountName(fixture->client->LocalPlayerSubsystemTypes(), "OfferedPlayer") == 1);
        }

        CHECK(SameNames(first.client->WorldSubsystemTypes(), second.client->WorldSubsystemTypes()));
        CHECK(SameNames(first.client->InstanceSubsystemTypes(),
                        second.client->InstanceSubsystemTypes()));
        CHECK(SameNames(first.client->LocalPlayerSubsystemTypes(),
                        second.client->LocalPlayerSubsystemTypes()));

        // 시작 뒤 catalog에 더한 항목은 이미 시작한 Engine 목록에 없고 새 Engine 목록에만 있다.
        static const WorldSubsystemType late[] = {
            MakeSubsystemType<WorldSubsystem, LateWorldSubsystem>("LateWorld")};
        SubsystemCatalogOffer<WorldSubsystemCatalog> lateOffer;
        REQUIRE(lateOffer.Offer(host.Services().Find<WorldSubsystemCatalog>(), "LateTests",
                                Span<const WorldSubsystemType>(late)));
        CHECK(CountName(first.client->WorldSubsystemTypes(), "LateWorld") == 0);
        StartFixture third;
        third.game.moduleSubsystems = true;
        REQUIRE(third.Start());
        CHECK(CountName(third.client->WorldSubsystemTypes(), "LateWorld") == 1);
        CHECK(third.WorldHas<LateWorldSubsystem>());
    }

    CHECK(CountName(host.client->WorldSubsystemTypes(), "Physics") == 0);

    CHECK(!host.WorldHas<PhysicsWorldSubsystem>());
    CHECK(!host.WorldHas<OfferedWorldSubsystem>());
    CHECK(!host.InstanceHas<OfferedGameSubsystem>());
    CHECK(!host.FirstPlayerHas<OfferedPlayerSubsystem>());
}

// moduleSubsystems 시작 실패(각각 Error 로그): catalog가 없는 서비스 표 NotFound, 설정 목록과
// catalog의 키 중복 InvalidArgument, catalog 항목의 필수 의존이 합친 목록에 없음 InvalidArgument.
TEST(GameStart_ModuleSubsystemsRejected) {
    StartFixture host;
    REQUIRE(host.Start());
    {
        StartLogs logs;
        LogInstallScope installed(logs.logs);
        DetachedWorldCatalog detached(host.Services());
        REQUIRE(detached.detached);
        StartFixture missing;
        missing.game.moduleSubsystems = true;
        CHECK(missing.Start().Error() == ErrorCode::NotFound);
        CHECK(missing.client->Instance().IsNull());
        CHECK(logs.AnyErrorHas("moduleSubsystems", "World", "catalog"));
    }

    {
        StartLogs logs;
        LogInstallScope installed(logs.logs);
        static const WorldSubsystemType listed[] = {PhysicsWorldSubsystem::Type()};
        StartFixture overlap;
        overlap.game.moduleSubsystems = true;
        overlap.game.worldSubsystems = Span<const WorldSubsystemType>(listed);
        CHECK(overlap.Start().Error() == ErrorCode::InvalidArgument);
        CHECK(overlap.client->Instance().IsNull());
        CHECK(logs.AnyErrorHas("World subsystem Physics", "GameInstanceConfig", "module Physics"));
    }

    {
        StartLogs logs;
        LogInstallScope installed(logs.logs);
        static const SubsystemKey needs[] = {SubsystemKeyOf<UnlistedWorldSubsystem>()};
        static const WorldSubsystemType needy[] = {
            MakeSubsystemType<WorldSubsystem, NeedyWorldSubsystem>(
                "Needy", Span<const SubsystemKey>(needs))};
        SubsystemCatalogOffer<WorldSubsystemCatalog> offer;
        REQUIRE(offer.Offer(host.Services().Find<WorldSubsystemCatalog>(), "NeedyTests",
                            Span<const WorldSubsystemType>(needy)));
        StartFixture dependent;
        dependent.game.moduleSubsystems = true;
        CHECK(dependent.Start().Error() == ErrorCode::InvalidArgument);
        CHECK(dependent.client->Instance().IsNull());
        CHECK(logs.AnyErrorHas("World subsystem Needy", "module NeedyTests", "requires"));
    }

    {
        StartLogs logs;
        LogInstallScope installed(logs.logs);
        static const SubsystemKey needs[] = {SubsystemKeyOf<UnlistedWorldSubsystem>()};
        static const GameInstanceSubsystemType needy[] = {
            MakeSubsystemType<GameInstanceSubsystem, NeedyGameSubsystem>(
                "NeedyGame", Span<const SubsystemKey>(needs))};
        SubsystemCatalogOffer<GameInstanceSubsystemCatalog> offer;
        REQUIRE(offer.Offer(host.Services().Find<GameInstanceSubsystemCatalog>(), "NeedyTests",
                            Span<const GameInstanceSubsystemType>(needy)));
        StartFixture dependent;
        dependent.game.moduleSubsystems = true;
        CHECK(dependent.Start().Error() == ErrorCode::InvalidArgument);
        CHECK(dependent.client->Instance().IsNull());
        CHECK(
            logs.AnyErrorHas("GameInstance subsystem NeedyGame", "module NeedyTests", "requires"));
    }

    {
        StartLogs logs;
        LogInstallScope installed(logs.logs);
        static const SubsystemKey needs[] = {SubsystemKeyOf<UnlistedWorldSubsystem>()};
        static const LocalPlayerSubsystemType needy[] = {
            MakeSubsystemType<LocalPlayerSubsystem, NeedyPlayerSubsystem>(
                "NeedyPlayer", Span<const SubsystemKey>(needs))};
        SubsystemCatalogOffer<LocalPlayerSubsystemCatalog> offer;
        REQUIRE(offer.Offer(host.Services().Find<LocalPlayerSubsystemCatalog>(), "NeedyTests",
                            Span<const LocalPlayerSubsystemType>(needy)));
        StartFixture dependent;
        dependent.game.moduleSubsystems = true;
        CHECK(dependent.Start().Error() == ErrorCode::InvalidArgument);
        CHECK(dependent.client->Instance().IsNull());
        CHECK(
            logs.AnyErrorHas("LocalPlayer subsystem NeedyPlayer", "module NeedyTests", "requires"));
    }
}

// 엔진 묶음을 내렸다 다시 시작하면(마지막 Engine 종료 → 새 Engine) catalog가 다시 채워지고 새
// OnEngineStart가 같은 World 목록(이름 순서까지)을 모은다. 멈춘 동안 catalog 서비스가 없다.
TEST(GameStart_ModuleSubsystemsAfterRestart) {
    constexpr int Rounds = 2;
    SystemAllocator allocator;
    Array<WorldSubsystemType> firstRound(allocator);
    for (int round = 0; round < Rounds; ++round) {
        StartFixture fixture;
        fixture.game.moduleSubsystems = true;
        REQUIRE(fixture.Start());
        CHECK(fixture.WorldHas<PhysicsWorldSubsystem>());
        const Span<const WorldSubsystemType> worlds = fixture.client->WorldSubsystemTypes();
        for (const char* name : EngineOfferedWorldSubsystems) {
            CHECK(CountName(worlds, name) == 1);
        }

        if (round == 0) {
            REQUIRE(firstRound.TryAppend(worlds));
        } else {
            CHECK(SameNames(Span<const WorldSubsystemType>(firstRound.Data(), firstRound.Size()),
                            worlds));
        }

        const WorldSubsystemCatalog* catalog = fixture.Services().Find<WorldSubsystemCatalog>();
        REQUIRE(catalog != nullptr);
        CHECK(catalog->OwnerOf(SubsystemKeyOf<PhysicsWorldSubsystem>()) == StringView("Physics"));
        REQUIRE(fixture.engine->Shutdown());
        CHECK(fixture.Services().Find<WorldSubsystemCatalog>() == nullptr);
    }
}

} // namespace gameplay_game_start_config_tests_file
