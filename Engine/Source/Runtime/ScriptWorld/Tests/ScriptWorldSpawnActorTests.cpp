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
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <stdio.h>

// `World.SpawnActor(type, at)` 시험이다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.23절
// EI4b4): ScriptSession의 내장 host 정의 함수가 값으로 고른 Actor 클래스를 at에 만든다. 스크립트
// 클래스의 Awake·Enable은 반환 전에 돌고, 엔진 클래스의 root는 at에 놓이며, Awake fault는
// `Error.SpawnFailed`다. 다른 모양의 선언은 링크가 거부한다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
using world_fixture::SubobjectActor;
namespace script_world_spawn_actor_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;
constexpr double Frame = 1.0 / 60.0;
constexpr double SpawnX = 100.0;
constexpr double SpawnY = 200.0;

// `World.SpawnActor`는 ScriptWorldSpawnActorFunctionId(0x53575341·0x5350415701)로 선언한다.
constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "functions": [
  { "name": "SpawnActor", "id": "00000000535753410000005350415701", "parameters": [ { "name": "type", "type": "Class<Actor>" }, { "name": "at", "type": "Transform" } ], "returns": "Result<Actor>", "effects": [ "spawn" ] } ] }
] })";

// 같은 함수를 인자 없는 `Actor?` 반환으로 잘못 선언한 schema다.
constexpr StringView WrongSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "functions": [
  { "name": "SpawnActor", "id": "00000000535753410000005350415701", "returns": "Actor?", "effects": [ "spawn" ] } ] }
] })";

// Maker의 Start가 Kind 클래스를 at에 만든다. 성공이면 Made(Crate면 그 값을 Seen에),
// `Error.SpawnFailed`면 Failed다.
constexpr StringView Program = R"(class Crate : Actor {
    var Value = 1;

    on Awake() {
        Value = 10;
    }

    on Enable() {
        Value += 1;
    }
}

class Broken : Actor {
    on Awake() {
        Assert(false, "broken awake");
    }
}

class Maker : Actor {
    var Kind: Class<Actor>? = null;
    var Made: Actor? = null;
    var Seen = 0;
    var Failed = 0;

    on Start() {
        if (let chosen = Kind) {
            let result = World.SpawnActor(chosen, Transform(Location: vec3(100.0, 200.0, 0.0)));
            if (result.Error == Error.SpawnFailed) {
                Failed += 1;
            } else if (let actor = result.Value) {
                Made = actor;
                if (let crate = actor as? Crate) {
                    Seen = crate.Value;
                }
            }
        }
    }
}
)";

constexpr StringView WrongProgram = R"(class Maker : Actor {
    var Kind: Class<Actor>? = null;
    var Made: Actor? = null;
    var Seen = 0;
    var Failed = 0;

    on Start() {
        Made = World.SpawnActor();
    }
}
)";

constexpr TypeId CrateType{0, 0xF01};
constexpr TypeId BrokenType{0, 0xF02};
constexpr TypeId MakerType{0, 0xF03};
constexpr Guid KindId{0, 0xF31};
constexpr Guid MadeId{0, 0xF32};
constexpr Guid SeenId{0, 0xF33};
constexpr Guid FailedId{0, 0xF34};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Crate", "id": "00000000000000000000000000000f01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Broken", "id": "00000000000000000000000000000f02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Maker", "id": "00000000000000000000000000000f03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Crate.Value", "id": "00000000000000000000000000000f11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Maker.Kind", "id": "00000000000000000000000000000f31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Maker.Made", "id": "00000000000000000000000000000f32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Maker.Seen", "id": "00000000000000000000000000000f33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Maker.Failed", "id": "00000000000000000000000000000f34", "aliases": [], "retired": false }
] })json";

// WrongProgram의 manifest다(Maker만 선언한다).
constexpr StringView WrongManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Maker", "id": "00000000000000000000000000000f03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Maker.Kind", "id": "00000000000000000000000000000f31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Maker.Made", "id": "00000000000000000000000000000f32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Maker.Seen", "id": "00000000000000000000000000000f33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Maker.Failed", "id": "00000000000000000000000000000f34", "aliases": [], "retired": false }
] })json";

