#include <Config/Tests/ConfigTestSupport.h>
#include <ConfigTestFixtures/ConfigTestFixtures.module.generated.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptEval/ScriptEvalSubsystem.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <ScriptGame/Tests/ScriptProgramFolder.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <SparksCompiler/ScriptDeclarations.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 보낸 소스를 실제 게임에서 돌리는 시험이다(Docs/Design/SparksRelease.ko.md 8.3절): World에 남는
// 쓰기, 결과의 표기, 컴파일 오류·권한·fault·예산, 돌릴 수 없는 때, reload 뒤, 콘솔 명령.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
using rocks::test::script_game::ProgramFolderFiles;

namespace script_eval_subsystem_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;
// reload 하나가 끝나고도 남는 프레임 수다.
constexpr uint32 Settled = 6;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "World", "id": @{World}, "kind": "object", "functions": [
  { "name": "Service", "id": @{World:Service}, "typeParameters": [ { "name": "T", "constraint": "WorldService" } ], "returns": "T", "pure": true } ] },
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true },
{ "name": "GameplaySettings", "id": @{GameplaySettings}, "kind": "struct", "constructible": false, "fields": [
  { "name": "ScoreLimit", "id": @{GameplaySettings.scoreLimit}, "type": "int64", "access": "read" } ] }
] })";

constexpr StringView MainProgram = R"(class Score : WorldService {
    var Total: int = 5;
    var Late: int = 0;

    fn Add(amount: int): int {
        Total = Total + amount;
        return Total;
    }

    fn SetTo(value: int) {
        Total = value;
    }

    fn AddLater() {
        Launch(Later());
    }

    async fn Later() {
        await NextTick();
        Late = Late + 1;
    }
}

class Coin : Actor {
    var Worth: int = 3;
}

fn Halves(count: int): Array<float> {
    var values: Array<float> = [];
    for (_ in 0..<count) {
        values.Add(0.5);
    }

    return values;
}

fn Third(values: Array<int>): int {
    var copy = values;
    copy[7] = 1;
    return copy.Count;
}

fn Find(ok: bool): Result<int> {
    if (ok) {
        return 4;
    }

    return Error.NotFound;
}
)";

// 본문만 바뀐 판과 공개 선언이 바뀐 판이다.
constexpr StringView BodyFrom = "Total = Total + amount;";
constexpr StringView BodyTo = "Total = Total + amount * 10;";
constexpr StringView ExtraFunction = "\nfn Extra(): int {\n    return 77;\n}\n";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Score", "id": "00000000000000000000000000000f01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Coin", "id": "00000000000000000000000000000f02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Score.Total", "id": "00000000000000000000000000000f11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Score.Late", "id": "00000000000000000000000000000f12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Coin.Worth", "id": "00000000000000000000000000000f21", "aliases": [], "retired": false }
] })json";

constexpr StringView Package =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Score"] })";

constexpr Guid TotalId{0, 0xf11};
constexpr Guid LateId{0, 0xf12};

enum class Bundle {
    Own,
    None,
    Other
};

