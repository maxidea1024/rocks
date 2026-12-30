#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldContext.generated.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <ScriptWorld/WorldService.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <stdio.h>

// 게임 밖에서 들어온 모듈을 World 도중에 넣고 빼는 시험이다(Docs/Design/SparksRelease.ko.md
// 7.5·7.6절): reload가 더한 WorldService는 다음 프레임 첫 단계에 만들고 시작한다, 만들지 못한
// 서비스는 그것만 끝난다, EndModuleInstances는 Actor·Component를 먼저 없애고 그 뒤에 스크립트
// 객체와 서비스를 끝낸다, 내리는 모듈의 객체는 새로 만들지 못한다, 외부 모듈의 Actor는 World 상태에
// 담지 않는다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_module_unload_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView Rain[] = {"Rain"};
constexpr StringView Nothing[] = {"Nothing"};

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "scriptExtensible": true },
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true }
] })";

constexpr StringView MainProgram = R"(class Walker : Actor {
    var Steps: int = 0;
}
)";

constexpr StringView MainManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Steps", "id": "00000000000000000000000000000d11", "aliases": [], "retired": false }
] })json";

// 밖에서 들어온 모듈이다. Weather의 Trace는 hook 순서의 십진 기록이다(Awake 1, Enable 2, Start 3).
// Cloud는 World가 만드는 스크립트 객체로 쓴다.
constexpr StringView RainProgram = R"(class Weather : WorldService {
    var Trace: int = 0;
    var Ticks: int = 0;

    on Awake() {
        Trace = Trace * 10 + 1;
    }

    on Enable() {
        Trace = Trace * 10 + 2;
    }

    on Start() {
        Trace = Trace * 10 + 3;
    }

    on Tick() {
        Ticks = Ticks + 1;
    }
}

class Broken : WorldService {
    var Ticks: int = 0;

    on Awake() {
        Ticks = int(uint8(Ticks - 1));
    }
}

class Cloud : WorldService {
    var Size: int = 1;
}

class Drop : Actor {
    var Size: int = 1;
}

class Gauge : ScriptableComponent {
    var Level: int = 1;
}
)";

constexpr StringView RainManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Rain.Weather", "id": "00000000000000000000000000000d02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Rain.Broken", "id": "00000000000000000000000000000d03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Rain.Cloud", "id": "00000000000000000000000000000d04", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Rain.Drop", "id": "00000000000000000000000000000d05", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Rain.Gauge", "id": "00000000000000000000000000000d06", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Rain.Weather.Trace", "id": "00000000000000000000000000000d21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Rain.Weather.Ticks", "id": "00000000000000000000000000000d22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Rain.Broken.Ticks", "id": "00000000000000000000000000000d31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Rain.Cloud.Size", "id": "00000000000000000000000000000d41", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Rain.Drop.Size", "id": "00000000000000000000000000000d51", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Rain.Gauge.Level", "id": "00000000000000000000000000000d61", "aliases": [], "retired": false }
] })json";

constexpr TypeId WalkerType{0, 0xd01};
constexpr TypeId CloudType{0, 0xd04};
constexpr TypeId DropType{0, 0xd05};
constexpr TypeId GaugeType{0, 0xd06};
constexpr Guid TraceId{0, 0xd21};
constexpr Guid TicksId{0, 0xd22};

constexpr StringView WeatherOnly =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Rain.Weather"] })";
constexpr StringView BrokenFirst =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Rain.Broken", "Rain.Weather"] })";

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// Rain 모듈의 상태를 답한다.
struct Standing {
    ScriptModuleStanding rain = ScriptModuleStanding::External;

    static ScriptModuleStanding Query(void* context, StringView path) noexcept {
        return path == "Rain" ? static_cast<const Standing*>(context)->rain
                              : ScriptModuleStanding::Game;
    }
};

struct Fixture {
    explicit Fixture(StringView package = WeatherOnly) noexcept
        : types(allocator), modules(types, allocator), schema(allocator), mainCompiled(allocator),
          rainCompiled(allocator), session(allocator), reason(allocator) {
        prepared = Prepare(package);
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

    bool Prepare(StringView package) noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        main = mainCompiled.Build(schema.View(), MainProgram, "Main.spark", MainManifest);
        rain = rainCompiled.Build(schema.View(), RainProgram, "Rain.spark", RainManifest, package);
        if (main == nullptr || rain == nullptr) {
            return FailWith("compile", main == nullptr ? mainCompiled.FirstDiagnostic()
                                                       : rainCompiled.FirstDiagnostic());
        }

        session.SetModuleStandingSource({&Standing::Query, &standing});
        return session.AddModule(*main, reason) || FailWith("module", reason.View());
    }

