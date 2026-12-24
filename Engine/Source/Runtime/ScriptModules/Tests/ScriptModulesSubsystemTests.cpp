#include <Config/Tests/ConfigTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/ScopeExit.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <Platform/File.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <ScriptGame/Tests/ScriptProgramFolder.h>
#include <ScriptModules/ScriptModulesSubsystem.h>
#include <ScriptModules/Tests/ScriptModuleTestPublisher.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 외부 모듈을 실제 게임에서 넣고 빼는 시험이다(Docs/Design/SparksRelease.ko.md 7.3–7.7절): 서비스와
// Actor가 도는 적재와 내리기, 거부가 아무것도 남기지 않음, 모듈끼리의 의존, 게임 쪽 reload와의
// 관계, 첫 World 전의 적재, 내리지 못하는 모듈과 World가 바뀐 뒤의 재시도, 콘솔 명령.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
using rocks::test::script_game::ProgramFolderFiles;
using rocks::test::script_modules::Publisher;

namespace script_modules_subsystem_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;
// 적재나 내리기 하나가 끝나고도 남는 프레임 수다.
constexpr uint32 Settled = 6;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true }
] })";

// 게임 모듈이다. Racing이 Walker를 상속한다.
constexpr StringView MainProgram = R"(open class Walker : Actor {
    var Steps: int = 0;

    on Tick() {
        Steps = Steps + 1;
    }
}
)";

// 본문만 바뀐 판과 공개 선언이 바뀐 판이다.
constexpr StringView MainOtherBody = R"(open class Walker : Actor {
    var Steps: int = 0;

    on Tick() {
        Steps = Steps + 2;
    }
}
)";
constexpr StringView MainOtherInterface = R"(open class Walker : Actor {
    var Steps: int = 0;

    on Tick() {
        Steps = Steps + 1;
    }

    fn Reset(amount: int) {
        Steps = amount;
    }
}
)";

constexpr StringView MainManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Steps", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false }
] })json";

constexpr StringView RacingProgram = R"(import Main;

class Racer : Walker {
    var Speed: int = 3;
}
)";

constexpr StringView RacingManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Steps", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Racing.Racer", "id": "00000000000000000000000000000e02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Racing.Racer.Speed", "id": "00000000000000000000000000000e21", "aliases": [], "retired": false }
] })json";

// 혼자 서는 모듈이다. 서비스 Weather가 시작점이다.
constexpr StringView RainProgram = R"(class Weather : WorldService {
    var Ticks: int = 0;

    on Tick() {
        Ticks = Ticks + 1;
    }
}

class Drop : Actor {
    var Size: int = 1;
}
)";

constexpr StringView RainManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Rain.Weather", "id": "00000000000000000000000000000e03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Rain.Drop", "id": "00000000000000000000000000000e04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Rain.Weather.Ticks", "id": "00000000000000000000000000000e31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Rain.Drop.Size", "id": "00000000000000000000000000000e41", "aliases": [], "retired": false }
] })json";

constexpr StringView RainPackage =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Rain.Weather"] })";

// 저장을 하는 모듈이다. 서명 없는 모듈에는 그 권한이 없다.
constexpr StringView SaverProgram = R"(class Saver : Actor {
    @save var Score: int = 0;
}
)";

constexpr StringView SaverManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Saver.Saver", "id": "00000000000000000000000000000e05", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Saver.Saver.Score", "id": "00000000000000000000000000000e51", "aliases": [], "retired": false }
] })json";

// 게임의 Walker와 같은 타입 ID를 써서 등록하지 못하는 모듈이다.
constexpr StringView ClashManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Rain.Weather", "id": "00000000000000000000000000000e03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Rain.Drop", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Rain.Weather.Ticks", "id": "00000000000000000000000000000e31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Rain.Drop.Size", "id": "00000000000000000000000000000e41", "aliases": [], "retired": false }
] })json";

// 다른 외부 모듈을 쓰는 외부 모듈이다.
constexpr StringView CloudProgram = R"(open class Cloud : Actor {
    var Height: int = 5;
}
)";

constexpr StringView StormProgram = R"(import Cloud;

class Thunder : Cloud {
    var Loudness: int = 9;
}
)";

constexpr StringView StormManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Cloud.Cloud", "id": "00000000000000000000000000000e06", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Cloud.Cloud.Height", "id": "00000000000000000000000000000e61", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Storm.Thunder", "id": "00000000000000000000000000000e07", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Storm.Thunder.Loudness", "id": "00000000000000000000000000000e71", "aliases": [], "retired": false }
] })json";

