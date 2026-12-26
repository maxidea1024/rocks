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
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <stdio.h>

// `actor.AddComponent(type)` 시험이다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.25절 EI4b5):
// ScriptSession의 내장 host 정의 함수가 값으로 고른 component 클래스를 수신 Actor에 붙인다.
// 스크립트 component의 Awake·Enable은 반환 전에 돌고, 엔진 component도 그 Actor 소유로 생기며,
// Awake fault는 `Error.SpawnFailed`다. 다른 모양의 선언은 링크가 거부한다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_add_component_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;
constexpr double Frame = 1.0 / 60.0;

// `Actor.AddComponent`는 ScriptWorldAddComponentFunctionId(0x53574143·0x4144444301)로 선언한다.
constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "AddComponent", "id": "00000000535741430000004144444301", "parameters": [ { "name": "type", "type": "Class<Component>" } ], "returns": "Result<Component>", "effects": [ "spawn" ] } ] },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "SceneComponent", "id": @{SceneComponent}, "kind": "object", "base": "Component" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] }
] })";

// 같은 함수를 인자 없는 `Component?` 반환으로 잘못 선언한 schema다.
constexpr StringView WrongSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "AddComponent", "id": "00000000535741430000004144444301", "returns": "Component?", "effects": [ "spawn" ] } ] },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "SceneComponent", "id": @{SceneComponent}, "kind": "object", "base": "Component" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] }
] })";

// Holder의 Start가 Kind 클래스를 자기에게 붙인다. 성공이면 Made(Counter면 그 값을 Seen에),
// `Error.SpawnFailed`면 Failed다.
constexpr StringView Program = R"(class Counter : ScriptableComponent {
    var Value = 1;

    on Awake() {
        Value = 10;
    }

    on Enable() {
        Value += 1;
    }
}

class Broken : ScriptableComponent {
    on Awake() {
        Assert(false, "broken awake");
    }
}

class Holder : Actor {
    var Kind: Class<Component>? = null;
    var Made: Component? = null;
    var Seen = 0;
    var Failed = 0;

    on Start() {
        if (let chosen = Kind) {
            let result = AddComponent(chosen);
            if (result.Error == Error.SpawnFailed) {
                Failed += 1;
            } else if (let component = result.Value) {
                Made = component;
                if (let counter = component as? Counter) {
                    Seen = counter.Value;
                }
            }
        }
    }
}
)";

constexpr StringView WrongProgram = R"(class Holder : Actor {
    var Kind: Class<Component>? = null;
    var Made: Component? = null;
    var Seen = 0;
    var Failed = 0;

    on Start() {
        Made = AddComponent();
    }
}
)";

constexpr TypeId CounterType{0, 0xF01};
constexpr TypeId BrokenType{0, 0xF02};
constexpr TypeId HolderType{0, 0xF03};
constexpr Guid ValueId{0, 0xF11};
constexpr Guid KindId{0, 0xF31};
constexpr Guid MadeId{0, 0xF32};
constexpr Guid SeenId{0, 0xF33};
constexpr Guid FailedId{0, 0xF34};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000f01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Broken", "id": "00000000000000000000000000000f02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Holder", "id": "00000000000000000000000000000f03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Value", "id": "00000000000000000000000000000f11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Kind", "id": "00000000000000000000000000000f31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Made", "id": "00000000000000000000000000000f32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Seen", "id": "00000000000000000000000000000f33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Failed", "id": "00000000000000000000000000000f34", "aliases": [], "retired": false }
] })json";

