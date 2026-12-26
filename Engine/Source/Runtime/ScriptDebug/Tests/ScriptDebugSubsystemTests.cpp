#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptDebug/ScriptDebugSubsystem.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <ScriptGame/Tests/ScriptProgramFolder.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "ScriptDebugAdapter.h"

// 실제 Engine과 World의 스크립트를 디버거로 멈추는 시험이다(Docs/Design/SparksDebugger.ko.md 5절,
// DB4). 주 스레드가 게임이고 다른 스레드가 adapter다. 순서는 메시지가 만든다.

namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

using namespace rocks;
using namespace rocks::test::script_debug;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_debug_subsystem_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true }
] })";

constexpr StringView Program = R"(class Walker : Actor {
    var Trace: int = 2;
    var Title: string = "one";

    on Start() {
        Trace = Trace + 1;
        Title = "two";
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000c01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Trace", "id": "00000000000000000000000000000c11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Title", "id": "00000000000000000000000000000c12", "aliases": [], "retired": false }
] })json";

constexpr TypeId WalkerType{0, 0xc01};
constexpr Guid WalkerTraceId{0, 0xc11};

ObjectHandle spawnedWalker;

Result<void> SpawnWalker(World& world, PreparedLevel*, void*) noexcept {
    auto spawned = world.SpawnActor(WalkerType);
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    spawnedWalker = spawned.Value();
    return Result<void>::Success();
}

struct ProgramFolder : test::script_game::ProgramFolderFiles {
    explicit ProgramFolder(const char* tag) noexcept
        : ProgramFolderFiles("script-debug", tag), types(allocator), modules(types, allocator),
          schema(allocator) {
        if (!made || !RegisterWorldTypes(modules).IsOk() ||
            !ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return;
        }

        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module != nullptr) {
            const sparks::BytecodeModule* written[] = {module};
            ready = WriteProgram(written, {});
        } else {
            static_cast<void>(FailWith("compile", compiled.FirstDiagnostic()));
        }
    }

    ~ProgramFolder() noexcept {
        CHECK(modules.Unregister().IsOk());
    }

    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    bool ready = false;
};

// 디버거가 붙지 못하면 게임이 기다리기를 그만둔다(시험이 멈추는 대신 실패한다).
class GiveUpWithAdapter final : public EngineLoopHooks {
public:
    explicit GiveUpWithAdapter(const Adapter& adapter) noexcept : adapter_(adapter) {
    }

    bool IsExitPending(Engine&) noexcept override {
        return adapter_.IsLost();
    }

private:
    const Adapter& adapter_;
};

struct Game {
    Game(StringView programFile, StringView debug, StringView wait) noexcept {
        spawnedWalker = ObjectHandle();
        game.worldSubsystems = worldSubsystems;
        game.timeStep = {Frame, 0.25, 8};
        game.defaultMap.name = "Arena";
        game.defaultMap.populate = &SpawnWalker;
        nextMap.name = "Harbor";
        nextMap.populate = &SpawnWalker;
        config.modules = &rocks::test::ProcessModules();
        config.subsystems = engineSubsystems;
        config.fixedFrameDeltaSeconds = Frame;
        auto made = UniquePtr<rocks::test::config::ConfigFixture>::TryMake(
            allocator, rocks::test::config::DevelopmentRules());
        if (!made) {
            return;
        }

        settings = Move(made.Value());
        rocks::config::ConfigContext& context = settings->Context();
        const auto assign = [&context](StringView name, StringView value) {
            return context.AddAssignment(rocks::config::ConfigLayer::Session, "test", name, value)
                .IsOk();
        };
        configured = RegisterScriptGameSettings(context).IsOk() &&
                     RegisterScriptDebugSettings(context).IsOk() &&
                     assign("script.program_file", programFile) && assign("script.debug", debug) &&
                     assign("script.debug_wait", wait) && context.Sync().IsOk() &&
                     context.CompleteStartup().IsOk();
        config.settings = &context;
    }

    ~Game() {
        Stop();
        engine.Reset();
        client.Reset();
    }