constexpr TypeId RacerType{0, 0xe02};
constexpr TypeId WeatherType{0, 0xe03};
constexpr TypeId DropType{0, 0xe04};
constexpr TypeId ThunderType{0, 0xe07};
constexpr Guid StepsId{0, 0xe11};
constexpr Guid TicksId{0, 0xe31};

// 게임 폴더 하나와, 컴파일한 모듈로 꾸러미를 만드는 도구다.
struct Workshop {
    explicit Workshop(const char* tag) noexcept
        : types(allocator), modules(types, allocator), schema(allocator),
          game("script-modules", tag), scratch("script-modules-mod", tag) {
        ready = RegisterWorldTypes(modules).IsOk() && RegisterScriptWorldTypes(modules).IsOk() &&
                ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema) && game.made &&
                scratch.made;
    }

    ~Workshop() {
        CHECK(modules.Unregister().IsOk());
    }

    bool WriteGame(const sparks::BytecodeModule* module) noexcept {
        const sparks::BytecodeModule* const program[] = {module};
        return module != nullptr && game.WriteProgram(program, {});
    }

    // module을 name 패키지로 담은 꾸러미 byte다. other가 있으면 그 모듈이 쓰는 쪽(게임이나 다른
    // 외부 모듈)이다.
    bool Pack(StringView name, const sparks::BytecodeModule* module,
              const sparks::BytecodeModule* other, Array<uint8>& out) noexcept {
        if (module == nullptr) {
            return FailWith("pack", "compile");
        }

        const sparks::BytecodeModule* const program[] = {other != nullptr ? other : module, module};
        const StringView names[] = {other != nullptr ? StringView("Game") : name, name};
        scratch.packages = names;
        const bool written = scratch.WriteProgram(
            Span<const sparks::BytecodeModule* const>(program, other != nullptr ? 2 : 1), {});
        scratch.packages = {};
        StringBuilder<256> reason(allocator);
        auto loaded =
            ScriptProgram::Load(platform::PhysicalFileSystem(), scratch.listPath.View(), reason);
        return (written && loaded &&
                ScriptModulePackage::Write(*loaded.Value(), name, out, reason).IsOk()) ||
               FailWith("pack", reason.View());
    }

    // main을 게임으로 쓰고 그것을 쓰는 Racing 꾸러미를 만든다.
    bool WriteRacing(StringView main, bool writeGame, Array<uint8>& out) noexcept {
        Compiled compiled(allocator);
        if (!compiled.BuildPair(schema.View(), "Main.spark", main, "Racing.spark", RacingProgram,
                                RacingManifest)) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        return (!writeGame || WriteGame(compiled.Module(0))) &&
               Pack("Racing", compiled.Module(1), compiled.Module(0), out);
    }

    bool PackAlone(StringView name, StringView file, StringView program, StringView manifest,
                   Array<uint8>& out, StringView package = Compiled::DefaultPackage) noexcept {
        Compiled compiled(allocator);
        const sparks::BytecodeModule* const module =
            compiled.Build(schema.View(), program, file, manifest, package);
        return module != nullptr ? Pack(name, module, nullptr, out)
                                 : FailWith("compile", compiled.FirstDiagnostic());
    }

    bool PackRain(Array<uint8>& out) noexcept {
        return PackAlone("Rain", "Rain.spark", RainProgram, RainManifest, out, RainPackage);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    ProgramFolderFiles game;
    ProgramFolderFiles scratch;
    bool ready = false;
};

// 첫 World가 생기기 전에 모듈을 넣는 Subsystem이다(earlyBytes가 있을 때만).
Span<const uint8> earlyBytes;
StringView earlyName;
ScriptModuleState earlyState = ScriptModuleState::Failed;

// World가 끝난 직후, 다음 World가 묶이기 전에 넣을 모듈이다(한 번).
Span<const uint8> betweenBytes;
StringView betweenName;
bool betweenAccepted = false;

class EarlyLoader final : public EngineSubsystem {
public:
    Result<void> Initialize(Engine& engine) noexcept override {
        if (earlyBytes.IsEmpty()) {
            return Result<void>::Success();
        }

        SystemAllocator allocator;
        StringBuilder<256> reason(allocator);
        auto& modules = *engine.GetSubsystem<ScriptModulesSubsystem>();
        auto loading = modules.Load(earlyName, earlyBytes, reason);
        ScriptModuleStatus status;
        if (loading && modules.FindModule(earlyName, status)) {
            earlyState = status.state;
        }

        return loading;
    }

    void OnWorldDestroyed(Engine& engine, World&) noexcept override {
        if (betweenBytes.IsEmpty()) {
            return;
        }

        SystemAllocator allocator;
        StringBuilder<256> reason(allocator);
        betweenAccepted = engine.GetSubsystem<ScriptModulesSubsystem>()
                              ->Load(betweenName, betweenBytes, reason)
                              .IsOk();
        betweenBytes = {};
    }
};