// 게임 폴더 하나와 거기에 프로그램을 쓰는 도구다.
struct Workshop {
    explicit Workshop(const char* tag) noexcept
        : types(allocator), modules(types, allocator), schema(allocator), game("script-eval", tag) {
        ready = RegisterWorldTypes(modules).IsOk() && RegisterScriptWorldTypes(modules).IsOk() &&
                generated::ConfigTestFixtures::RegisterModuleTypes(modules).IsOk() &&
                ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema) && game.made;
    }

    ~Workshop() {
        CHECK(modules.Unregister().IsOk());
    }

    // program을 컴파일해 목록과 선언 묶음을 쓴다. Other는 다른 프로그램의 묶음을 쓴다.
    bool Write(StringView program, Bundle bundle = Bundle::Own) noexcept {
        Compiled compiled(allocator);
        const sparks::BytecodeModule* const module =
            compiled.Build(schema.View(), program, "Main.spark", Manifest, Package);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        const sparks::BytecodeModule* const list[] = {module};
        ContentHash identity = sparks::HashScriptProgram(list);
        if (bundle == Bundle::Other) {
            ++identity.bytes[0];
        }

        using sparks::DeclarationKind;
        sparks::ScriptDeclarations declarations(allocator);
        Array<uint8> bytes(allocator);
        if (!declarations.Add(DeclarationKind::Schema, 0, "Fixture.sparkbind.json",
                              schema.View()) ||
            !declarations.Add(DeclarationKind::Manifest, 0, "Game/SparksPackage.json5", Package) ||
            !declarations.Add(DeclarationKind::Ids, 0, "Game/Game.rocksids.json", Manifest) ||
            !declarations.Add(DeclarationKind::Module, 0, "Main.spark", program) ||
            !declarations.Write(identity, bytes)) {
            return FailWith("declarations", "write");
        }

        game.declarations = bundle == Bundle::None ? Span<const uint8>() : bytes.View();
        const bool written = game.WriteProgram(list, {});
        game.declarations = {};
        return written;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    ProgramFolderFiles game;
    bool ready = false;
};

const EngineSubsystemType EngineTypes[] = {ScriptGameSubsystem::Type(),
                                           ScriptEvalSubsystem::Type()};
const WorldSubsystemType WorldTypes[] = {ScriptWorldSubsystem::Type()};

// 프로그램이 읽는 설정 struct(GameplaySettings)를 게임의 타입으로 등록한다.
Result<void> RegisterGameTypes(ModuleRegistration& modules) noexcept {
    return generated::ConfigTestFixtures::RegisterModuleTypes(modules);
}