    bool Create() noexcept {
        WorldDesc desc;
        desc.name = "Modules";
        desc.context = {0x4d4f4455ull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        return world->Initialize() || FailWith("world", "initialize");
    }

    bool Open() noexcept {
        return Create() && (world->BeginPlay() || FailWith("world", "start"));
    }

    bool Tick() noexcept {
        return static_cast<bool>(world->Tick(Frame)) || FailWith("world", "tick");
    }

    // Rain을 넣은(withRain) 또는 뺀 프로그램을 요청하고 프레임 하나로 적용한다.
    bool Apply(bool withRain) noexcept {
        const sparks::BytecodeModule* const program[] = {main, rain};
        const Span<const sparks::BytecodeModule* const> asked(program, withRain ? 2 : 1);
        if (!session.RequestReload(asked, sparks::VmReloadExecutions::Cancel) || !Tick()) {
            return FailWith("reload", "request");
        }

        return session.LastReload().error == ErrorCode::None ||
               FailWith("reload", session.LastReload().reason);
    }

    ScriptWorldSubsystem& Scripts() noexcept {
        return *world->GetSubsystem<ScriptWorldSubsystem>();
    }

    int64 ReadInt(ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    // 문맥 객체의 `services`·`serviceTypes`가 subsystem 목록과 같은 순서인지다.
    bool ContextMatches() noexcept {
        auto borrowed =
            world->Objects().Resolve<ScriptWorldContext>(world->Access(), Scripts().Context());
        if (!borrowed || !borrowed.Value().Get()) {
            return FailWith("context", "unreachable");
        }

        const ScriptWorldContext& context = *borrowed.Value().Get().Value();
        const Span<const ObjectHandle> held = context.services.View();
        bool same = held.Size() == Scripts().ServiceCount() &&
                    context.serviceTypes.Size() == Scripts().ServiceCount();
        for (usize index = 0; same && index < held.Size(); ++index) {
            same = held[index] == Scripts().Service(index);
        }

        return same || FailWith("context", "order");
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<2048> schema;
    Compiled mainCompiled;
    Compiled rainCompiled;
    const sparks::BytecodeModule* main = nullptr;
    const sparks::BytecodeModule* rain = nullptr;
    Standing standing;
    ScriptSession session;
    UniquePtr<World> world;
    StringBuilder<256> reason;
    bool prepared = false;
};

} // namespace

TEST(ScriptWorldModules_ServiceAddedDuringPlayStartsNextFrame) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    REQUIRE(fixture.Apply(true));
    CHECK(fixture.Scripts().ServiceCount() == 0);

    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Scripts().ServiceCount() == 1);
    const ObjectHandle weather = fixture.Scripts().Service(0);
    CHECK(fixture.ReadInt(weather, TraceId) == 123);
    CHECK(fixture.ReadInt(weather, TicksId) == 1);
    CHECK(fixture.ContextMatches());

    // 다른 reload를 적용해도 이미 있는 서비스를 다시 만들거나 다시 시작하지 않는다.
    REQUIRE(fixture.Apply(true));
    REQUIRE(fixture.Tick());
    CHECK(fixture.Scripts().ServiceCount() == 1);
    CHECK(fixture.Scripts().Service(0) == weather);
    CHECK(fixture.ReadInt(weather, TraceId) == 123);
    CHECK(fixture.ReadInt(weather, TicksId) == 3);
}

// Play 전의 World에 더한 서비스는 만들기만 하고, BeginPlay가 시작한다.
TEST(ScriptWorldModules_ServiceAddedBeforePlayWaitsForBeginPlay) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Create());
    REQUIRE(fixture.Apply(true));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Scripts().ServiceCount() == 1);
    const ObjectHandle weather = fixture.Scripts().Service(0);
    CHECK(fixture.ReadInt(weather, TraceId) == 12);
    CHECK(fixture.ReadInt(weather, TicksId) == 0);
    REQUIRE(fixture.world->BeginPlay());
    CHECK(fixture.ReadInt(weather, TraceId) == 123);
}

TEST(ScriptWorldModules_FailedServiceEndsAlone) {
    Logs logs;
    Fixture fixture(BrokenFirst);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    auto walker = fixture.world->SpawnActor(WalkerType);
    REQUIRE(walker);
    REQUIRE(fixture.Apply(true));
    REQUIRE(fixture.Tick());
    CHECK(logs.Contains("its Awake hook faulted"));
    REQUIRE(fixture.Scripts().ServiceCount() == 1);
    CHECK(fixture.ReadInt(fixture.Scripts().Service(0), TraceId) == 123);
    CHECK(fixture.ContextMatches());
    // Walker와 Weather만 붙어 있다.
    CHECK(fixture.session.Runtime()->AttachedInstanceCount() == 2);
    REQUIRE(fixture.Tick());
    CHECK(fixture.Scripts().ServiceCount() == 1);
}