const SubsystemKey NeedsModules[] = {SubsystemKeyOf<ScriptModulesSubsystem>()};
const EngineSubsystemType EngineTypes[] = {
    ScriptGameSubsystem::Type(), ScriptModulesSubsystem::Type(),
    MakeSubsystemType<EngineSubsystem, EarlyLoader>("EarlyLoader",
                                                    Span<const SubsystemKey>(NeedsModules))};
const WorldSubsystemType WorldTypes[] = {ScriptWorldSubsystem::Type()};

struct Game {
    explicit Game(const Workshop& workshop, bool enabled = true) noexcept
        : settings(rocks::test::config::DevelopmentRules()), reason(allocator) {
        rocks::config::ConfigContext& context = settings.Context();
        const auto assign = [&context](StringView name, StringView value) noexcept {
            return context.AddAssignment(rocks::config::ConfigLayer::Session, "test", name, value)
                .IsOk();
        };
        config.worldSubsystems = WorldTypes;
        config.timeStep = {Frame, 0.25, 8};
        config.defaultMap.name = "Arena";
        nextMap.name = "Harbor";
        EngineConfig engineConfig;
        engineConfig.modules = &rocks::test::ProcessModules();
        engineConfig.subsystems = EngineTypes;
        engineConfig.fixedFrameDeltaSeconds = Frame;
        engineConfig.settings = &context;
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, config);
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!RegisterScriptGameSettings(context) || !RegisterScriptModuleSettings(context) ||
            !assign("script.program_file", workshop.game.listPath.View()) ||
            !assign("sparks.modules.enabled", enabled ? "true" : "false") || !context.Sync() ||
            !context.CompleteStartup() || !madeClient || !madeEngine) {
            return;
        }

        client = Move(madeClient.Value());
        engine = Move(madeEngine.Value());
        engineConfig.client = client.Get();
        started = engine->Initialize(engineConfig).IsOk();
    }

    ~Game() {
        earlyBytes = {};
        betweenBytes = {};
        if (started) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    ScriptGameSubsystem& Scripts() noexcept {
        return *engine->GetSubsystem<ScriptGameSubsystem>();
    }

    ScriptModulesSubsystem& Modules() noexcept {
        return *engine->GetSubsystem<ScriptModulesSubsystem>();
    }

    World& Current() noexcept {
        return *Scripts().Session().BoundWorld();
    }

    bool Frames(uint32 count) noexcept {
        for (uint32 at = 0; at < count; ++at) {
            if (!engine->RunFrame()) {
                return FailWith("frame", "RunFrame");
            }
        }

        return true;
    }

    bool Load(StringView name, const Array<uint8>& bytes) noexcept {
        reason.Clear();
        return Modules().Load(name, bytes.View(), reason).IsOk() || FailWith("load", reason.View());
    }

    // Load가 error로 거부하고 아무것도 남기지 않는지다.
    bool Refuses(StringView name, const Array<uint8>& bytes, ErrorCode error,
                 StringView fragment) noexcept {
        const usize before = Modules().ModuleCount();
        const ScriptProgram* const program = Scripts().ProgramHost().RequestedProgram();
        reason.Clear();
        auto loaded = Modules().Load(name, bytes.View(), reason);
        const bool refused =
            !loaded && loaded.Error() == error && reason.View().Contains(fragment) &&
            Modules().ModuleCount() == before && !Scripts().Session().ReloadPending() &&
            Scripts().ProgramHost().RequestedProgram() == program;
        return refused || FailWith("refusal", reason.View());
    }

    // 다음 맵으로 옮긴다. 적용은 다음 프레임이다.
    bool Travel() noexcept {
        auto opened = client->WithInstance(
            [this](GameInstance& instance) noexcept { return instance.OpenWorld(nextMap); });
        return opened.IsOk() || FailWith("travel", "OpenWorld");
    }

    bool Unload(StringView name) noexcept {
        reason.Clear();
        return Modules().Unload(name, reason).IsOk() || FailWith("unload", reason.View());
    }

    // name 모듈이 state인지다.
    bool Is(StringView name, ScriptModuleState state) noexcept {
        ScriptModuleStatus status;
        if (!Modules().FindModule(name, status)) {
            return FailWith("state", "no module");
        }

        return status.state == state ||
               FailWith(ScriptModuleStateName(status.state), status.reason);
    }

    bool Has(StringView name) noexcept {
        ScriptModuleStatus status;
        return Modules().FindModule(name, status);
    }

    int64 ReadInt(ObjectHandle object, Guid id) noexcept {
        World& world = Current();
        FieldValue value(allocator);
        const PathStep step{id};
        auto read = PathRead(world.Objects(), world.Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    SystemAllocator allocator;
    rocks::test::config::ConfigFixture settings;
    GameInstanceConfig config;
    MapDesc nextMap;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    StringBuilder<512> reason;
    bool started = false;
};

// 서명 없는 모듈을 쓰는 시험이다. 외부 모듈을 뺀 구성(기본 정책의 Release)에는 볼 것이 없다.
bool AcceptsTestModules() noexcept {
    return build::CurrentScriptPolicy().externalModules == build::ExternalScriptAccess::Unsigned;
}

} // namespace

TEST(ScriptModules_LoadRunsAndUnloadLeavesNothing) {
    if (!AcceptsTestModules()) {
        return;
    }

    Logs logs;
    Workshop workshop("run");
    REQUIRE(workshop.ready);
    Array<uint8> racing(workshop.allocator);
    Array<uint8> rain(workshop.allocator);
    REQUIRE(workshop.WriteRacing(MainProgram, true, racing));
    REQUIRE(workshop.PackRain(rain));
    Game game(workshop);
    REQUIRE(game.started);
    ScriptSession& session = game.Scripts().Session();
    // 내린 뒤 같은 모듈을 다시 넣어도 같다.
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(game.Load("Rain", rain));
        CHECK(game.Is("Rain", ScriptModuleState::Loading));
        REQUIRE(game.Frames(Settled));
        REQUIRE(game.Is("Rain", ScriptModuleState::Loaded));
        CHECK(session.ModuleCount() == 2);
        auto& scripts = *game.Current().GetSubsystem<ScriptWorldSubsystem>();
        REQUIRE(scripts.ServiceCount() == 1);
        CHECK(game.ReadInt(scripts.Service(0), TicksId) > 0);
        auto drop = game.Current().SpawnActor(DropType);
        REQUIRE(drop);
        REQUIRE(game.Frames(1));
        CHECK(game.Refuses("Rain", rain, ErrorCode::AlreadyExists, "unload it first"));

        REQUIRE(game.Unload("Rain"));
        CHECK(game.Is("Rain", ScriptModuleState::Unloading));
        auto late = game.Current().SpawnActor(DropType);
        CHECK(!late && late.Error() == ErrorCode::ShuttingDown);
        // 내리는 중에 다시 부르면 그대로 이어 간다.
        REQUIRE(game.Unload("Rain"));
        REQUIRE(game.Frames(Settled));
        CHECK(!game.Has("Rain"));
        CHECK(session.ModuleCount() == 1);
        CHECK(scripts.ServiceCount() == 0);
        CHECK(session.Runtime()->AttachedInstanceCount() == 0);
        CHECK(game.Scripts().ProgramGenerationCount() == 1);
    }

    CHECK(logs.Errors() == 0);
}

