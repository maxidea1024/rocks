#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <ScriptGame/ScriptProgramHost.h>
#include <ScriptGame/Tests/ScriptProgramFolder.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <SparksVm/BytecodeFile.h>
#include <TestSupport/Test.h>
#include <World/Subsystem.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <stdio.h>

// ScriptGameSubsystem 시험이다(Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 e-D1·e-D5–e-D9,
// EI6e3b): 실제 Engine과 GameInstance(World Subsystem은 ScriptWorldSubsystem)로 돈다. 프로그램은
// 시험 폴더(`rocks-script-game-<tag>-<pid>`)에 실제 컴파일러 모듈과 목록을 써서
// `script.program_file` 로 가리킨다. 기본 경로의 빈 프로그램, 설정한 목록 없음·깨진 목록의 초기화
// 실패, travel을 넘는 session, ReloadProgram 적용과 세대 놓기, 섞인 읽기 거부를 본다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_game_subsystem_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "GameDirector", "id": @{GameDirector}, "kind": "object", "base": "Actor", "scriptExtensible": true }
] })";

// Tick마다 Trace에 Step을 더한다(revision 둘 — reload가 본문을 바꾼다).
constexpr StringView FirstProgram = R"(class Walker : Actor {
    var Trace: int = 0;

    on Tick() {
        Trace = Trace + 1;
    }
}
)";

constexpr StringView SecondProgram = R"(class Walker : Actor {
    var Trace: int = 0;

    on Tick() {
        Trace = Trace + 10;
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000b01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Trace", "id": "00000000000000000000000000000b11", "aliases": [], "retired": false }
] })json";

constexpr StringView ThirdProgram = R"(class Walker : Actor {
    var Trace: int = 0;

    on Tick() {
        Trace = Trace + 100;
    }
}
)";

// 두 번째 모듈이다(Tick마다 Count를 센다 — 바뀌지 않은 채 reload를 넘는 모듈).
constexpr StringView ExtraProgram = R"(open class Hopper : Actor {
    var Count: int = 0;

    on Tick() {
        Count = Count + 1;
    }
}
)";

// 설정이 고르는 Director다: Arena는 다른 모듈의 Sparks 기반을 거쳐 GameDirector를 잇는다.
constexpr StringView RulesProgram = R"(open class Rules : GameDirector {
}

class Walker : Actor {
}
)";

constexpr StringView ArenaProgram = R"(import Main;

class Arena : Rules {
    var Trace: int = 0;

    on Tick() {
        Trace = Trace + 1;
    }
}
)";

constexpr StringView DirectorManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Rules", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000b01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Extra.Arena", "id": "00000000000000000000000000000d02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Extra.Arena.Trace", "id": "00000000000000000000000000000d21", "aliases": [], "retired": false }
] })json";

constexpr TypeId ArenaType{0, 0xd02};
constexpr Guid ArenaTraceId{0, 0xd21};

// Walker가 다른 모듈 Hopper를 상속하게 바뀐 revision이다: 표 앞 Main이 표 뒤 Extra의 타입을 쓰게
// 되어 reload가 순서 바뀜으로 거부한다.
constexpr StringView InheritingProgram = R"(import Extra;

class Walker : Hopper {
    var Trace: int = 0;
}
)";

constexpr StringView PairManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000b01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Trace", "id": "00000000000000000000000000000b11", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Extra.Hopper", "id": "00000000000000000000000000000b02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Extra.Hopper.Count", "id": "00000000000000000000000000000b21", "aliases": [], "retired": false }
] })json";

constexpr TypeId WalkerType{0, 0xb01};
constexpr Guid WalkerTraceId{0, 0xb11};
constexpr TypeId HopperType{0, 0xb02};
constexpr Guid HopperCountId{0, 0xb21};

// ScriptWorldSubsystem 뒤에서 초기화가 실패할 수 있는 World Subsystem이다(failWorldInit).
bool failWorldInit = false;

class FailingWorldSubsystem final : public WorldSubsystem {
public:
    Result<void> Initialize(World&) noexcept override {
        return failWorldInit ? Result<void>::Failure(ErrorCode::DependencyFailed)
                             : Result<void>::Success();
    }
};

const WorldSubsystemType ScriptWorldOnly[] = {ScriptWorldSubsystem::Type()};
const WorldSubsystemType ScriptThenFailing[] = {
    ScriptWorldSubsystem::Type(),
    MakeSubsystemType<WorldSubsystem, FailingWorldSubsystem>("FailingAfterScript")};
const EngineSubsystemType ScriptGameOnly[] = {ScriptGameSubsystem::Type()};

// 맵 populate가 만든 Walker·Hopper다(맵마다 다시 쓴다). Hopper는 spawnHopper일 때만 만든다.
ObjectHandle spawnedWalker;
ObjectHandle spawnedHopper;
bool spawnHopper = false;

Result<void> SpawnWalker(World& world, PreparedLevel*, void*) noexcept {
    auto spawned = world.SpawnActor(WalkerType);
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    spawnedWalker = spawned.Value();
    if (spawnHopper) {
        auto hopper = world.SpawnActor(HopperType);
        if (!hopper) {
            return Result<void>::Failure(hopper.Error());
        }

        spawnedHopper = hopper.Value();
    }

    return Result<void>::Success();
}

// 시험 폴더(ProgramFolderFiles)에 Walker 모듈을 실제 컴파일러로 만들어 쓴다.
struct ProgramFolder : test::script_game::ProgramFolderFiles {
    explicit ProgramFolder(const char* tag) noexcept
        : ProgramFolderFiles("script-game", tag), types(allocator), modules(types, allocator),
          schema(allocator) {
        const NamedTypeId named[] = {{"GameDirector", ObjectTypeIdOf<GameDirector>()}};
        registered =
            RegisterWorldTypes(modules).IsOk() && ExpandSchema(types, named, SchemaText, schema);
    }

    ~ProgramFolder() noexcept {
        CHECK(modules.Unregister().IsOk());
    }