    bool Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!configured || !madeClient || !madeEngine) {
            return false;
        }

        client = Move(madeClient.Value());
        engine = Move(madeEngine.Value());
        config.client = client.Get();
        started = engine->Initialize(config).IsOk();
        return started;
    }

    void Stop() noexcept {
        if (started) {
            started = false;
            CHECK(engine->Shutdown().IsOk());
        }
    }

    ScriptDebugSubsystem& Debug() noexcept {
        return *engine->GetSubsystem<ScriptDebugSubsystem>();
    }

    bool OpenNext() noexcept {
        return client
            ->WithInstance(
                [this](GameInstance& instance) noexcept { return instance.OpenWorld(nextMap); })
            .IsOk();
    }

    int64 Trace() noexcept {
        World* const world = engine->GetSubsystem<ScriptGameSubsystem>()->Session().BoundWorld();
        FieldValue value(allocator);
        const PathStep step{WalkerTraceId};
        return world != nullptr && PathRead(world->Objects(), world->Access(), spawnedWalker,
                                            PropertyPath{Span<const PathStep>(&step, 1)}, value)
                   ? value.signedInteger
                   : -1;
    }

    const WorldSubsystemType worldSubsystems[1] = {ScriptWorldSubsystem::Type()};
    const EngineSubsystemType engineSubsystems[2] = {ScriptGameSubsystem::Type(),
                                                     ScriptDebugSubsystem::Type()};
    SystemAllocator allocator;
    UniquePtr<rocks::test::config::ConfigFixture> settings;
    GameInstanceConfig game;
    MapDesc nextMap;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    bool configured = false;
    bool started = false;
};

} // namespace