TEST(ScriptModules_RefusalsLeaveNothing) {
    if (!AcceptsTestModules()) {
        return;
    }

    Logs logs;
    Workshop workshop("refuse");
    REQUIRE(workshop.ready);
    Array<uint8> racing(workshop.allocator);
    Array<uint8> outdated(workshop.allocator);
    Array<uint8> saver(workshop.allocator);
    Array<uint8> storm(workshop.allocator);
    Array<uint8> clash(workshop.allocator);
    Array<uint8> rain(workshop.allocator);
    REQUIRE(workshop.WriteRacing(MainOtherInterface, false, outdated));
    REQUIRE(workshop.WriteRacing(MainProgram, true, racing));
    REQUIRE(workshop.PackAlone("Saver", "Saver.spark", SaverProgram, SaverManifest, saver));
    REQUIRE(workshop.PackRain(rain));
    {
        Compiled compiled(workshop.allocator);
        REQUIRE(compiled.BuildPair(workshop.schema.View(), "Cloud.spark", CloudProgram,
                                   "Storm.spark", StormProgram, StormManifest));
        REQUIRE(workshop.Pack("Storm", compiled.Module(1), compiled.Module(0), storm));
        // 게임의 Main과 같은 경로의 모듈이다.
        Compiled main(workshop.allocator);
        REQUIRE(workshop.Pack(
            "Clash", main.Build(workshop.schema.View(), MainProgram, "Main.spark", MainManifest),
            nullptr, clash));
    }

    {
        Game off(workshop, false);
        REQUIRE(off.started);
        CHECK(off.Refuses("Rain", rain, ErrorCode::PermissionDenied, "sparks.modules.enabled"));
        off.reason.Clear();
        CHECK(off.Modules().LoadFile("Missing.sparkmod", off.reason).Error() ==
              ErrorCode::PermissionDenied);
    }

    Game game(workshop);
    REQUIRE(game.started);
    CHECK(game.Refuses("Other", rain, ErrorCode::InvalidArgument, "contains the module 'Rain'"));
    CHECK(game.Refuses("Racing", outdated, ErrorCode::Unsupported,
                       "another version of the script module 'Main'"));
    CHECK(game.Refuses("Storm", storm, ErrorCode::Unsupported,
                       "'Cloud', which this game does not have"));
    CHECK(game.Refuses("Clash", clash, ErrorCode::AlreadyExists, "'Main'"));
    CHECK(game.Refuses("Saver", saver, ErrorCode::PermissionDenied, "Storage"));
    game.reason.Clear();
    CHECK(game.Modules().LoadFile("Missing.sparkmod", game.reason).Error() == ErrorCode::NotFound);
    CHECK(game.Modules().Unload("Rain", game.reason).Error() == ErrorCode::NotFound);
    // 거부한 뒤에도 맞는 모듈은 들어간다.
    REQUIRE(game.Load("Racing", racing));
    REQUIRE(game.Frames(Settled));
    CHECK(game.Is("Racing", ScriptModuleState::Loaded));
}