    // program을 컴파일해 모듈 파일과 목록을 쓴다(모듈 하나 — Main). hashOf가 있으면 목록의
    // fileHash는 그 byte의 hash다(섞인 읽기 장면).
    bool Write(StringView program, Span<const uint8> hashOf = {}) noexcept {
        if (!made || !registered) {
            return FailWith("folder", schema.View());
        }

        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        const sparks::BytecodeModule* modules[] = {module};
        return WriteProgram(modules, hashOf);
    }

    // main(Main)과 extra(Extra)를 함께 컴파일해 목록 순 Main → Extra로 쓴다.
    bool WritePair(StringView main, StringView extra, StringView manifest = PairManifest) noexcept {
        if (!made || !registered) {
            return FailWith("folder", schema.View());
        }

        Compiled compiled(allocator);
        if (!compiled.BuildPair(schema.View(), "Main.spark", main, "Extra.spark", extra,
                                manifest)) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        const sparks::BytecodeModule* modules[] = {compiled.Module(0), compiled.Module(1)};
        return WriteProgram(modules, {});
    }

    // main(Main)과 extra(Extra)를 함께 컴파일하고 index번 모듈만 쓴다(둘이 다른 프로그램에 든
    // 장면).
    bool WritePairPart(StringView main, StringView extra, usize index) noexcept {
        Compiled compiled(allocator);
        if (!made || !registered ||
            !compiled.BuildPair(schema.View(), "Main.spark", main, "Extra.spark", extra,
                                PairManifest)) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        const sparks::BytecodeModule* modules[] = {compiled.Module(index)};
        return WriteProgram(modules, {});
    }

    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    bool registered = false;
};

// Engine·GameInstance 한 벌이다. settings가 있으면 `script.program_file`을 programFile로 둔다
// (비면 설정 문맥 없이 — 기본 경로).
struct GameHarness {
    explicit GameHarness(StringView programFile = {}, bool withSettings = true) noexcept {
        spawnedWalker = ObjectHandle();
        spawnedHopper = ObjectHandle();
        spawnHopper = false;
        failWorldInit = false;
        game.worldSubsystems = ScriptWorldOnly;
        game.timeStep = {Frame, 0.25, 8};
        game.defaultMap.name = "Arena";
        game.defaultMap.populate = &SpawnWalker;
        nextMap.name = "Harbor";
        nextMap.populate = &SpawnWalker;
        engineConfig.modules = &rocks::test::ProcessModules();
        engineConfig.subsystems = ScriptGameOnly;
        engineConfig.fixedFrameDeltaSeconds = Frame;
        if (withSettings) {
            auto made = UniquePtr<rocks::test::config::ConfigFixture>::TryMake(
                allocator, rocks::test::config::DevelopmentRules());
            configured = made.IsOk();
            if (configured) {
                settings = Move(made.Value());
                rocks::config::ConfigContext& context = settings->Context();
                configured = RegisterScriptGameSettings(context).IsOk() &&
                             (programFile.IsEmpty() ||
                              context
                                  .AddAssignment(rocks::config::ConfigLayer::Session, "test",
                                                 "script.program_file", programFile)
                                  .IsOk()) &&
                             context.Sync().IsOk() && context.CompleteStartup().IsOk();
                engineConfig.settings = &context;
            }
        }
    }

    ~GameHarness() {
        if (started) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    Result<void> Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeClient || !madeEngine) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        client = Move(madeClient.Value());
        engine = Move(madeEngine.Value());
        engineConfig.client = client.Get();
        auto initialized = engine->Initialize(engineConfig);
        started = initialized.IsOk();
        return initialized;
    }

    ScriptGameSubsystem& Script() noexcept {
        return *engine->GetSubsystem<ScriptGameSubsystem>();
    }

    // session이 묶인 World다(GameInstance의 현재 World 포인터는 With 밖으로 꺼내지 않는다).
    World* Current() noexcept {
        return Script().Session().BoundWorld();
    }

    // GameInstance의 현재 World가 name 맵인지다.
    bool CurrentMapIs(StringView name) noexcept {
        auto same = client->WithInstance([name](GameInstance& instance) noexcept {
            return instance.CurrentWorld() != nullptr && instance.CurrentWorld()->Name() == name;
        });
        return same && same.Value();
    }

    // GameInstance로 map을 연다(tick 밖이라 바로 연다 — 결과가 열기 결과다).
    Result<void> OpenMap(const MapDesc& map) noexcept {
        return client->WithInstance(
            [&map](GameInstance& instance) noexcept { return instance.OpenWorld(map); });
    }

    bool Open(const MapDesc& map) noexcept {
        auto opened = OpenMap(map);
        return opened ? true : FailWith("open", ErrorCodeName(opened.Error()));
    }

    bool Frames(uint32 count) noexcept {
        for (uint32 at = 0; at < count; ++at) {
            if (!engine->RunFrame()) {
                return FailWith("frame", "RunFrame");
            }
        }

        return true;
    }

    // 현재 World의 GameDirector다(World가 없으면 빈 handle).
    ObjectHandle Director() noexcept {
        World* world = Current();
        auto* gameplay = world != nullptr ? world->GetSubsystem<GameplayWorldSubsystem>() : nullptr;
        return gameplay != nullptr ? gameplay->Director() : ObjectHandle();
    }

    // 현재 World에 있는 object의 타입이다(World마다 자기 Registry가 있다).
    TypeId TypeOf(ObjectHandle object) noexcept {
        World* world = Current();
        if (world == nullptr) {
            return TypeId{};
        }

        auto lease = world->Objects().AcquireType(world->Access(), object);
        return lease ? lease.Value().Id() : TypeId{};
    }

    // object의 int 필드 id를 out에 읽는다.
    bool ReadInt(ObjectHandle object, Guid id, int64& out) noexcept {
        World* world = Current();
        if (world == nullptr) {
            return FailWith("read", "no current World");
        }

        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        out = value.signedInteger;
        return true;
    }

    // Walker의 Trace를 out에 읽는다.
    bool ReadTrace(int64& out) noexcept {
        return ReadInt(spawnedWalker, WalkerTraceId, out);
    }

    bool TraceIs(int64 expected) noexcept {
        int64 actual = 0;
        if (!ReadTrace(actual)) {
            return false;
        }

        if (actual != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %lld", static_cast<long long>(actual));
            return FailWith("trace", StringView(text));
        }

        return true;
    }

    SystemAllocator allocator;
    UniquePtr<rocks::test::config::ConfigFixture> settings;
    GameInstanceConfig game;
    MapDesc nextMap;
    EngineConfig engineConfig;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    bool configured = true;
    bool started = false;
};

} // namespace

