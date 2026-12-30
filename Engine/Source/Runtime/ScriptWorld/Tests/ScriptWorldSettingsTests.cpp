#include <Config/Tests/ConfigTestSupport.h>
#include <ConfigTestFixtures/ConfigTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <stdio.h>

// 설정 struct 읽기 시험이다(Docs/Design/ScriptRuntime/21-EI5d.ko.md 25.12절 d5-D3–D5):
// `Settings.Get<T>()`는 링크 때 T가 World 설정 문맥의 설정 struct인지 보고(아니면 묶지 않는다),
// 부를 때 마지막 Sync 값을 VM struct로 복사한다. travel은 새 World의 설정 문맥에 T가 있는지 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_settings_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;
constexpr int64 DefaultScoreLimit = 100;
constexpr int64 DefaultLives = 3;
constexpr int64 SyncedScoreLimit = 250;
constexpr double SyncedSensitivity = 2.5;
constexpr int64 TravelScoreLimit = 400;

// GameplaySettings(ConfigTestFixtures)의 스크립트 노출 멤버다(Name `map`은 배치 밖이라 뺀다).
// DisplaySettings는 기본 설정 문맥에 등록하지 않은 설정 struct다(거부 시험).
constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true },
{ "name": "GameplaySettings", "id": @{GameplaySettings}, "kind": "struct", "constructible": false, "fields": [
  { "name": "Sensitivity", "id": @{GameplaySettings.sensitivity}, "type": "float32", "access": "read" },
  { "name": "ScoreLimit", "id": @{GameplaySettings.scoreLimit}, "type": "int64", "access": "read" },
  { "name": "Title", "id": @{GameplaySettings.title}, "type": "string", "access": "read" },
  { "name": "Lives", "id": @{GameplaySettings.lives}, "type": "int32", "access": "read" } ] },
{ "name": "DisplaySettings", "id": @{DisplaySettings}, "kind": "struct", "constructible": false, "fields": [
  { "name": "FrameCap", "id": @{DisplaySettings.frameCap}, "type": "int32", "access": "read" } ] }
] })";

// 세 프로그램은 같은 선언(manifest와 맞춘다)에 Tick 몸체만 다르다. ReadProgram: Awake는 기본값을,
// Tick은 매번 지금 값을 읽는다.
#define SETTINGS_TEST_DECLARATIONS                                                                 \
    "struct Rules {\n"                                                                             \
    "    var Limit: int = 0;\n"                                                                    \
    "}\n"                                                                                          \
    "\n"                                                                                           \
    "class Keeper : WorldService {\n"                                                              \
    "    var AwakeLimit: int = 0;\n"                                                               \
    "    var Sensitivity: float = 0.0;\n"                                                          \
    "    var Limit: int = 0;\n"                                                                    \
    "    var Title: string = \"\";\n"                                                              \
    "    var Lives: int = 0;\n"                                                                    \
    "\n"

constexpr StringView ReadProgram = SETTINGS_TEST_DECLARATIONS R"(    on Awake() {
        AwakeLimit = Settings.Get<GameplaySettings>().ScoreLimit;
    }

    on Tick() {
        let rules = Settings.Get<GameplaySettings>();
        Sensitivity = float(rules.Sensitivity);
        Limit = rules.ScoreLimit;
        Title = rules.Title;
        Lives = int(rules.Lives);
    }
}
)";

// 이 설정 문맥에 없는 설정 struct다.
constexpr StringView DisplayProgram = SETTINGS_TEST_DECLARATIONS R"(    on Tick() {
        Limit = int(Settings.Get<DisplaySettings>().FrameCap);
    }
}
)";

// Sparks struct는 설정 struct가 아니다.
constexpr StringView ScriptStructProgram = SETTINGS_TEST_DECLARATIONS R"(    on Tick() {
        Limit = Settings.Get<Rules>().Limit;
    }
}
)";