constexpr StringView Package = R"({ name: "Game", sparks: 1, profile: "full" })";

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일·session과 World 한 벌이다. 소멸은 Shutdown → EndWorld → World 소멸 → session → 타입.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
    }

    ~Fixture() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare(StringView schemaText = SchemaText, StringView program = Program,
                 StringView manifest = Manifest) noexcept {
        if (!RegisterScriptWorldTypes(modules) ||
            !generated::WorldTestFixtures::RegisterModuleTypes(modules)) {
            return FailWith("register", "types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), schemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), program, "Main.spark", manifest, Package);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    Result<void> MakeWorld() noexcept {
        WorldDesc desc;
        desc.name = "SpawnActor";
        desc.context = {0x53504143ull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.kind = WorldKind::Game;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        world = Move(created.Value());
        return world->Initialize();
    }

    bool Start() noexcept {
        if (auto made = MakeWorld(); !made) {
            return FailWith("world", ErrorCodeName(made.Error()));
        }

        return world->BeginPlay() ? true : FailWith("world", "BeginPlay");
    }

    // Maker를 만들고 Start 전에(다음 Tick 전) Kind를 kind로 쓴다(실패하면 null).
    ObjectHandle AddMaker(TypeId kind) noexcept {
        auto maker = world->SpawnActor(MakerType);
        if (!maker) {
            return ObjectHandle{};
        }

        FieldValue value(allocator);
        value.kind = ValueKind::ClassReference;
        value.guid = kind;
        const PathStep step{KindId};
        auto written = PathWrite(world->Objects(), world->Access(), maker.Value(),
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return written ? maker.Value() : ObjectHandle{};
    }

    bool Read(ObjectHandle object, Guid id, FieldValue& value) noexcept {
        const PathStep step{id};
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? true : FailWith("read", ErrorCodeName(read.Error()));
    }

    int64 IntOf(ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        return Read(object, id, value) ? value.signedInteger : -1;
    }

    ObjectHandle RefOf(ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        return Read(object, id, value) ? value.reference : ObjectHandle{};
    }

    usize Faults() noexcept {
        return session.Runtime()->Session().Faults().Size();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
};

} // namespace

// 스크립트 클래스: Crate의 Awake·Enable이 반환 전에 중첩으로 돌아 Maker가 곧바로 11을 읽는다.
TEST(ScriptWorldSpawnActor_ScriptClassRunsNested) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Prepare());
    REQUIRE(fixture.Start());
    const ObjectHandle maker = fixture.AddMaker(CrateType);
    REQUIRE(!maker.IsNull());
    REQUIRE(fixture.world->Tick(Frame));
    CHECK(fixture.IntOf(maker, SeenId) == 11);
    CHECK(fixture.IntOf(maker, FailedId) == 0);
    CHECK(!fixture.RefOf(maker, MadeId).IsNull());
    CHECK(fixture.Faults() == 0);
}

// 엔진 클래스: SubobjectActor의 root가 at에 놓인다(SpawnParams::At — 지속 Level).
TEST(ScriptWorldSpawnActor_EngineClassPlacedAt) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Prepare());
    REQUIRE(fixture.Start());
    const ObjectHandle maker = fixture.AddMaker(ObjectTypeIdOf<SubobjectActor>());
    REQUIRE(!maker.IsNull());
    REQUIRE(fixture.world->Tick(Frame));
    const ObjectHandle made = fixture.RefOf(maker, MadeId);
    REQUIRE(!made.IsNull());
    auto root = fixture.world->With<Actor>(
        made, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    auto relative = fixture.world->With<SceneComponent>(
        root.Value(), [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
    REQUIRE(relative);
    CHECK(relative.Value().translation.x == SpawnX);
    CHECK(relative.Value().translation.y == SpawnY);
    CHECK(fixture.Faults() == 0);
}

// Awake fault: 생성 실패라 `Error.SpawnFailed`이고 원인 Warning을 남긴다. fault는 Broken의 것
// 하나다(부른 조각은 계속한다).
TEST(ScriptWorldSpawnActor_AwakeFaultIsSpawnFailed) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Prepare());
    REQUIRE(fixture.Start());
    const ObjectHandle maker = fixture.AddMaker(BrokenType);
    REQUIRE(!maker.IsNull());
    REQUIRE(fixture.world->Tick(Frame));
    CHECK(fixture.IntOf(maker, FailedId) == 1);
    CHECK(fixture.RefOf(maker, MadeId).IsNull());
    CHECK(fixture.Faults() == 1);
    CHECK(logs.Contains("it returns Error.SpawnFailed"));
}

// 서술자: 다른 모양으로 선언한 `World.SpawnActor`는 링크가 거부한다(World 초기화 실패).
TEST(ScriptWorldSpawnActor_DeclarationShapeChecked) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Prepare(WrongSchemaText, WrongProgram, WrongManifest));
    CHECK(!fixture.MakeWorld());
    CHECK(logs.Contains("but the script session implements 'x,zs1,t>R<x>'"));
}

} // namespace script_world_spawn_actor_tests_file