// 설정이 비고 기본 경로(`<실행 파일 폴더>/../Sparks/Program.sparkprogram.json`)에 목록이 없으면
// 모듈 없는 빈 프로그램으로 시작한다(Sparks 패키지 없는 게임 — Warning 없음). session은 게임
// World에 묶인다.
TEST(ScriptGame_EmptyProgramAtDefaultPath) {
    Logs logs;
    GameHarness harness;
    REQUIRE(harness.configured);
    // 빈 프로그램에는 Walker 클래스가 없다.
    harness.game.defaultMap.populate = nullptr;
    REQUIRE(harness.Start());
    ScriptGameSubsystem& script = harness.Script();
    REQUIRE(script.CurrentProgram() != nullptr);
    CHECK(script.CurrentProgram()->ModuleCount() == 0);
    CHECK(script.ProgramFile().EndsWith("Sparks/Program.sparkprogram.json",
                                        StringComparison::CaseSensitive) ||
          script.ProgramFile().EndsWith("Sparks\\Program.sparkprogram.json",
                                        StringComparison::CaseSensitive));
    CHECK(script.Session().BoundWorld() != nullptr);
    CHECK(harness.CurrentMapIs("Arena"));
    CHECK(harness.engine->FindOuterObject(SubsystemKeyOf<ScriptSession>()) == &script.Session());
    CHECK(script.ReloadProgram().Error() == ErrorCode::NotFound);
    CHECK(logs.Warnings() == 1);
}

// 엔진 설정 문맥이 없으면 초기화 실패(InvalidArgument)다(프로그램 위치를 알 수 없다).
TEST(ScriptGame_NeedsEngineSettings) {
    Logs logs;
    GameHarness harness({}, false);
    CHECK(!harness.Start());
    CHECK(logs.Contains("ScriptGame requires an engine config context"));
}

// 설정한 경로에 목록이 없으면 초기화 실패(NotFound)다. 목록이 JSON이 아니면 읽기 오류로 실패한다.
TEST(ScriptGame_ConfiguredProgramMustLoad) {
    Logs logs;
    ProgramFolder folder("missing");
    REQUIRE(folder.made);
    {
        GameHarness harness(folder.listPath.View());
        REQUIRE(harness.configured);
        CHECK(!harness.Start());
        CHECK(logs.Contains("Sparks program could not be loaded (NotFound)"));
    }

    REQUIRE(folder.WriteList("not json"));
    {
        GameHarness harness(folder.listPath.View());
        REQUIRE(harness.configured);
        CHECK(!harness.Start());
        CHECK(logs.Contains("Sparks program could not be loaded (CorruptData)"));
    }
}

// 이 실행 파일(서버·클라이언트 코드가 모두 있다)이 돌릴 코드를 뺀 프로그램은 시작하지 않는다
// (SparksLanguage 14.7절). 실패한 초기화 뒤에도 session은 깨끗이 닫힌다.
TEST(ScriptGame_StrippedProgramIsRefused) {
    ProgramFolder folder("stripped");
    for (const StringView side : {StringView("server"), StringView("client")}) {
        Logs logs;
        folder.strip = side;
        REQUIRE(folder.Write(FirstProgram));
        GameHarness harness(folder.listPath.View());
        REQUIRE(harness.configured);
        CHECK(!harness.Start());
        StringBuilder<64> message(folder.allocator);
        message.AppendFormat("was built without {} code", side);
        CHECK(logs.Contains(message.View()));
    }
}

// 프로그램이 게임 World에서 돌고 travel(OpenWorld)을 넘어 같은 runtime이 다음 World에 묶인다.
TEST(ScriptGame_ProgramRunsAcrossTravel) {
    Logs logs;
    ProgramFolder folder("travel");
    REQUIRE(folder.Write(FirstProgram));
    GameHarness harness(folder.listPath.View());
    REQUIRE(harness.configured);
    REQUIRE(harness.Start());
    ScriptGameSubsystem& script = harness.Script();
    CHECK(script.CurrentProgram()->ModuleCount() == 1);
    CHECK(script.ProgramFile() == folder.listPath.View());
    ScriptRuntime* runtime = script.Session().Runtime();
    REQUIRE(runtime != nullptr);
    REQUIRE(harness.Frames(3));
    CHECK(harness.TraceIs(3));

    auto opened = harness.client->WithInstance(
        [&](GameInstance& instance) noexcept { return instance.OpenWorld(harness.nextMap); });
    REQUIRE(opened);
    REQUIRE(harness.Frames(1));
    // 옛 World 자리에 새 World가 올 수 있으므로 포인터가 아니라 맵 이름으로 본다.
    World* second = harness.Current();
    REQUIRE(second != nullptr);
    CHECK(second->Name() == "Harbor");
    CHECK(harness.CurrentMapIs("Harbor"));
    CHECK(script.Session().Runtime() == runtime);
    // 열기를 처리한 프레임에 새 World도 한 번 tick한다(OnEngineTick의 열기 → World tick).
    REQUIRE(harness.Frames(2));
    CHECK(harness.TraceIs(3));
    CHECK(logs.Warnings() == 0);
}

// 설정의 기본 Director는 Sparks 클래스일 수 있다(54.8절 11c-D4). 이름은 엔진 시작 때 확인하고
// 클래스는 첫 World에서 등록된다. 도구 이름과 TypeId 텍스트가 같고, 다음 맵에서도 같은 클래스다.
TEST(ScriptGame_ProjectDirectorCanBeAScriptClass) {
    ProgramFolder folder("director");
    REQUIRE(folder.WritePair(RulesProgram, ArenaProgram, DirectorManifest));
    for (const StringView text :
         {StringView("Extra.Arena"), StringView("00000000000000000000000000000d02")}) {
        Logs logs;
        GameHarness harness(folder.listPath.View());
        REQUIRE(harness.configured);
        harness.game.defaultDirectorClass = text;
        harness.game.defaultMap.populate = nullptr;
        harness.nextMap.populate = nullptr;
        REQUIRE(harness.Start());
        CHECK(harness.TypeOf(harness.Director()) == ArenaType);
        REQUIRE(harness.Frames(2));
        int64 trace = 0;
        REQUIRE(harness.ReadInt(harness.Director(), ArenaTraceId, trace));
        CHECK(trace == 2);

        REQUIRE(harness.Open(harness.nextMap));
        CHECK(harness.TypeOf(harness.Director()) == ArenaType);
        CHECK(logs.Warnings() == 0 && logs.Errors() == 0);
    }
}