#undef SETTINGS_TEST_DECLARATIONS

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Keeper", "id": "00000000000000000000000000000f01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.AwakeLimit", "id": "00000000000000000000000000000f11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Sensitivity", "id": "00000000000000000000000000000f12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Limit", "id": "00000000000000000000000000000f13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Title", "id": "00000000000000000000000000000f14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Lives", "id": "00000000000000000000000000000f15", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Rules", "id": "00000000000000000000000000000f02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Rules.Limit", "id": "00000000000000000000000000000f21", "aliases": [], "retired": false }
] })json";

constexpr StringView Package =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Keeper"] })";

constexpr Guid AwakeLimitId{0, 0xf11};
constexpr Guid SensitivityId{0, 0xf12};
constexpr Guid LimitId{0, 0xf13};
constexpr Guid TitleId{0, 0xf14};
constexpr Guid LivesId{0, 0xf15};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 설정 문맥·타입·컴파일·session 한 벌이다. 소멸은 Shutdown → EndWorld → World 소멸 → session →
// 타입 → 설정 문맥 순이다(설정 문맥이 첫 멤버라 가장 늦게 없어진다).
struct Fixture {
    explicit Fixture(StringView program = ReadProgram) noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
        prepared = Prepare(program);
    }

    ~Fixture() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare(StringView program) noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules) ||
            !generated::ConfigTestFixtures::RegisterModuleTypes(modules)) {
            return FailWith("register", "World and settings fixture types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), program, "Main.spark", Manifest, Package);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    config::ConfigContext& Settings() noexcept {
        return config.Context();
    }

    // World 하나를 만든다(settings는 그 World가 빌리는 설정 문맥 — null이면 없음).
    UniquePtr<World> Make(uint64 context, config::ConfigContext* settings) noexcept {
        WorldDesc desc;
        desc.name = "Keepers";
        desc.context = {0x53455453ull, context};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.kind = WorldKind::Game;
        desc.outerSubsystems = {&FindSession, &session};
        desc.settings = settings;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    // 설정 문맥이 있는 World를 만들어 시작한다.
    bool Start(uint64 context) noexcept {
        world = Make(context, &Settings());
        if (!world) {
            return FailWith("world", "make");
        }

        if (!world->Initialize() || !world->BeginPlay()) {
            return FailWith("world", "start");
        }

        return true;
    }

    // travel처럼 World를 끝내고(runtime은 남는다) 새 World를 시작한다.
    bool Travel(uint64 context) noexcept {
        if (!world->Shutdown() || !session.EndWorld(*world, ScriptWorldEnd::Travel)) {
            return FailWith("travel", "end");
        }

        world.Reset();
        return Start(context);
    }

    // 링크가 거부되어 World가 초기화되지 않는지 본다.
    bool RefusesLink(config::ConfigContext* settings) noexcept {
        world = Make(1, settings);
        if (!world) {
            return FailWith("world", "make");
        }

        if (world->Initialize()) {
            return FailWith("world", "initialized although the link should fail");
        }

        return session.BoundWorld() == nullptr ? true : FailWith("world", "bound");
    }

    ObjectHandle Keeper() noexcept {
        ScriptWorldSubsystem* subsystem = world->GetSubsystem<ScriptWorldSubsystem>();
        return subsystem != nullptr && subsystem->ServiceCount() == 1 ? subsystem->Service(0)
                                                                      : ObjectHandle{};
    }

    // 값 층 입력 하나를 넣고 Sync한다.
    bool Assign(StringView name, StringView value) noexcept {
        if (!Settings().AddAssignment(config::ConfigLayer::Code, "test", name, value)) {
            return FailWith("assign", name);
        }

        return Settings().Sync() ? true : FailWith("sync", name);
    }

    Result<FieldValue> Read(Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), Keeper(),
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return Result<FieldValue>::Failure(read.Error());
        }

        return Result<FieldValue>::Success(Move(value));
    }

    bool RealIs(Guid id, double expected) noexcept {
        auto read = Read(id);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (read.Value().float64 != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %g", read.Value().float64);
            return FailWith("real", StringView(text));
        }

        return true;
    }

    bool IntIs(Guid id, int64 expected) noexcept {
        auto read = Read(id);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (read.Value().signedInteger != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %lld",
                     static_cast<long long>(read.Value().signedInteger));
            return FailWith("int", StringView(text));
        }

        return true;
    }

    bool TextIs(Guid id, StringView expected) noexcept {
        auto read = Read(id);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        return read.Value().string.View() == expected
                   ? true
                   : FailWith("text", read.Value().string.View());
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk() ? true : FailWith("tick", "failed");
    }

    // Tick이 읽은 값이 expected다.
    bool ReadIs(double sensitivity, int64 limit, StringView title) noexcept {
        return RealIs(SensitivityId, sensitivity) && IntIs(LimitId, limit) &&
               TextIs(TitleId, title) && IntIs(LivesId, DefaultLives);
    }

    rocks::test::config::ConfigFixture config;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<2048> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    bool prepared = false;
};

} // namespace