// 한 프레임에 함께 넣은 모듈은 부른 순서로 들어간다. 다른 모듈이 쓰는 모듈은 먼저 내리지 못한다.
TEST(ScriptModules_ModulesThatUseEachOther) {
    if (!AcceptsTestModules()) {
        return;
    }

    Logs logs;
    Workshop workshop("chain");
    REQUIRE(workshop.ready);
    Array<uint8> racing(workshop.allocator);
    Array<uint8> cloud(workshop.allocator);
    Array<uint8> storm(workshop.allocator);
    REQUIRE(workshop.WriteRacing(MainProgram, true, racing));
    {
        Compiled compiled(workshop.allocator);
        REQUIRE(compiled.BuildPair(workshop.schema.View(), "Cloud.spark", CloudProgram,
                                   "Storm.spark", StormProgram, StormManifest));
        REQUIRE(workshop.Pack("Cloud", compiled.Module(0), nullptr, cloud));
        REQUIRE(workshop.Pack("Storm", compiled.Module(1), compiled.Module(0), storm));
    }

    Game game(workshop);
    REQUIRE(game.started);
    REQUIRE(game.Load("Cloud", cloud));
    REQUIRE(game.Load("Storm", storm));
    REQUIRE(game.Frames(Settled));
    REQUIRE(game.Is("Cloud", ScriptModuleState::Loaded));
    REQUIRE(game.Is("Storm", ScriptModuleState::Loaded));
    REQUIRE(game.Current().SpawnActor(ThunderType));

    game.reason.Clear();
    CHECK(game.Modules().Unload("Cloud", game.reason).Error() == ErrorCode::Busy);
    CHECK(game.reason.View().Contains("'Storm' uses 'Cloud'"));
    REQUIRE(game.Unload("Storm"));
    // 내리는 중인 모듈을 쓰는 모듈은 받지 않는다. Storm이 끝나기 전에는 Cloud도 내리지 못한다.
    CHECK(game.Modules().Unload("Cloud", game.reason).Error() == ErrorCode::Busy);
    REQUIRE(game.Frames(Settled));
    REQUIRE(game.Unload("Cloud"));
    CHECK(game.Refuses("Storm", storm, ErrorCode::Unsupported, "which is being unloaded"));
    REQUIRE(game.Frames(Settled));
    CHECK(game.Modules().ModuleCount() == 0);
    CHECK(game.Scripts().Session().ModuleCount() == 1);
}

// 게임 쪽 reload는 외부 모듈이 쓰는 interface를 바꾸지 않을 때만 된다.
TEST(ScriptModules_GameReloadKeepsTheInterface) {
    if (!AcceptsTestModules()) {
        return;
    }

    Logs logs;
    Workshop workshop("reload");
    REQUIRE(workshop.ready);
    Array<uint8> racing(workshop.allocator);
    Array<uint8> unused(workshop.allocator);
    REQUIRE(workshop.WriteRacing(MainProgram, true, racing));
    Game game(workshop);
    REQUIRE(game.started);
    REQUIRE(game.Load("Racing", racing));
    REQUIRE(game.Frames(Settled));
    REQUIRE(game.Is("Racing", ScriptModuleState::Loaded));
    auto racer = game.Current().SpawnActor(RacerType);
    REQUIRE(racer);

    REQUIRE(workshop.WriteRacing(MainOtherBody, true, unused));
    REQUIRE(game.Scripts().ReloadProgram());
    REQUIRE(game.Frames(Settled));
    CHECK(game.Is("Racing", ScriptModuleState::Loaded));
    const int64 steps = game.ReadInt(racer.Value(), StepsId);
    REQUIRE(game.Frames(1));
    CHECK(game.ReadInt(racer.Value(), StepsId) == steps + 2);

    REQUIRE(workshop.WriteRacing(MainOtherInterface, true, unused));
    CHECK(game.Scripts().ReloadProgram().Error() == ErrorCode::Unsupported);
    CHECK(logs.Contains("changes the interface of the script module 'Main'"));
    CHECK(logs.Contains("unload 'Racing' first"));
    REQUIRE(game.Unload("Racing"));
    REQUIRE(game.Frames(Settled));
    CHECK(!game.Has("Racing"));
    REQUIRE(game.Scripts().ReloadProgram());
    REQUIRE(game.Frames(Settled));
    CHECK(game.Scripts().Session().LastReload().error == ErrorCode::None);
}