// 디버거가 붙기를 기다린 게임은 첫 Start에서 멈춘다. 객체의 스크립트 필드와 엔진 필드를 함께 보고
// 바꾸며, 다음 레벨에서도 같은 breakpoint가 멈춘다.
TEST(ScriptDebugSubsystem_StopsInTheFirstStart) {
    Logs logs;
    ProgramFolder folder("start");
    REQUIRE(folder.ready);
    Game game(folder.listPath.View(), "true", "true");
    REQUIRE(game.configured);
    Adapter adapter([](Adapter& at) noexcept {
        at.Expect(at.peer.kind.View() == "Game", __LINE__);
        static_cast<void>(at.Event("started", __LINE__));
        at.Must(R"("command":"setBreakpoints","path":"Main","breakpoints":[{"line":6}])", __LINE__);
        at.Must(R"("command":"start")", __LINE__);

        at.Stopped("breakpoint", 6, __LINE__);
        const JsonValue locals = at.Must(R"("command":"locals","stack":0,"frame":0)", __LINE__);
        const JsonValue self = Adapter::Variable(locals, "this");
        at.Expect(Adapter::Field(self, "value").StartsWith("Main.Walker") &&
                      Adapter::Whole(self, "ref") == 1,
                  __LINE__);
        const JsonValue members =
            at.Must(R"("command":"children","ref":1,"first":0,"count":100)", __LINE__);
        at.Expect(Adapter::Field(Adapter::Variable(members, "Trace"), "value") == "2" &&
                      Adapter::Field(Adapter::Variable(members, "Title"), "value") == "\"one\"" &&
                      Adapter::Field(Adapter::Variable(members, "SavesWithWorld"), "type") ==
                          "bool" &&
                      Adapter::Field(Adapter::Variable(members, "Tags"), "value") == "0 items",
                  __LINE__);
        // 스크립트 필드는 한 번만 보인다.
        uint32 traces = 0;
        const JsonValue list = members.Find("variables");
        for (usize index = 0; index < list.Size(); ++index) {
            traces += Adapter::Field(list.At(index), "name") == "Trace" ? 1u : 0u;
        }

        at.Expect(traces == 1, __LINE__);
        at.Must(R"("command":"setField","ref":1,"name":"Trace","value":"40")", __LINE__);
        at.Must(R"("command":"setField","ref":1,"name":"SavesWithWorld","value":"true")", __LINE__);
        at.Expect(!Adapter::IsOk(
                      at.Ask(R"("command":"setField","ref":1,"name":"EntityGuid","value":"none")")),
                  __LINE__);
        const JsonValue changed =
            at.Must(R"("command":"children","ref":1,"first":0,"count":100)", __LINE__);
        at.Expect(Adapter::Field(Adapter::Variable(changed, "Trace"), "value") == "40" &&
                      Adapter::Field(Adapter::Variable(changed, "SavesWithWorld"), "value") ==
                          "true",
                  __LINE__);
        const JsonValue world = at.Must(R"("command":"world")", __LINE__).Find("world");
        at.Expect(Adapter::Field(world, "name") == "Arena", __LINE__);
        at.Must(R"("command":"continue")", __LINE__);

        at.Stopped("breakpoint", 6, __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
        static_cast<void>(at.Event("ended", __LINE__));
    });
    GiveUpWithAdapter hooks(adapter);
    game.config.hooks = &hooks;
    REQUIRE(adapter.Start());
    REQUIRE(game.Start());
    CHECK(game.Debug().IsBound());
    REQUIRE(game.engine->RunFrame());
    CHECK(game.Trace() == 41);
    CHECK(game.OpenNext());
    REQUIRE(game.engine->RunFrame());
    CHECK(game.Trace() == 3);
    game.Stop();
    adapter.Finish();
    CHECK(ScriptDebugService::Active() == nullptr);
}

// 디버거를 뗀 게임은 다음 레벨에서 다시 기다리지 않는다(`script.debug_wait`는 첫 World만이다).
TEST(ScriptDebugSubsystem_WaitsOnlyBeforeTheFirstWorld) {
    Logs logs;
    ProgramFolder folder("wait-once");
    REQUIRE(folder.ready);
    Game game(folder.listPath.View(), "true", "true");
    REQUIRE(game.configured);
    Adapter adapter([](Adapter& at) noexcept {
        static_cast<void>(at.Event("started", __LINE__));
        at.Must(R"("command":"start")", __LINE__);
    });
    GiveUpWithAdapter hooks(adapter);
    game.config.hooks = &hooks;
    REQUIRE(adapter.Start());
    REQUIRE(game.Start());
    adapter.Finish();
    REQUIRE(game.engine->RunFrame());
    CHECK(game.OpenNext());
    REQUIRE(game.engine->RunFrame()); // 기다리면 여기서 끝나지 않는다
    CHECK(game.Trace() == 3);
    game.Stop();
}

// 디버거를 기다리는 동안 게임을 끝내라는 요청이 오면 기다리지 않는다.
TEST(ScriptDebugSubsystem_ExitEndsTheWait) {
    Logs logs;
    ProgramFolder folder("exit");
    REQUIRE(folder.ready);
    class Closing final : public EngineLoopHooks {
    public:
        bool IsExitPending(Engine&) noexcept override {
            return true;
        }
    } closing;
    Game game(folder.listPath.View(), "true", "true");
    REQUIRE(game.configured);
    game.config.hooks = &closing;
    REQUIRE(game.Start());
    CHECK(game.Debug().IsBound());
    REQUIRE(game.engine->RunFrame());
    CHECK(game.Trace() == 3);
    game.Stop();
}

// 설정이 꺼져 있으면 아무것도 열지 않는다. 편집기처럼 서비스가 이미 있으면 설정과 상관없이 거기에
// 묶이고, 게임이 끝나도 서비스는 남는다.
TEST(ScriptDebugSubsystem_UsesTheServiceOfTheProgram) {
    Logs logs;
    ProgramFolder folder("service");
    REQUIRE(folder.ready);
    {
        Game game(folder.listPath.View(), "false", "false");
        REQUIRE(game.Start());
        CHECK(!game.Debug().IsBound());
        CHECK(ScriptDebugService::Active() == nullptr);
    }

    SystemAllocator allocator;
    ScriptDebugEventPump pump;
    ScriptDebugService service(allocator, pump);
    REQUIRE(service.Open("Castle", "Strata"));
    ScriptDebugService second(allocator, pump);
    CHECK(second.Open("Castle", "Strata").Error() == ErrorCode::AlreadyExists);
    for (uint32 play = 0; play < 2; ++play) {
        Game game(folder.listPath.View(), "false", "false");
        REQUIRE(game.Start()); // 붙은 디버거가 없으므로 기다리지 않는다
        CHECK(game.Debug().IsBound());
        CHECK(service.Controller().IsBound());
        REQUIRE(game.engine->RunFrame());
        CHECK(game.Trace() == 3);
        game.Stop();
        CHECK(!service.Controller().IsBound());
        CHECK(ScriptDebugService::Active() == &service);
    }
}

} // namespace script_debug_subsystem_tests_file
