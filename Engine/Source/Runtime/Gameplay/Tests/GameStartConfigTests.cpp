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
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/GameplayClassesSettings.generated.h>
#include <Gameplay/GameplayClassesSettings.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <HostConfig/HostSettings.h>
#include <LevelAssets/MapsSettings.generated.h>
#include <LevelAssets/MapsSettings.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <string.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 게임 시작 설명 시험이다(Docs/Design/EngineRuntime 40장 SP-GM1): 설정의 클래스 이름 칸(타입 도구
// 이름·TypeId 텍스트·none)을 GameInstanceClient가 Engine 시작 때 엔진 TypeRegistry로 해석하고
// (ERD133), 해석하지 못하면 엔진 초기화가 실패한다(ERD134). 호스트 설정 부트가 게임 시작 섹션
// ("Maps"·"DefaultClasses")을 안다.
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

} // namespace gameplay_game_start_config_tests_file