// 현재 값: Awake·Tick은 기본값을, Sync 전 입력은 아직 읽지 않고, Sync 뒤 Tick은 새 값을 읽는다(네
// 멤버 타입 — float32·int64·string·int32).
TEST(ScriptSettings_GetReadsCurrentValues) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    REQUIRE(fixture.Keeper() != ObjectHandle{});
    CHECK(fixture.IntIs(AwakeLimitId, DefaultScoreLimit));
    REQUIRE(fixture.Tick());
    CHECK(fixture.ReadIs(1.0, DefaultScoreLimit, ""));

    REQUIRE(fixture.Settings().AddAssignment(config::ConfigLayer::Code, "test",
                                             "game.rules.score_limit", "250"));
    REQUIRE(fixture.Tick());
    CHECK(fixture.ReadIs(1.0, DefaultScoreLimit, "")); // Sync 전에는 그대로다

    REQUIRE(fixture.Settings().AddAssignment(config::ConfigLayer::Code, "test",
                                             "game.input.sensitivity", "2.5"));
    REQUIRE(fixture.Assign("game.rules.title", "Arena"));
    REQUIRE(fixture.Tick());
    CHECK(fixture.ReadIs(SyncedSensitivity, SyncedScoreLimit, "Arena"));
    CHECK(logs.Warnings() == 0);
}

// 이 설정 문맥에 없는 설정 struct와 Sparks struct는 묶지 않는다(원인 로그 — World 초기화 실패).
TEST(ScriptSettings_RefusesUnknownStruct) {
    {
        Logs logs;
        Fixture fixture(DisplayProgram);
        REQUIRE(fixture.prepared);
        CHECK(fixture.RefusesLink(&fixture.Settings()));
        CHECK(logs.Contains(
            "'DisplaySettings' is not a settings struct of the World's settings context"));
    }

    {
        Logs logs;
        Fixture fixture(ScriptStructProgram);
        REQUIRE(fixture.prepared);
        CHECK(fixture.RefusesLink(&fixture.Settings()));
        CHECK(logs.Contains("'Rules' is not a settings struct of the World's settings context"));
    }
}

// 설정 문맥이 없는 World는 `Settings.Get`을 쓰는 모듈을 묶지 않는다.
TEST(ScriptSettings_NoSettingsRefusesLink) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    CHECK(fixture.RefusesLink(nullptr));
    CHECK(logs.Contains("the World has no settings context"));
}

// travel 뒤 같은 설정 문맥의 새 World에서 지금 값을 읽고 그 뒤 바뀜도 읽는다(같은 runtime — 묶음
// 그대로).
TEST(ScriptSettings_TravelKeepsBinding) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    REQUIRE(fixture.Assign("game.rules.score_limit", "250"));
    REQUIRE(fixture.Travel(2));
    CHECK(fixture.IntIs(AwakeLimitId, SyncedScoreLimit));
    REQUIRE(fixture.Assign("game.rules.score_limit", "400"));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(LimitId, TravelScoreLimit));
    CHECK(logs.Warnings() == 0);
}

} // namespace script_world_settings_tests_file