// WrongProgram의 manifest다(Holder만 선언한다).
constexpr StringView WrongManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Holder", "id": "00000000000000000000000000000f03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Kind", "id": "00000000000000000000000000000f31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Made", "id": "00000000000000000000000000000f32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Seen", "id": "00000000000000000000000000000f33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Failed", "id": "00000000000000000000000000000f34", "aliases": [], "retired": false }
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
        if (!RegisterScriptWorldTypes(modules)) {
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
        desc.name = "AddComponent";
        desc.context = {0x53574143ull, 1};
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

    // Holder를 만들고 Start 전에(다음 Tick 전) Kind를 kind로 쓴다(실패하면 null).
    ObjectHandle AddHolder(TypeId kind) noexcept {
        auto holder = world->SpawnActor(HolderType);
        if (!holder) {
            return ObjectHandle{};
        }

        FieldValue value(allocator);
        value.kind = ValueKind::ClassReference;
        value.guid = kind;
        const PathStep step{KindId};
        auto written = PathWrite(world->Objects(), world->Access(), holder.Value(),
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return written ? holder.Value() : ObjectHandle{};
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

    // component의 소유 Actor다(실패하면 null).
    ObjectHandle OwnerOf(ObjectHandle component) noexcept {
        auto owner = world->With<Component>(
            component, [](Component& value) noexcept { return value.GetOwner(); });
        return owner ? owner.Value() : ObjectHandle{};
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

// 스크립트 component: Counter의 Awake·Enable이 반환 전에 중첩으로 돌아 Holder가 곧바로 11을 읽는다.
TEST(ScriptWorldAddComponent_ScriptClassRunsNested) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Prepare());
    REQUIRE(fixture.Start());
    const ObjectHandle holder = fixture.AddHolder(CounterType);
    REQUIRE(!holder.IsNull());
    REQUIRE(fixture.world->Tick(Frame));
    CHECK(fixture.IntOf(holder, SeenId) == 11);
    CHECK(fixture.IntOf(holder, FailedId) == 0);
    const ObjectHandle made = fixture.RefOf(holder, MadeId);
    REQUIRE(!made.IsNull());
    CHECK(fixture.OwnerOf(made) == holder);
    CHECK(fixture.Faults() == 0);
}

// 시작을 미룬 스크립트 component는 소유 Actor를 끝내고 프레임이 지나도 hook이 돌지 않는다. 끝내면
// 돈다.
TEST(ScriptWorldAddComponent_HeldStartsWait) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Prepare());
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto actor = world.SpawnActorDeferred(ObjectTypeIdOf<Actor>());
    REQUIRE(actor);
    auto held = world.AddComponentDeferred(actor.Value(), CounterType);
    REQUIRE(held && world.HoldComponentStart(held.Value()));
    REQUIRE(world.FinishSpawning(actor.Value()));
    REQUIRE(world.Tick(Frame));
    CHECK(fixture.IntOf(held.Value(), ValueId) == 1);
    REQUIRE(world.FinishAddingComponent(held.Value()));
    CHECK(fixture.IntOf(held.Value(), ValueId) == 11);
    REQUIRE(world.Tick(Frame));
    CHECK(fixture.IntOf(held.Value(), ValueId) == 11);
    CHECK(fixture.Faults() == 0);
}

// 엔진 component: SceneComponent가 Holder 소유로 생긴다.
TEST(ScriptWorldAddComponent_EngineClassOwnedByReceiver) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Prepare());
    REQUIRE(fixture.Start());
    const ObjectHandle holder = fixture.AddHolder(ObjectTypeIdOf<SceneComponent>());
    REQUIRE(!holder.IsNull());
    REQUIRE(fixture.world->Tick(Frame));
    const ObjectHandle made = fixture.RefOf(holder, MadeId);
    REQUIRE(!made.IsNull());
    CHECK(fixture.OwnerOf(made) == holder);
    CHECK(fixture.world->With<SceneComponent>(made, [](SceneComponent&) noexcept { return true; }));
    CHECK(fixture.IntOf(holder, FailedId) == 0);
    CHECK(fixture.Faults() == 0);
}

// Awake fault: 생성 실패라 `Error.SpawnFailed`이고 원인 Warning을 남긴다. fault는 Broken의 것
// 하나다(부른 조각은 계속한다).
TEST(ScriptWorldAddComponent_AwakeFaultIsSpawnFailed) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Prepare());
    REQUIRE(fixture.Start());
    const ObjectHandle holder = fixture.AddHolder(BrokenType);
    REQUIRE(!holder.IsNull());
    REQUIRE(fixture.world->Tick(Frame));
    CHECK(fixture.IntOf(holder, FailedId) == 1);
    CHECK(fixture.RefOf(holder, MadeId).IsNull());
    CHECK(fixture.Faults() == 1);
    CHECK(logs.Contains("'Actor.AddComponent' of class"));
    CHECK(logs.Contains("it returns Error.SpawnFailed"));
}

// 서술자: 다른 모양으로 선언한 `Actor.AddComponent`는 링크가 거부한다(World 초기화 실패).
TEST(ScriptWorldAddComponent_DeclarationShapeChecked) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Prepare(WrongSchemaText, WrongProgram, WrongManifest));
    CHECK(!fixture.MakeWorld());
    CHECK(logs.Contains("but the script session implements 'x,zs1>R<x>'"));
}

} // namespace script_world_add_component_tests_file