struct Game {
    explicit Game(const Workshop& workshop, bool enabled = true,
                  StringView budget = "100000") noexcept
        : settings(rocks::test::config::DevelopmentRules()), outcome(allocator), reason(allocator) {
        rocks::config::ConfigContext& context = settings.Context();
        const auto assign = [&context](StringView name, StringView value) noexcept {
            return context.AddAssignment(rocks::config::ConfigLayer::Session, "test", name, value)
                .IsOk();
        };
        config.worldSubsystems = WorldTypes;
        config.timeStep = {Frame, 0.25, 8};
        config.defaultMap.name = "Arena";
        EngineConfig engineConfig;
        engineConfig.modules = &rocks::test::ProcessModules();
        engineConfig.subsystems = EngineTypes;
        engineConfig.fixedFrameDeltaSeconds = Frame;
        engineConfig.settings = &context;
        engineConfig.registerModuleTypes = &RegisterGameTypes;
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, config);
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!RegisterScriptGameSettings(context) || !RegisterScriptEvalSettings(context) ||
            !assign("script.program_file", workshop.game.listPath.View()) ||
            !assign("sparks.eval.enabled", enabled ? "true" : "false") ||
            !assign("sparks.eval.budget_instructions", budget) || !context.Sync() ||
            !context.CompleteStartup() || !madeClient || !madeEngine) {
            return;
        }

        client = Move(madeClient.Value());
        engine = Move(madeEngine.Value());
        engineConfig.client = client.Get();
        started = engine->Initialize(engineConfig).IsOk() && Frames(2);
    }

    ~Game() {
        if (engine && engine->GetSubsystem<ScriptGameSubsystem>() != nullptr) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    ScriptSession& Session() noexcept {
        return engine->GetSubsystem<ScriptGameSubsystem>()->Session();
    }

    ScriptEvalSubsystem& Eval() noexcept {
        return *engine->GetSubsystem<ScriptEvalSubsystem>();
    }

    World& Current() noexcept {
        return *Session().BoundWorld();
    }

    bool Frames(uint32 count) noexcept {
        for (uint32 at = 0; at < count; ++at) {
            if (!engine->RunFrame()) {
                return FailWith("frame", "RunFrame");
            }
        }

        return true;
    }

    ErrorCode Run(StringView source, const ScriptEvalOptions& options = {}) noexcept {
        reason.Clear();
        auto ran = Eval().Run(Current(), source, options, outcome, reason);
        return ran ? ErrorCode::None : ran.Error();
    }

    // source가 끝까지 돌고 값의 표기가 value인지다.
    bool Gives(StringView source, StringView value) noexcept {
        const ErrorCode error = Run(source);
        if (error != ErrorCode::None) {
            return FailWith(ErrorCodeName(error), reason.View());
        }

        if (outcome.status != ScriptEvalStatus::Done) {
            return FailWith(ScriptEvalStatusName(outcome.status), outcome.reason.IsEmpty()
                                                                      ? outcome.diagnostics.View()
                                                                      : outcome.reason.View());
        }

        return outcome.value.View() == value || FailWith("value", outcome.value.View());
    }

    // source가 status로 끝나고 까닭이나 진단이 text로 시작하는지다.
    bool Ends(StringView source, ScriptEvalStatus status, StringView text) noexcept {
        const ErrorCode error = Run(source);
        const StringView said = status == ScriptEvalStatus::CompileError
                                    ? outcome.diagnostics.View()
                                    : outcome.reason.View();
        return (error == ErrorCode::None && outcome.status == status && outcome.value.IsEmpty() &&
                said.StartsWith(text, StringComparison::CaseSensitive)) ||
               FailWith(ScriptEvalStatusName(outcome.status), said);
    }

    int64 ReadScore(Guid id) noexcept {
        World& world = Current();
        auto& scripts = *world.GetSubsystem<ScriptWorldSubsystem>();
        if (scripts.ServiceCount() != 1) {
            return -1;
        }

        FieldValue value(allocator);
        const PathStep step{id};
        auto read = PathRead(world.Objects(), world.Access(), scripts.Service(0),
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    SystemAllocator allocator;
    rocks::test::config::ConfigFixture settings;
    GameInstanceConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    ScriptEvalOutcome outcome;
    StringBuilder<512> reason;
    bool started = false;
};

// eval을 뺀 구성(기본 정책의 Release)에는 볼 것이 없다.
bool HasEval() noexcept {
    return build::CurrentScriptPolicy().eval;
}

bool Replaced(StringBuilderBase& out, StringView text, StringView from, StringView to) noexcept {
    const usize at = text.Find(from, StringComparison::CaseSensitive);
    if (at == StringView::NotFound) {
        return false;
    }

    const usize end = at + from.ByteCount();
    out.Append(text.SliceBytes(0, at))
        .Append(to)
        .Append(text.SliceBytes(end, text.ByteCount() - end));
    return !out.HasFailed();
}

} // namespace

// 도는 World의 객체를 읽고 쓰고, 결과를 표기로 돌려준다. 되풀이해도 쌓이는 것이 없다.
TEST(ScriptEval_RunsInTheWorld) {
    if (!HasEval()) {
        return;
    }

    Logs logs;
    Workshop workshop("run");
    REQUIRE(workshop.ready && workshop.Write(MainProgram));
    Game game(workshop);
    REQUIRE(game.started);
    CHECK(game.ReadScore(TotalId) == 5);
    CHECK(game.Gives("World.Service<Score>().Add(2)", "7"));
    CHECK(game.outcome.steps > 0);
    CHECK(game.ReadScore(TotalId) == 7);
    CHECK(game.Gives("let score = World.Service<Score>();\nscore.SetTo(40);", ""));
    CHECK(game.ReadScore(TotalId) == 40);
    CHECK(game.Gives("Halves(3)", "3 items"));
    CHECK(game.Gives("try Find(true)", "4"));
    CHECK(game.Gives("", ""));
    // 객체는 디버거와 같은 이름으로 보인다.
    REQUIRE(game.Run("World.Service<Score>()") == ErrorCode::None);
    CHECK(game.outcome.status == ScriptEvalStatus::Done);
    CHECK(game.outcome.value.View().StartsWith("Main.Score", StringComparison::CaseSensitive));

    // 기다리는 일은 메서드가 시작하고, 보낸 코드가 끝난 뒤에도 돈다.
    CHECK(game.Gives("World.Service<Score>().AddLater();", ""));
    CHECK(game.ReadScore(LateId) == 0);
    REQUIRE(game.Frames(3));
    CHECK(game.ReadScore(LateId) == 1);

    ScriptRuntime& runtime = *game.Session().Runtime();
    const usize bindings = runtime.Host().BindingCount();
    for (uint32 round = 0; round < 40; ++round) {
        REQUIRE(game.Gives("World.Service<Score>().Add(0)", "40"));
    }

    CHECK(runtime.Host().BindingCount() == bindings);
    CHECK(runtime.HeldSnippets() == 0);
    CHECK(logs.Errors() == 0);
}

// 끝나지 못한 까닭마다 상태가 다르다. 앞 단계에서 멈추면 아무것도 바뀌지 않고, 도는 중에 멈추면
// 그때까지 한 쓰기가 남는다.
TEST(ScriptEval_StatusSaysWhatHappened) {
    if (!HasEval()) {
        return;
    }

    Workshop workshop("status");
    REQUIRE(workshop.ready && workshop.Write(MainProgram));
    Game game(workshop);
    REQUIRE(game.started);
    constexpr auto CompileError = ScriptEvalStatus::CompileError;
    constexpr auto Denied = ScriptEvalStatus::Denied;
    constexpr auto Faulted = ScriptEvalStatus::Faulted;
    CHECK(game.Ends("World.Service<Score>().SetTo(1);\nMissing();", CompileError,
                    "2:1: error S0317: "));
    constexpr StringView Limit = "Settings.Get<GameplaySettings>().ScoreLimit";
    CHECK(game.Ends("World.Service<Score>().SetTo(1);\n"
                    "Settings.Get<GameplaySettings>().ScoreLimit",
                    Denied, "the function 'Settings.Get<"));
    CHECK(game.outcome.reason.View().Contains("needs the Configuration permission"));
    CHECK(game.ReadScore(TotalId) == 5);

    // 권한을 주면 돈다.
    CHECK(game.Run(Limit, {ScriptPermissions::Storage, {}}) == ErrorCode::None);
    CHECK(game.outcome.status == ScriptEvalStatus::Denied);
    if (game.Run(Limit, {ScriptPermissions::Configuration, {}}) != ErrorCode::None) {
        CHECK(FailWith("run", game.reason.View()));
    }

    CHECK(game.outcome.status == ScriptEvalStatus::Done && game.outcome.value.View() == "100");

    CHECK(game.Ends("World.Service<Score>().SetTo(6);\nlet zero = 0;\n_ = 7 % zero;", Faulted,
                    "DivideByZero at line 3; "));
    CHECK(game.ReadScore(TotalId) == 6);
    CHECK(game.Ends("try Find(false);", Faulted, "a 'try' failed with NotFound; "));
    // 게임 함수 안의 fault는 그 모듈을 말한다.
    CHECK(game.Ends("Third([1])", Faulted, "IndexOutOfRange in Main, line "));

    // 놓은 코드의 fault 기록은 쌓이지 않는다. 게임 코드의 것은 남는다.
    const usize recorded = game.Session().Runtime()->Session().Faults().Size();
    for (uint32 round = 0; round < 5; ++round) {
        CHECK(game.Ends("let zero = 0;\n_ = 7 % zero;", Faulted, "DivideByZero at line 2; "));
    }

    CHECK(game.Session().Runtime()->Session().Faults().Size() == recorded);

    // 예산은 명령 수다. 멈춘 뒤에도 다음 소스가 돈다.
    CHECK(game.Ends("var total = 0;\nfor (_ in 0..<1000000) {\n    total += 1;\n}\ntotal", Faulted,
                    "BudgetExceeded at line "));
    CHECK(game.outcome.steps <= 100000);
    CHECK(game.Gives("1 + 1", "2"));
}

// 돌릴 수 없는 때에는 오류이고 까닭이 있다.
TEST(ScriptEval_RefusesWhenItCannotRun) {
    if (!HasEval()) {
        return;
    }

    Workshop workshop("refuse");
    REQUIRE(workshop.ready);
    const auto refuses = [&workshop](Bundle bundle, bool enabled, ErrorCode error,
                                     StringView fragment) noexcept {
        if (!workshop.Write(MainProgram, bundle)) {
            return false;
        }

        Game game(workshop, enabled);
        if (!game.started) {
            return FailWith("game", "not started");
        }

        const ErrorCode got = game.Run("1");
        return (got == error && game.reason.View().Contains(fragment)) ||
               FailWith(ErrorCodeName(got), game.reason.View());
    };
    CHECK(refuses(Bundle::Own, false, ErrorCode::PermissionDenied, "sparks.eval.enabled"));
    CHECK(refuses(Bundle::None, true, ErrorCode::NotFound, "--declarations"));
    CHECK(refuses(Bundle::Other, true, ErrorCode::Unsupported, ""));

    REQUIRE(workshop.Write(MainProgram));
    Game game(workshop);
    REQUIRE(game.started);
    // 이 게임의 World가 아니다.
    World other(game.allocator, workshop.types, {});
    game.reason.Clear();
    auto ran = game.Eval().Run(other, "1", {}, game.outcome, game.reason);
    CHECK(!ran && ran.Error() == ErrorCode::InvalidArgument);

    StringBuilder<> large(game.allocator);
    REQUIRE(large.TryAppendRepeated(' ', 64 * 1024 + 1));
    CHECK(game.Run(large.View()) == ErrorCode::CapacityExceeded);
    CHECK(game.Gives("1", "1"));
}

// 프로그램을 다시 읽은 뒤에는 새 코드와 새 선언으로 돈다.
TEST(ScriptEval_FollowsReloads) {
    if (!HasEval()) {
        return;
    }

    Workshop workshop("reload");
    REQUIRE(workshop.ready && workshop.Write(MainProgram));
    Game game(workshop);
    REQUIRE(game.started);
    auto& host = game.engine->GetSubsystem<ScriptGameSubsystem>()->ProgramHost();
    CHECK(game.Gives("World.Service<Score>().Add(1)", "6"));
    CHECK(game.Ends("Extra()", ScriptEvalStatus::CompileError, "1:1: error S0317: "));

    StringBuilder<2048> program(workshop.allocator);
    REQUIRE(Replaced(program, MainProgram, BodyFrom, BodyTo));
    REQUIRE(workshop.Write(program.View()));
    REQUIRE(host.ReloadProgram() && game.Frames(Settled));
    CHECK(game.Gives("World.Service<Score>().Add(1)", "16"));

    program.Append(ExtraFunction);
    REQUIRE(workshop.Write(program.View()));
    REQUIRE(host.ReloadProgram());
    // 적용되기 전에는 앞 프로그램이다.
    CHECK(game.Gives("World.Service<Score>().Add(1)", "26"));
    REQUIRE(game.Frames(Settled));
    CHECK(game.Gives("Extra()", "77"));
    CHECK(game.Gives("World.Service<Score>().Add(1)", "36"));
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

TEST(ScriptEval_ConsoleCommand) {
    if (!HasEval()) {
        return;
    }

    Workshop workshop("console");
    REQUIRE(workshop.ready && workshop.Write(MainProgram));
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
    CHECK(run("sparks.eval", "usage:"));
    CHECK(run("sparks.eval World.Service<Score>().Add(3)", "8\n"));
    CHECK(run("sparks.eval World.Service<Score>().SetTo(9);", "done\n"));
    CHECK(game.ReadScore(TotalId) == 9);
    CHECK(run("sparks.eval Missing()", "1:1: error S0317: "));
    CHECK(run("sparks.eval Settings.Get<GameplaySettings>().ScoreLimit",
              "Denied: the function 'Settings.Get<"));
    CHECK(run("sparks.eval --module Main Halves(2)", "2 items\n"));
    CHECK(run("sparks.eval --module Main", "usage:"));
    CHECK(run("sparks.eval 7 % (World.Service<Score>().Total - 9)",
              "Faulted: DivideByZero at line 1"));
}

} // namespace script_eval_subsystem_tests_file