// 설정이 잘못 고른 클래스는 엔진 시작에서 거부한다: 프로그램에 없는 이름과 TypeId, Director가 아닌
// Sparks 클래스, World보다 먼저 만드는 GameInstance 자리의 Sparks 클래스다.
TEST(ScriptGame_ProjectDirectorMistakesFailTheStart) {
    ProgramFolder folder("director-mistakes");
    REQUIRE(folder.WritePair(RulesProgram, ArenaProgram, DirectorManifest));
    struct Case {
        StringView director;
        StringView instance;
        ErrorCode error;
        StringView message;
    };
    const Case cases[] = {
        {"Extra.Nobody",
         {},
         ErrorCode::NotFound,
         "The defaultDirector class 'Extra.Nobody' could not be resolved: no such class is "
         "registered"},
        {"00000000000000000000000000000d0f",
         {},
         ErrorCode::NotFound,
         "no such class is registered"},
        {"Main.Walker",
         {},
         ErrorCode::InvalidArgument,
         "The defaultDirector class 'Main.Walker' could not be resolved: not derived from the "
         "expected base class"},
        {{},
         "Extra.Arena",
         ErrorCode::NotFound,
         "The gameInstance class 'Extra.Arena' could not be resolved"},
    };
    for (const Case& item : cases) {
        Logs logs;
        GameHarness harness(folder.listPath.View());
        REQUIRE(harness.configured);
        harness.game.defaultDirectorClass = item.director;
        harness.game.gameInstanceClass = item.instance;
        auto started = harness.Start();
        CHECK(!started && started.Error() == item.error);
        CHECK(logs.Contains(item.message));
    }
}

// ReloadProgram은 목록을 다시 읽어 reload를 요청하고(적용은 프레임 끝) 옛 세대는 보유가 끝난
// 프레임에 놓인다. 섞인 읽기(목록 hash와 다른 모듈 파일)는 요청하지 않고 앞 프로그램을 유지한다.
TEST(ScriptGame_ReloadProgramAppliesAndReleasesGenerations) {
    Logs logs;
    ProgramFolder folder("reload");
    REQUIRE(folder.Write(FirstProgram));
    GameHarness harness(folder.listPath.View());
    REQUIRE(harness.configured);
    REQUIRE(harness.Start());
    ScriptGameSubsystem& script = harness.Script();
    const ScriptProgram* first = script.CurrentProgram();
    REQUIRE(harness.Frames(1));
    CHECK(harness.TraceIs(1));

    REQUIRE(folder.Write(SecondProgram));
    REQUIRE(script.ReloadProgram());
    CHECK(script.ProgramGenerationCount() == 2);
    CHECK(script.CurrentProgram() == first);
    REQUIRE(harness.Frames(2));
    CHECK(script.CurrentProgram() != first);
    CHECK(script.ProgramGenerationCount() == 1);
    CHECK(!script.Session().HoldsReplacedBytecode());
    const ScriptProgram* second = script.CurrentProgram();
    // 새 revision 본문이 돈다(Tick마다 10).
    int64 before = 0;
    REQUIRE(harness.ReadTrace(before));
    REQUIRE(harness.Frames(1));
    CHECK(harness.TraceIs(before + 10));

    // 목록의 hash는 앞 byte(SecondProgram)의 것인데 모듈 파일은 다른 revision이다(섞인 읽기).
    REQUIRE(folder.Write(FirstProgram, folder.lastBytes.View()));
    CHECK(script.ReloadProgram().Error() == ErrorCode::Busy);
    CHECK(script.CurrentProgram() == second);
    CHECK(script.ProgramGenerationCount() == 1);
    CHECK(logs.Contains("Sparks program reload was not requested (Busy)"));
}

// 바뀌지 않은 모듈(Extra)은 새 세대도 지금 객체를 함께 쥔다: runtime이 그 객체를 계속 쓰므로 앞
// 세대를 놓은 뒤에도 runtime 모듈 표의 모든 모듈이 현재 세대의 것이고 Hopper hook이 그대로 돈다
// (EI6e3b 리뷰 M1).
TEST(ScriptGame_ReloadKeepsUnchangedModules) {
    Logs logs;
    ProgramFolder folder("unchanged");
    REQUIRE(folder.WritePair(FirstProgram, ExtraProgram));
    GameHarness harness(folder.listPath.View());
    REQUIRE(harness.configured);
    spawnHopper = true;
    REQUIRE(harness.Start());
    ScriptGameSubsystem& script = harness.Script();
    const ScriptProgram* first = script.CurrentProgram();
    REQUIRE(first->ModuleCount() == 2);
    const sparks::BytecodeModule* extra = &first->Module(1);
    // 앞 세대는 reload 뒤 놓이므로 비교할 주소를 미리 받는다.
    const sparks::BytecodeModule* oldMain = &first->Module(0);
    REQUIRE(harness.Frames(1));

    REQUIRE(folder.WritePair(SecondProgram, ExtraProgram));
    REQUIRE(script.ReloadProgram());
    REQUIRE(harness.Frames(2));
    const ScriptProgram* second = script.CurrentProgram();
    CHECK(second != first);
    CHECK(script.ProgramGenerationCount() == 1);
    CHECK(&second->Module(1) == extra);
    CHECK(&second->Module(0) != oldMain);
    const ScriptRuntime* runtime = script.Session().Runtime();
    REQUIRE(runtime != nullptr);
    REQUIRE(runtime->ModuleCount() == 2);
    for (usize at = 0; at < runtime->ModuleCount(); ++at) {
        const sparks::BytecodeModule* held = &runtime->ModuleAt(at);
        CHECK(held == &second->Module(0) || held == &second->Module(1));
    }

    int64 walker = 0;
    int64 hopper = 0;
    REQUIRE(harness.ReadTrace(walker));
    REQUIRE(harness.ReadInt(spawnedHopper, HopperCountId, hopper));
    REQUIRE(harness.Frames(1));
    CHECK(harness.TraceIs(walker + 10));
    int64 counted = 0;
    REQUIRE(harness.ReadInt(spawnedHopper, HopperCountId, counted));
    CHECK(counted == hopper + 1);
    CHECK(logs.Warnings() == 0);
}