TEST(ScriptWorldModules_EndModuleInstancesThenRemove) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    REQUIRE(fixture.Apply(true));
    REQUIRE(fixture.Tick());
    World& world = *fixture.world;
    ScriptWorldSubsystem& scripts = fixture.Scripts();
    auto walker = world.SpawnActor(WalkerType);
    auto drop = world.SpawnActor(DropType);
    REQUIRE(walker && drop);
    auto gauge = world.AddComponent(walker.Value(), GaugeType);
    REQUIRE(gauge);
    auto cloud = world.CreateScriptObject(CloudType, scripts.Context(), {});
    REQUIRE(cloud);
    CHECK(scripts.ScriptObjectCount() == 1);
    CHECK(scripts.EndModuleInstances(Nothing).Value() == 0);

    // 남은 객체가 있으면 지우지 못한다.
    const sparks::BytecodeModule* const program[] = {fixture.main};
    REQUIRE(fixture.session.RequestReload(program, sparks::VmReloadExecutions::Cancel));
    REQUIRE(fixture.Tick());
    CHECK(fixture.session.LastReload().error == ErrorCode::Unsupported);

    // 처음에는 Actor와 Component의 파괴만 요청한다. 서비스와 스크립트 객체는 그 정리가 끝날 때까지
    // 산다.
    fixture.standing.rain = ScriptModuleStanding::Closing;
    auto left = scripts.EndModuleInstances(Rain);
    REQUIRE(left);
    CHECK(left.Value() == 4);
    CHECK(scripts.ServiceCount() == 1);
    CHECK(scripts.ScriptObjectCount() == 1);
    REQUIRE(fixture.Tick());
    CHECK(!world.With<Actor>(drop.Value(), [](Actor&) noexcept {}));
    CHECK(world.With<Actor>(walker.Value(), [](Actor&) noexcept {}));

    left = scripts.EndModuleInstances(Rain);
    REQUIRE(left);
    CHECK(left.Value() == 0);
    CHECK(scripts.ServiceCount() == 0);
    CHECK(scripts.ScriptObjectCount() == 0);
    CHECK(fixture.ContextMatches());
    cloud.Value().Reset();

    REQUIRE(fixture.Apply(false));
    CHECK(fixture.session.LastReload().report.removedModules == 1);
    CHECK(fixture.session.ModuleCount() == 1);
    REQUIRE(fixture.Tick());
    CHECK(scripts.ServiceCount() == 0);
    CHECK(fixture.session.Runtime()->AttachedInstanceCount() == 1);
}

TEST(ScriptWorldModules_ClosingModuleMakesNothing) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    REQUIRE(fixture.Apply(true));
    fixture.standing.rain = ScriptModuleStanding::Closing;
    // 닫는 모듈의 서비스는 만들지 않는다.
    REQUIRE(fixture.Tick());
    CHECK(fixture.Scripts().ServiceCount() == 0);
    World& world = *fixture.world;
    auto walker = world.SpawnActor(WalkerType);
    REQUIRE(walker);
    CHECK(world.SpawnActor(DropType).Error() == ErrorCode::ShuttingDown);
    CHECK(world.AddComponent(walker.Value(), GaugeType).Error() == ErrorCode::ShuttingDown);
    CHECK(world.CreateScriptObject(CloudType, fixture.Scripts().Context(), {}).Error() ==
          ErrorCode::ShuttingDown);
    CHECK(logs.Contains("its module Rain is being unloaded"));
    CHECK(fixture.session.Runtime()->AttachedInstanceCount() == 1);
}

TEST(ScriptWorldModules_ExternalActorsAreNotSaved) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    REQUIRE(fixture.Apply(true));
    World& world = *fixture.world;
    auto native = world.SpawnActor<Actor>();
    auto walker = world.SpawnActor(WalkerType);
    auto drop = world.SpawnActor(DropType);
    REQUIRE(native && walker && drop);
    const ObjectHandle all[] = {native.Value(), walker.Value(), drop.Value()};
    for (const ObjectHandle actor : all) {
        CHECK(!world.SavesActor(actor).Value());
        REQUIRE(
            world.With<Actor>(actor, [](Actor& value) noexcept { value.SetSavesWithWorld(true); }));
    }

    CHECK(world.SavesActor(native.Value()).Value());
    CHECK(world.SavesActor(walker.Value()).Value());
    CHECK(!world.SavesActor(drop.Value()).Value());
    // 게임 모듈이면 같은 클래스도 담는다.
    fixture.standing.rain = ScriptModuleStanding::Game;
    CHECK(world.SavesActor(drop.Value()).Value());
    CHECK(!world.SavesActor(ObjectHandle{}));
}

} // namespace script_world_module_unload_tests_file