// 첫 World 전에 넣은 모듈은 World가 묶인 뒤에 권한을 보고 들어간다. 권한이 없으면 사유를 남긴다.
TEST(ScriptModules_LoadBeforeTheFirstWorld) {
    if (!AcceptsTestModules()) {
        return;
    }

    Logs logs;
    Workshop workshop("early");
    REQUIRE(workshop.ready);
    Array<uint8> racing(workshop.allocator);
    Array<uint8> rain(workshop.allocator);
    Array<uint8> saver(workshop.allocator);
    REQUIRE(workshop.WriteRacing(MainProgram, true, racing));
    REQUIRE(workshop.PackRain(rain));
    REQUIRE(workshop.PackAlone("Saver", "Saver.spark", SaverProgram, SaverManifest, saver));
    {
        earlyName = "Rain";
        earlyBytes = rain.View();
        Game game(workshop);
        REQUIRE(game.started);
        CHECK(earlyState == ScriptModuleState::Loading);
        REQUIRE(game.Frames(Settled));
        CHECK(game.Is("Rain", ScriptModuleState::Loaded));
        CHECK(game.Current().GetSubsystem<ScriptWorldSubsystem>()->ServiceCount() == 1);
    }

    earlyName = "Saver";
    earlyBytes = saver.View();
    Game game(workshop);
    REQUIRE(game.started);
    CHECK(earlyState == ScriptModuleState::Loading);
    REQUIRE(game.Frames(Settled));
    REQUIRE(game.Is("Saver", ScriptModuleState::Failed));
    ScriptModuleStatus status;
    REQUIRE(game.Modules().FindModule("Saver", status));
    CHECK(status.reason.Contains("Storage"));
    CHECK(logs.Contains("The external script module Saver was not loaded"));
    CHECK(game.Scripts().Session().ModuleCount() == 1);
    REQUIRE(game.Unload("Saver"));
    CHECK(!game.Has("Saver"));
}

// World 사이에 넣은 모듈은 다음 World가 묶인 뒤에 권한을 보고 들어간다.
TEST(ScriptModules_LoadBetweenWorlds) {
    if (!AcceptsTestModules()) {
        return;
    }

    Logs logs;
    Workshop workshop("between");
    REQUIRE(workshop.ready);
    Array<uint8> racing(workshop.allocator);
    Array<uint8> rain(workshop.allocator);
    Array<uint8> saver(workshop.allocator);
    REQUIRE(workshop.WriteRacing(MainProgram, true, racing));
    REQUIRE(workshop.PackRain(rain));
    REQUIRE(workshop.PackAlone("Saver", "Saver.spark", SaverProgram, SaverManifest, saver));
    struct Case {
        StringView name;
        const Array<uint8>& bytes;
        ScriptModuleState state;
    };
    const Case cases[] = {{"Rain", rain, ScriptModuleState::Loaded},
                          {"Saver", saver, ScriptModuleState::Failed}};
    for (const Case& entry : cases) {
        Game game(workshop);
        REQUIRE(game.started);
        REQUIRE(game.Frames(1));
        betweenAccepted = false;
        betweenName = entry.name;
        betweenBytes = entry.bytes.View();
        REQUIRE(game.Travel());
        REQUIRE(game.Frames(Settled));
        CHECK(betweenAccepted);
        CHECK(game.Current().Name() == "Harbor");
        CHECK(game.Is(entry.name, entry.state));
    }
}