// 적용 전에 다시 요청하면 앞 요청이 덮인다: 덮인 세대는 어디에도 없으므로 놓이고 마지막 요청이
// 적용된다.
TEST(ScriptGame_ConsecutiveReloadsApplyTheLast) {
    Logs logs;
    ProgramFolder folder("consecutive");
    REQUIRE(folder.Write(FirstProgram));
    GameHarness harness(folder.listPath.View());
    REQUIRE(harness.configured);
    REQUIRE(harness.Start());
    ScriptGameSubsystem& script = harness.Script();
    REQUIRE(folder.Write(SecondProgram));
    REQUIRE(script.ReloadProgram());
    REQUIRE(folder.Write(ThirdProgram));
    REQUIRE(script.ReloadProgram());
    CHECK(script.ProgramGenerationCount() == 3);
    REQUIRE(harness.Frames(2));
    CHECK(script.ProgramGenerationCount() == 1);
    int64 before = 0;
    REQUIRE(harness.ReadTrace(before));
    REQUIRE(harness.Frames(1));
    CHECK(harness.TraceIs(before + 100));
}

// 거부된 reload(표 앞 Main이 표 뒤 Extra를 상속하게 되어 순서 바뀜)는 앞 프로그램을 두고, 거부된
// 세대는 다음 프레임 끝에 놓인다.
TEST(ScriptGame_RejectedReloadKeepsTheProgram) {
    Logs logs;
    ProgramFolder folder("rejected");
    REQUIRE(folder.WritePair(FirstProgram, ExtraProgram));
    GameHarness harness(folder.listPath.View());
    REQUIRE(harness.configured);
    REQUIRE(harness.Start());
    ScriptGameSubsystem& script = harness.Script();
    const ScriptProgram* first = script.CurrentProgram();
    REQUIRE(folder.WritePair(InheritingProgram, ExtraProgram));
    REQUIRE(script.ReloadProgram());
    REQUIRE(harness.Frames(2));
    CHECK(script.Session().LastReload().error != ErrorCode::None);
    CHECK(script.CurrentProgram() == first);
    CHECK(script.ProgramGenerationCount() == 1);
    int64 before = 0;
    REQUIRE(harness.ReadTrace(before));
    REQUIRE(harness.Frames(1));
    CHECK(harness.TraceIs(before + 1));
}

// 외부 프로그램을 도는 게임에 넣고 뺀다(SparksRelease 7.4절): 게임 쪽 reload는 외부 모듈을 그대로
// 두고, instance가 남은 모듈 빼기는 거부되어 앞 상태가 남고, instance를 없애면 빠진다.
TEST(ScriptGame_ExternalProgramJoinsAndLeaves) {
    Logs logs;
    ProgramFolder folder("external-game");
    ProgramFolder outside("external-mod");
    REQUIRE(folder.WritePairPart(FirstProgram, ExtraProgram, 0));
    REQUIRE(outside.WritePairPart(FirstProgram, ExtraProgram, 1));
    GameHarness harness(folder.listPath.View());
    REQUIRE(harness.configured);
    REQUIRE(harness.Start());
    ScriptGameSubsystem& script = harness.Script();
    ScriptProgramHost& host = script.ProgramHost();
    StringBuilder<256> reason(harness.allocator);
    auto loaded =
        ScriptProgram::Load(platform::PhysicalFileSystem(), outside.listPath.View(), reason);
    REQUIRE(loaded);
    const sparks::BytecodeModule* const extra = &loaded.Value()->Module(0);
    {
        const ScriptProgram* const externals[] = {loaded.Value().Get()};
        REQUIRE(host.RequestExternal(externals, reason));
        CHECK(host.RequestedProgram()->ModuleCount() == 2);
        CHECK(script.CurrentProgram()->ModuleCount() == 1);
        // 부른 뒤에는 외부 프로그램을 놓아도 된다.
        loaded.Value().Reset();
    }

    REQUIRE(harness.Frames(2));
    REQUIRE(script.CurrentProgram()->ModuleCount() == 2);
    CHECK(&script.CurrentProgram()->Module(1) == extra);
    CHECK(script.ProgramGenerationCount() == 1);
    World* world = harness.Current();
    REQUIRE(world != nullptr);
    auto hopper = world->SpawnActor(HopperType);
    REQUIRE(hopper);
    REQUIRE(harness.Frames(2));
    int64 counted = 0;
    REQUIRE(harness.ReadInt(hopper.Value(), HopperCountId, counted));
    CHECK(counted > 0);

    // 게임 쪽만 다시 읽어도 외부 모듈은 같은 객체로 남는다.
    REQUIRE(folder.WritePairPart(SecondProgram, ExtraProgram, 0));
    REQUIRE(script.ReloadProgram());
    REQUIRE(harness.Frames(2));
    REQUIRE(script.CurrentProgram()->ModuleCount() == 2);
    CHECK(&script.CurrentProgram()->Module(1) == extra);
    int64 trace = 0;
    REQUIRE(harness.ReadTrace(trace));
    REQUIRE(harness.Frames(1));
    CHECK(harness.TraceIs(trace + 10));

    // instance가 남아 있으면 빼기가 거부되고 외부 모듈이 남는다.
    const ScriptProgram* const kept = script.CurrentProgram();
    REQUIRE(host.RequestExternal(Span<const ScriptProgram* const>(), reason));
    REQUIRE(harness.Frames(2));
    CHECK(script.Session().LastReload().error != ErrorCode::None);
    CHECK(script.CurrentProgram() == kept);
    CHECK(host.RequestedProgram() == kept);
    // 거부된 뒤의 게임 쪽 reload도 외부 모듈을 잃지 않는다.
    REQUIRE(folder.WritePairPart(ThirdProgram, ExtraProgram, 0));
    REQUIRE(script.ReloadProgram());
    REQUIRE(harness.Frames(2));
    CHECK(script.CurrentProgram()->ModuleCount() == 2);

    REQUIRE(harness.Current()->DestroyActor(hopper.Value()));
    REQUIRE(harness.Frames(2));
    REQUIRE(host.RequestExternal(Span<const ScriptProgram* const>(), reason));
    REQUIRE(harness.Frames(2));
    CHECK(script.Session().LastReload().error == ErrorCode::None);
    CHECK(script.CurrentProgram()->ModuleCount() == 1);
    CHECK(script.Session().ModuleCount() == 1);
    CHECK(script.ProgramGenerationCount() == 1);
}