// 요청한 적재를 적용하기 전에 맵을 옮겨도 다음 World가 열리고, 등록하지 못하는 모듈만 실패한다.
TEST(ScriptModules_TravelWhileAModuleIsRequested) {
    if (!AcceptsTestModules()) {
        return;
    }

    Logs logs;
    Workshop workshop("travel");
    REQUIRE(workshop.ready);
    Array<uint8> racing(workshop.allocator);
    Array<uint8> rain(workshop.allocator);
    Array<uint8> clash(workshop.allocator);
    REQUIRE(workshop.WriteRacing(MainProgram, true, racing));
    REQUIRE(workshop.PackRain(rain));
    REQUIRE(
        workshop.PackAlone("Rain", "Rain.spark", RainProgram, ClashManifest, clash, RainPackage));
    for (const bool fits : {true, false}) {
        Game game(workshop);
        REQUIRE(game.started);
        REQUIRE(game.Frames(1));
        REQUIRE(game.Load("Rain", fits ? rain : clash));
        REQUIRE(game.Frames(1));
        REQUIRE(game.Scripts().Session().ReloadPending());
        REQUIRE(game.Travel());
        REQUIRE(game.Frames(Settled));
        REQUIRE(game.Scripts().Session().BoundWorld() != nullptr);
        CHECK(game.Current().Name() == "Harbor");
        CHECK(game.Is("Rain", fits ? ScriptModuleState::Loaded : ScriptModuleState::Failed));
        CHECK(game.Scripts().Session().ModuleCount() == (fits ? 2 : 1));
        CHECK(game.Current().GetSubsystem<ScriptWorldSubsystem>()->ServiceCount() ==
              (fits ? 1 : 0));
    }
}

// 서명한 모듈은 키의 권한을 받는다. 다른 외부 모듈을 거쳐 자기에게 없는 권한을 쓰지 못한다.
TEST(ScriptModules_SignedPermissionsDoNotSpread) {
    if (!AcceptsTestModules()) {
        return;
    }

    Logs logs;
    Workshop workshop("signed");
    REQUIRE(workshop.ready);
    Array<uint8> racing(workshop.allocator);
    Array<uint8> cloud(workshop.allocator);
    Array<uint8> storm(workshop.allocator);
    Array<uint8> saver(workshop.allocator);
    REQUIRE(workshop.WriteRacing(MainProgram, true, racing));
    REQUIRE(workshop.PackAlone("Saver", "Saver.spark", SaverProgram, SaverManifest, saver));
    {
        Compiled compiled(workshop.allocator);
        REQUIRE(compiled.BuildPair(workshop.schema.View(), "Cloud.spark", CloudProgram,
                                   "Storm.spark", StormProgram, StormManifest));
        REQUIRE(workshop.Pack("Cloud", compiled.Module(0), nullptr, cloud));
        REQUIRE(workshop.Pack("Storm", compiled.Module(1), compiled.Module(0), storm));
    }

    // 둘째 키만 Storage 권한이 있다.
    const Publisher publisher;
    const auto sign = [&](const Array<uint8>& package, StringView name, usize key,
                          Array<uint8>& out) noexcept {
        return publisher.Sign(package.View(), key, name, Publisher::Version, out);
    };
    Array<uint8> signedCloud(workshop.allocator);
    Array<uint8> plainStorm(workshop.allocator);
    Array<uint8> signedStorm(workshop.allocator);
    Array<uint8> plainSaver(workshop.allocator);
    Array<uint8> signedSaver(workshop.allocator);
    REQUIRE(sign(cloud, "Cloud", 1, signedCloud) && sign(storm, "Storm", 0, plainStorm) &&
            sign(storm, "Storm", 1, signedStorm) && sign(saver, "Saver", 0, plainSaver) &&
            sign(saver, "Saver", 1, signedSaver));
    Game game(workshop);
    REQUIRE(game.started);
    CHECK(game.Refuses("Cloud", signedCloud, ErrorCode::InvalidArgument, ""));
    ScriptModulesSubsystem::SetModuleTrust(&publisher.trust);
    ROCKS_ON_SCOPE_EXIT {
        ScriptModulesSubsystem::SetModuleTrust(nullptr);
    };

    CHECK(game.Refuses("Saver", plainSaver, ErrorCode::PermissionDenied, "Storage"));
    REQUIRE(game.Load("Saver", signedSaver));
    REQUIRE(game.Load("Cloud", signedCloud));
    REQUIRE(game.Frames(Settled));
    REQUIRE(game.Is("Saver", ScriptModuleState::Loaded));
    REQUIRE(game.Is("Cloud", ScriptModuleState::Loaded));
    ScriptModuleStatus status;
    REQUIRE(game.Modules().FindModule("Cloud", status));
    CHECK(status.isSigned && status.permissions == ScriptPermissions::Storage);
    CHECK(status.contentVersion == Publisher::Version);

    CHECK(game.Refuses("Storm", storm, ErrorCode::PermissionDenied, "'Cloud', which has"));
    CHECK(game.Refuses("Storm", plainStorm, ErrorCode::PermissionDenied, "'Cloud', which has"));
    REQUIRE(game.Load("Storm", signedStorm));
    REQUIRE(game.Frames(Settled));
    CHECK(game.Is("Storm", ScriptModuleState::Loaded));
}

// 엔진이 쥐고 놓지 않는 객체가 있으면 한도 뒤에 Stuck이 되고, World가 바뀌면 끝난다.
TEST(ScriptModules_StuckUntilTheWorldChanges) {
    if (!AcceptsTestModules()) {
        return;
    }

    Logs logs;
    Workshop workshop("stuck");
    REQUIRE(workshop.ready);
    Array<uint8> racing(workshop.allocator);
    Array<uint8> rain(workshop.allocator);
    REQUIRE(workshop.WriteRacing(MainProgram, true, racing));
    REQUIRE(workshop.PackRain(rain));
    Game game(workshop);
    REQUIRE(game.started);
    REQUIRE(game.Load("Rain", rain));
    REQUIRE(game.Frames(Settled));
    REQUIRE(game.Is("Rain", ScriptModuleState::Loaded));
    {
        World& world = game.Current();
        // 스크립트 host를 거치지 않고 만든 객체라 host가 끝내지 못한다.
        auto held =
            world.Objects().NewObject<Object>(world.Access(), WeatherType, ObjectHandle(), "Held");
        REQUIRE(held);
        REQUIRE(game.Unload("Rain"));
        REQUIRE(game.Frames(ScriptModulesSubsystem::UnloadFrameLimit - 1));
        CHECK(game.Is("Rain", ScriptModuleState::Unloading));
        REQUIRE(game.Frames(1));
        REQUIRE(game.Is("Rain", ScriptModuleState::Stuck));
        CHECK(logs.Contains("1 objects are still alive: Weather x1"));
        auto late = world.SpawnActor(DropType);
        CHECK(!late && late.Error() == ErrorCode::ShuttingDown);
        REQUIRE(game.Frames(2));
        CHECK(game.Is("Rain", ScriptModuleState::Stuck));
    }

    REQUIRE(game.Travel());
    REQUIRE(game.Frames(Settled));
    CHECK(game.Current().Name() == "Harbor");
    CHECK(!game.Has("Rain"));
    CHECK(game.Scripts().Session().ModuleCount() == 1);
}

namespace {

struct Transcript final : config::ConsoleSink {
    explicit Transcript(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text;
};

} // namespace

TEST(ScriptModules_ConsoleCommands) {
    if (!AcceptsTestModules()) {
        return;
    }

    Logs logs;
    Workshop workshop("console");
    REQUIRE(workshop.ready);
    Array<uint8> racing(workshop.allocator);
    Array<uint8> rain(workshop.allocator);
    REQUIRE(workshop.WriteRacing(MainProgram, true, racing));
    REQUIRE(workshop.PackRain(rain));
    StringBuilder<192> file(workshop.allocator);
    file.AppendFormat("{}/Rain.sparkmod",
                      StringView(workshop.scratch.root, workshop.scratch.rootBytes));
    REQUIRE(ProgramFolderFiles::WriteBytes(file.View(), rain.View()));
    Game game(workshop);
    REQUIRE(game.started);
    // 줄은 다음 프레임의 Sync에서 돈다.
    const auto run = [&game](StringView line, StringView expected) noexcept {
        auto made = SharedPtr<Transcript>::TryMake(game.allocator, game.allocator);
        if (!made || !game.settings.Context().ExecuteConsoleLine(line, made.Value()) ||
            !game.Frames(1)) {
            return FailWith("console", line);
        }

        const StringView text = made.Value()->text.View();
        return text.Contains(expected) || FailWith("console", text);
    };
    CHECK(run("sparks.modules.list", "0 external script modules"));
    CHECK(run("sparks.modules.load", "usage:"));
    CHECK(run("sparks.modules.load Missing.sparkmod", "refused (NotFound)"));
    StringBuilder<256> line(workshop.allocator);
    line.AppendFormat("sparks.modules.load {}", file.View());
    CHECK(run(line.View(), "loading"));
    REQUIRE(game.Frames(Settled));
    CHECK(run("sparks.modules.list", "Rain: Loaded, not signed"));
    CHECK(run("sparks.modules.unload Snow", "refused (NotFound)"));
    CHECK(run("sparks.modules.unload Rain", "unloading"));
    REQUIRE(game.Frames(Settled));
    CHECK(run("sparks.modules.list", "0 external script modules"));
}

} // namespace script_modules_subsystem_tests_file