// 스크립트가 없는 게임도 외부 프로그램을 받고, 마지막 모듈까지 뺄 수 있다. 게임 쪽 reload를 막는
// 문은 새 게임 프로그램을 보고 거부한다.
TEST(ScriptGame_ExternalProgramWithoutGameModules) {
    Logs logs;
    ProgramFolder folder("external-empty");
    ProgramFolder outside("external-only");
    REQUIRE(folder.WriteList("{\"format\": 1, \"modules\": []}\n"));
    REQUIRE(outside.WritePairPart(FirstProgram, ExtraProgram, 0));
    GameHarness harness(folder.listPath.View());
    REQUIRE(harness.configured);
    harness.game.defaultMap.populate = nullptr;
    REQUIRE(harness.Start());
    ScriptGameSubsystem& script = harness.Script();
    ScriptProgramHost& host = script.ProgramHost();
    StringBuilder<256> reason(harness.allocator);
    auto loaded =
        ScriptProgram::Load(platform::PhysicalFileSystem(), outside.listPath.View(), reason);
    REQUIRE(loaded);
    const ScriptProgram* const externals[] = {loaded.Value().Get()};
    REQUIRE(host.RequestExternal(externals, reason));
    REQUIRE(harness.Frames(2));
    CHECK(script.Session().ModuleCount() == 1);
    // 같은 경로의 모듈을 두 번 넣지 못하고 앞 상태가 남는다.
    const ScriptProgram* const twice[] = {loaded.Value().Get(), loaded.Value().Get()};
    CHECK(host.RequestExternal(twice, reason).Error() == ErrorCode::AlreadyExists);
    CHECK(!script.Session().ReloadPending());

    struct Gate {
        static Result<void> Refuse(void* context, const ScriptProgram& next,
                                   StringBuilderBase& reason) noexcept {
            *static_cast<usize*>(context) = next.ModuleCount();
            reason.Append("test gate");
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    };
    usize asked = 0;
    host.SetGameReloadGate(&Gate::Refuse, &asked);
    REQUIRE(folder.WritePairPart(FirstProgram, ExtraProgram, 1));
    CHECK(script.ReloadProgram().Error() == ErrorCode::Unsupported);
    CHECK(asked == 1);
    CHECK(!script.Session().ReloadPending());
    host.SetGameReloadGate(nullptr, nullptr);

    REQUIRE(host.RequestExternal(Span<const ScriptProgram* const>(), reason));
    REQUIRE(harness.Frames(2));
    CHECK(script.Session().LastReload().error == ErrorCode::None);
    CHECK(script.Session().ModuleCount() == 0);
}

// host는 뺀 프로그램도 연다(쿠킹 — 실행하지 않는다). 뺀 코드가 다른 목록으로 reload하지 않는다.
TEST(ScriptProgramHost_ReloadKeepsStrip) {
    Logs logs;
    ProgramFolder folder("strip-reload");
    folder.strip = "server";
    REQUIRE(folder.Write(FirstProgram));
    SystemAllocator allocator;
    ScriptProgramHost host(allocator);
    REQUIRE(host.Open(folder.listPath.View(), ScriptProgramBridges(), ScriptProgramMissing::Fail));
    const ScriptProgram* first = host.CurrentProgram();
    REQUIRE(first != nullptr);
    CHECK(first->Strip() == sparks::CodeStrip::Server);

    folder.strip = {};
    REQUIRE(folder.Write(SecondProgram));
    CHECK(host.ReloadProgram().Error() == ErrorCode::Unsupported);
    CHECK(logs.Contains("was built with no code left out, but the current program has server code "
                        "left out"));
    CHECK(host.CurrentProgram() == first);
    CHECK(host.ProgramGenerationCount() == 1);

    folder.strip = "server";
    REQUIRE(folder.Write(SecondProgram));
    CHECK(host.ReloadProgram());
    CHECK(host.Close());
}

// ScriptProgramHost(35-EI6f.ko.md 32.103절 f3-D1 — 레벨 편집기가 World 없이 쓰는 모양): 묶이지
// 않은 session에서도 요청·적용·Collect가 세대를 옮기고 놓는다. 대기 중 둘째 요청은 칸을 덮고 덮인
// 세대는 Collect가 놓는다. 같은 목록 다시 요청은 바뀐 모듈 0이다. Open은 한 번이다.
TEST(ScriptProgramHost_ReloadKeepsGenerations) {
    Logs logs;
    ProgramFolder folder("host");
    REQUIRE(folder.Write(FirstProgram));
    SystemAllocator allocator;
    ScriptProgramHost host(allocator);
    CHECK(!host.IsOpen());
    CHECK(host.ReloadProgram().Error() == ErrorCode::WrongContext);
    const ScriptProgramBridges bridges;
    REQUIRE(host.Open(folder.listPath.View(), bridges, ScriptProgramMissing::Fail));
    CHECK(host.IsOpen());
    CHECK(host.Open(folder.listPath.View(), bridges, ScriptProgramMissing::Fail).Error() ==
          ErrorCode::WrongContext);
    CHECK(logs.Contains("ScriptProgramHost::Open was called twice"));
    const ScriptProgram* first = host.CurrentProgram();
    REQUIRE(first != nullptr);
    CHECK(host.ProgramGenerationCount() == 1);

    // 둘째 요청이 대기 칸을 덮는다: 덮인 세대(Second)는 현재·대기 어느 쪽도 아니므로 Collect가
    // 놓는다(runtime이 없어 옛 bytecode 보유도 없다). 적용 전에는 현재 세대가 그대로다.
    REQUIRE(folder.Write(SecondProgram));
    REQUIRE(host.ReloadProgram());
    REQUIRE(folder.Write(ThirdProgram));
    REQUIRE(host.ReloadProgram());
    CHECK(host.ProgramGenerationCount() == 3);
    host.Collect();
    CHECK(host.ProgramGenerationCount() == 2);
    CHECK(host.CurrentProgram() == first);
    REQUIRE(host.Session().ApplyPendingReload());
    CHECK(host.Session().LastReload().report.modules == 1);
    host.Collect();
    CHECK(host.CurrentProgram() != first);
    CHECK(host.ProgramGenerationCount() == 1);

    // 적용 뒤 Collect 없이 다시 요청해도 적용된 세대를 기준으로 삼고 놓지 않는다(32.104절 리뷰
    // S1): 요청 → 적용 → 요청 → Collect → 적용된 세대가 현재다.
    {
        REQUIRE(folder.Write(SecondProgram));
        REQUIRE(host.ReloadProgram());
        REQUIRE(host.Session().ApplyPendingReload());
        const ScriptProgram* before = host.CurrentProgram();
        REQUIRE(folder.Write(ThirdProgram));
        REQUIRE(host.ReloadProgram());
        const ScriptProgram* applied = host.CurrentProgram();
        CHECK(applied != before);
        host.Collect();
        CHECK(host.CurrentProgram() == applied);
        CHECK(host.ProgramGenerationCount() == 2);
        REQUIRE(host.Session().ApplyPendingReload());
        host.Collect();
        CHECK(host.ProgramGenerationCount() == 1);
    }

    // 같은 목록 다시 요청은 적용되어도 바뀐 것이 없다.
    const ScriptProgram* third = host.CurrentProgram();
    REQUIRE(host.ReloadProgram());
    REQUIRE(host.Session().ApplyPendingReload());
    CHECK(host.Session().LastReload().report.modules == 0);
    host.Collect();
    CHECK(host.ProgramGenerationCount() == 1);
    CHECK(host.CurrentProgram() != third);
    CHECK(host.CurrentProgram()->ModuleCount() == 1);

    REQUIRE(host.Close());
    CHECK(!host.IsOpen());
    // 열기 전 ReloadProgram·두 번째 Open의 Error 둘뿐이다.
    CHECK(logs.Warnings() == 2);

    // 사전 두 방식을 함께 주면 거부한다(32.104절 리뷰 nit 2).
    ScriptProgramHost both(allocator);
    ScriptProgramBridges conflicting;
    conflicting.windowActions = true;
    // Open이 쓰기 전에 거부하므로 가리키는 곳은 읽지 않는다(null 아닌 표지).
    conflicting.actions = reinterpret_cast<const input::ActionNameDictionary*>(&both);
    CHECK(both.Open(folder.listPath.View(), conflicting, ScriptProgramMissing::Fail).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Contains("got both an action dictionary and the window dictionary mode"));
    REQUIRE(both.Close());
}

// 합류 host가 세대를 빌리는 동안 parent Collect는 세대를 놓지 않고 Close는 Busy다(Docs/Design/
// ScriptRuntime/38-EI6f3b.ko.md 32.129절 R4). 합류 host를 닫으면 다음 Collect가 정리하고 Close도
// 된다.
TEST(ScriptProgramHost_JoinedHoldsParent) {
    Logs logs;
    ProgramFolder folder("hold");
    REQUIRE(folder.Write(FirstProgram));
    SystemAllocator allocator;
    ScriptProgramHost parent(allocator);
    const ScriptProgramBridges bridges;
    REQUIRE(parent.Open(folder.listPath.View(), bridges, ScriptProgramMissing::Fail));
    REQUIRE(folder.Write(SecondProgram));
    REQUIRE(parent.ReloadProgram());
    REQUIRE(folder.Write(ThirdProgram));
    REQUIRE(parent.ReloadProgram());
    CHECK(parent.ProgramGenerationCount() == 3);

    ScriptProgramHost joined(allocator);
    REQUIRE(joined.OpenJoined(parent));
    CHECK(parent.JoinedCount() == 1);
    parent.Collect();
    CHECK(parent.ProgramGenerationCount() == 3);
    CHECK(parent.Close().Error() == ErrorCode::Busy);
    CHECK(parent.IsOpen());
    CHECK(logs.Contains("joined hosts still borrow its program"));
    CHECK(logs.Errors() == 1);

    REQUIRE(joined.Close());
    CHECK(parent.JoinedCount() == 0);
    parent.Collect();
    CHECK(parent.ProgramGenerationCount() == 2);
    REQUIRE(parent.Close());
    CHECK(!parent.IsOpen());
    CHECK(logs.Errors() == 1);
}

// reload를 적용한 프레임에 Collect보다 먼저 합류해도 새 세대를 빌린다(Docs/Design/WorldStreaming
// 4.12절 — 그 프레임에 셀을 읽는다). 적용하지 않은 요청은 옛 세대다.
TEST(ScriptProgramHost_JoinsAppliedProgram) {
    Logs logs;
    ProgramFolder folder("join-applied");
    REQUIRE(folder.Write(FirstProgram));
    SystemAllocator allocator;
    ScriptProgramHost parent(allocator);
    const ScriptProgramBridges bridges;
    REQUIRE(parent.Open(folder.listPath.View(), bridges, ScriptProgramMissing::Fail));
    const ScriptProgram* first = parent.CurrentProgram();
    REQUIRE(folder.Write(SecondProgram));
    REQUIRE(parent.ReloadProgram());

    ScriptProgramHost waiting(allocator);
    REQUIRE(waiting.OpenJoined(parent));
    CHECK(waiting.CurrentProgram() == first);
    REQUIRE(waiting.Close());

    REQUIRE(parent.Session().ApplyPendingReload());
    ScriptProgramHost applied(allocator);
    REQUIRE(applied.OpenJoined(parent));
    CHECK(applied.CurrentProgram() != first);
    CHECK(applied.CurrentProgram() == parent.CurrentProgram());
    REQUIRE(applied.Close());

    parent.Collect();
    CHECK(parent.ProgramGenerationCount() == 1);
    REQUIRE(parent.Close());
    CHECK(logs.Errors() == 0);
}

// 목록 없음(f3-D2 — 편집기는 빈 프로그램으로 session을 언제나 내놓는다): Empty는 빈 프로그램과
// Info, Fail은 NotFound와 Error다.
TEST(ScriptProgramHost_MissingProgram) {
    Logs logs;
    ProgramFolder folder("host-missing");
    SystemAllocator allocator;
    const ScriptProgramBridges bridges;
    {
        ScriptProgramHost host(allocator);
        REQUIRE(host.Open(folder.listPath.View(), bridges, ScriptProgramMissing::Empty));
        REQUIRE(host.CurrentProgram() != nullptr);
        CHECK(host.CurrentProgram()->ModuleCount() == 0);
        // 목록 없음은 Info 한 줄이다(Warning 아님).
        CHECK(logs.Warnings() == 0);
        REQUIRE(host.Close());
    }

    ScriptProgramHost failing(allocator);
    CHECK(failing.Open(folder.listPath.View(), bridges, ScriptProgramMissing::Fail).Error() ==
          ErrorCode::NotFound);
    CHECK(!failing.IsOpen());
    CHECK(logs.Contains("Sparks program could not be loaded (NotFound)"));
    REQUIRE(failing.Close());
}

// Initialize 전 ReloadProgram은 WrongContext다(목록 경로가 정해지지 않았다).
TEST(ScriptGame_ReloadBeforeInitializeIsRefused) {
    Logs logs;
    SystemAllocator allocator;
    ScriptGameSubsystem script(allocator);
    CHECK(script.ReloadProgram().Error() == ErrorCode::WrongContext);
    CHECK(logs.Contains("ReloadProgram was called before the subsystem was initialized"));
}

// ScriptWorldSubsystem 뒤의 World Subsystem이 초기화에 실패하면(session은 이미 묶였다) 그 World의
// 정리가 session을 travel로 푼다: 다음 OpenWorld가 같은 runtime으로 묶이고, 종료 때 Close가
// 성공한다(34장 e-D7 리뷰 M1).
TEST(ScriptGame_WorldInitFailureReleasesTheSession) {
    Logs logs;
    ProgramFolder folder("worldfail");
    REQUIRE(folder.Write(FirstProgram));
    GameHarness harness(folder.listPath.View());
    REQUIRE(harness.configured);
    harness.game.worldSubsystems = ScriptThenFailing;
    REQUIRE(harness.Start());
    ScriptGameSubsystem& script = harness.Script();
    ScriptRuntime* runtime = script.Session().Runtime();
    REQUIRE(runtime != nullptr);

    failWorldInit = true;
    CHECK(harness.OpenMap(harness.nextMap).Error() == ErrorCode::DependencyFailed);
    CHECK(script.Session().BoundWorld() == nullptr);
    CHECK(script.Session().Runtime() == runtime);

    failWorldInit = false;
    REQUIRE(harness.Open(harness.nextMap));
    REQUIRE(script.Session().BoundWorld() != nullptr);
    CHECK(script.Session().BoundWorld()->Name() == "Harbor");
    CHECK(script.Session().Runtime() == runtime);
    REQUIRE(harness.Frames(2));
    CHECK(harness.TraceIs(2));
}

// 바깥 생성 허가가 앞 World의 파괴를 미루는 동안 travel은 새 World의 묶기가 미룬 파괴 문장으로
// 실패한다. 허가를 놓으면 다음 프레임에 파괴가 끝나 session이 풀리고, 다시 연 World가 묶인다(e-D7
// 리뷰 S1).
TEST(ScriptGame_TravelWaitsForDeferredDestroy) {
    Logs logs;
    ProgramFolder folder("deferred");
    REQUIRE(folder.Write(FirstProgram));
    GameHarness harness(folder.listPath.View());
    REQUIRE(harness.configured);
    REQUIRE(harness.Start());
    ScriptGameSubsystem& script = harness.Script();
    World* arena = script.Session().BoundWorld();
    REQUIRE(arena != nullptr);
    {
        auto permit = arena->BeginExternalCreation();
        REQUIRE(permit);
        CHECK(harness.OpenMap(harness.nextMap).Error() == ErrorCode::InvalidArgument);
        CHECK(script.Session().BoundWorld() == arena);
        CHECK(logs.Contains("whose destruction is deferred"));
    }

    REQUIRE(harness.Frames(1));
    CHECK(script.Session().BoundWorld() == nullptr);
    REQUIRE(harness.Open(harness.nextMap));
    REQUIRE(script.Session().BoundWorld() != nullptr);
    CHECK(script.Session().BoundWorld()->Name() == "Harbor");
}

// Engine::Shutdown의 World 파괴가 바깥 생성 허가로 실패하면 Engine Subsystem 정리(Close)가 돌지
// 않는다. 허가를 놓고 다시 부른 Shutdown이 World를 파괴하고(travel로 풂) Close한다(e-D7 리뷰 S2).
TEST(ScriptGame_ShutdownRetryClosesOnce) {
    Logs logs;
    ProgramFolder folder("shutdown");
    REQUIRE(folder.Write(FirstProgram));
    GameHarness harness(folder.listPath.View());
    REQUIRE(harness.configured);
    REQUIRE(harness.Start());
    ScriptGameSubsystem& script = harness.Script();
    World* arena = script.Session().BoundWorld();
    REQUIRE(arena != nullptr);
    {
        auto permit = arena->BeginExternalCreation();
        REQUIRE(permit);
        CHECK(!harness.engine->Shutdown());
        CHECK(script.Session().BoundWorld() == arena);
        CHECK(script.Session().Runtime() != nullptr);
    }

    CHECK(harness.engine->Shutdown());
    harness.started = false;
    CHECK(!logs.Contains("could not be closed"));
}

} // namespace script_game_subsystem_tests_file
