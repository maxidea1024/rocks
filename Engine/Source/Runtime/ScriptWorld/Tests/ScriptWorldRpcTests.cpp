#include <Base/Compiler.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/EditorButtons.h>
#include <Object/EditorScriptScope.h>
#include <Object/EditorWriteObserver.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

// World 안에서 자기 기기에서 도는 Sparks RPC의 시험이다(Docs/Design/ScriptRuntime/58-Rpc.ko.md
// rp-D4·rp-D5): 시작 전에 부른 것이 시작 함수 뒤, 첫 Tick 앞에 도는지, 멈춘 Start와 pause에 붙잡힌
// Start, 꺼진 채 만든 Actor, 편집 World의 버튼, 클라이언트 World를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_rpc_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;
constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "RequestDestroy", "id": @{Actor:RequestDestroy}, "deferred": true } ] },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true }
] })";

// Trace는 돈 순서의 십진 기록이다: Awake 1, Start 3(멈췄다 다시 돌면 4), 첫 Tick 9, 나머지는 RPC의
// 본문이다(Awake에서 부른 것 5, Enable에서 부른 것 6, Start에서 부른 것 7, 버튼에서 부른 것 8).
constexpr StringView Program = R"(open class Sender : Actor {
    var Trace: int = 0;
    var Ticked: bool = false;

    @rpc(Server, Reliable) fn Add(digit: int) {
        Trace = Trace * 10 + digit;
    }

    on Awake() {
        Trace = 1;
        Server.Add(5);
    }

    on Enable() {
        Server.Add(6);
    }

    on Tick() {
        if (!Ticked) {
            Ticked = true;
            Trace = Trace * 10 + 9;
        }
    }

    @editorButton fn Press() {
        Server.Add(8);
    }
}

class Starter : Sender {
    on Start() {
        Trace = Trace * 10 + 3;
        Server.Add(7);
    }
}

// 첫 Tick에서 부르고 곧바로 없앤다. 없어질 때 본문이 돌지 않았으면 실패한다.
class Leaver : Sender {
    var Left: bool = false;
    var Zero: int = 0;

    on Destroy() {
        if (Trace != 15697) {
            Trace = Math.Div(1, Zero);
        }
    }

    on Tick() {
        if (!Left) {
            Left = true;
            Server.Add(7);
            RequestDestroy();
        }
    }
}

// Awake에서 부른 뒤 Enable이 실패한다.
class Breaker : Sender {
    var Zero: int = 0;

    on Enable() {
        Trace = Math.Div(1, Zero);
    }
}

// Start hook 자리는 멈출 수 있는 Hold로 바꾼다.
class Holder : Sender {
    on Start() {
    }

    async fn Hold() {
        Trace = Trace * 10 + 3;
        Server.Add(7);
        await NextTick();
        Trace = Trace * 10 + 4;
    }
}

// 자기 Start가 없는 Component도 소유 Actor의 순서 안에 선다.
class Part : ScriptableComponent {
    var Trace: int = 0;

    @rpc(Server) fn Add(digit: int) {
        Trace = Trace * 10 + digit;
    }

    on Enable() {
        Server.Add(6);
    }

    on Tick() {
        if (Trace == 6) {
            Server.Add(9);
        }
    }
}
)";

constexpr TypeId SenderType{0, 0xd01};
constexpr TypeId StarterType{0, 0xd02};
constexpr TypeId HolderType{0, 0xd03};
constexpr TypeId PartType{0, 0xd04};
constexpr TypeId LeaverType{0, 0xd05};
constexpr TypeId BreakerType{0, 0xd06};
constexpr Guid TraceId{0, 0xd11};
constexpr Guid PartTraceId{0, 0xd13};
constexpr Guid PressId{0, 0xd14};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Sender", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Starter", "id": "00000000000000000000000000000d02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Holder", "id": "00000000000000000000000000000d03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Part", "id": "00000000000000000000000000000d04", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Leaver", "id": "00000000000000000000000000000d05", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Breaker", "id": "00000000000000000000000000000d06", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Leaver.Left", "id": "00000000000000000000000000000d15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Breaker.Zero", "id": "00000000000000000000000000000d16", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Leaver.Zero", "id": "00000000000000000000000000000d17", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Sender.Trace", "id": "00000000000000000000000000000d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Sender.Ticked", "id": "00000000000000000000000000000d12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Part.Trace", "id": "00000000000000000000000000000d13", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Sender.Press", "id": "00000000000000000000000000000d14", "aliases": [], "retired": false }
] })json";

const WorldSubsystemType Subsystems[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일·session과 World 한 벌이다. 소멸은 World 끝내기 → session → 타입 순이다.
struct Fixture {
    explicit Fixture(WorldKind kind = WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
        prepared = Prepare() && Open(kind);
    }

    ~Fixture() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            CHECK(session.EndWorld(*world).IsOk());
            world.Reset();
        }

        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    bool Prepare() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        const sparks::BytecodeModule* const module =
            compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        auto& hooks = const_cast<sparks::BytecodeModule*>(module)->hooks;
        const sparks::BytecodeClass& holder = module->classes[ClassNamed(*module, "Holder")];
        for (uint32 hook = holder.firstHook; hook < holder.firstHook + holder.hookCount; ++hook) {
            if (hooks[hook].kind == sparks::BytecodeHookKind::Start) {
                hooks[hook].function = FunctionNamed(*module, "Holder.Hold");
            }
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    bool Open(WorldKind kind) noexcept {
        WorldDesc desc;
        desc.name = "ScriptRpc";
        desc.context = {0x53525043ull, 1};
        desc.kind = kind;
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = Subsystems;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        if (auto initialized = world->Initialize(); !initialized) {
            return FailWith("initialize", ErrorCodeName(initialized.Error()));
        }

        return kind == WorldKind::Editor || world->BeginPlay().IsOk() ||
               FailWith("world", "BeginPlay");
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk();
    }

    bool TraceIs(ObjectHandle object, Guid field, int64 expected) noexcept {
        FieldValue value(allocator);
        const PathStep step{field};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (value.signedInteger == expected) {
            return true;
        }

        StringBuilder<64> text(allocator);
        text.AppendFormat("{} instead of {}", value.signedInteger, expected);
        return FailWith("trace", text.View());
    }

    const sparks::VmSession& Vm() noexcept {
        return session.Runtime()->Session();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    bool prepared = false;
};

} // namespace

// 시작 전에 부른 것은 시작 함수 뒤, 첫 Tick 앞에 부른 순으로 돈다. Start가 부른 것도 그 뒤에 선다.
TEST(ScriptWorldRpc_WaitsUntilTheStartHook) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    auto actor = fixture.world->SpawnActor(StarterType);
    REQUIRE(actor);
    CHECK(fixture.TraceIs(actor.Value(), TraceId, 1));
    CHECK(fixture.Vm().WaitingRpcCount() == 2);
    REQUIRE(fixture.Tick());
    CHECK(fixture.TraceIs(actor.Value(), TraceId, 135679));
    CHECK(fixture.Vm().WaitingRpcCount() == 0);

    // 이미 도는 Actor에 붙인 Component는 자기 시작을 기다린다.
    auto part = fixture.world->AddComponent(actor.Value(), PartType);
    REQUIRE(part);
    CHECK(fixture.TraceIs(part.Value(), PartTraceId, 0));
    CHECK(fixture.Vm().WaitingRpcCount() == 1);
    REQUIRE(fixture.Tick());
    // Tick에서 부른 것은 그 자리의 조각이 끝나고 바로 돈다.
    CHECK(fixture.TraceIs(part.Value(), PartTraceId, 69));
    CHECK(fixture.Vm().WaitingRpcCount() == 0);
    CHECK(fixture.Vm().DroppedRpcs() == 0);
    CHECK(logs.Warnings() == 0);
}

// Start가 멈춰 있어도 기다리던 것은 돈다. 그 Start를 깨울 호출일 수 있다.
TEST(ScriptWorldRpc_RunsWhileTheStartAwaits) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    auto actor = fixture.world->SpawnActor(HolderType);
    REQUIRE(actor);
    REQUIRE(fixture.Tick());
    CHECK(fixture.world->WaitsToStart(actor.Value()));
    CHECK(fixture.TraceIs(actor.Value(), TraceId, 13567));
    REQUIRE(fixture.Tick());
    CHECK(!fixture.world->WaitsToStart(actor.Value()));
    REQUIRE(fixture.Tick());
    CHECK(fixture.TraceIs(actor.Value(), TraceId, 1356749));
    CHECK(logs.Warnings() == 0);
}

// pause에 붙잡힌 Start는 아직 부르지 않았으므로 계속 기다리고, 풀린 프레임에 Start 뒤에 돈다.
// Start가 없는 클래스는 붙잡힐 것이 없어 pause 중에도 돈다.
TEST(ScriptWorldRpc_WaitsForAStartHeldByPause) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.world->SetPaused(true);
    auto actor = fixture.world->SpawnActor(StarterType);
    auto plain = fixture.world->SpawnActor(SenderType);
    REQUIRE((actor && plain));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(fixture.TraceIs(actor.Value(), TraceId, 1));
    CHECK(fixture.TraceIs(plain.Value(), TraceId, 156));
    CHECK(fixture.Vm().WaitingRpcCount() == 2);
    fixture.world->SetPaused(false);
    REQUIRE(fixture.Tick());
    CHECK(fixture.TraceIs(actor.Value(), TraceId, 135679));
    CHECK(fixture.TraceIs(plain.Value(), TraceId, 1569));
    CHECK(fixture.Vm().WaitingRpcCount() == 0);
    CHECK(logs.Warnings() == 0);
}

// 꺼진 채 만든 Actor는 첫 시작 처리까지만 기다린다. 켜질 때를 기다리면 끝없이 기다릴 수 있다.
TEST(ScriptWorldRpc_DisabledActorsDoNotWaitForever) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    World& world = *fixture.world;
    auto actor = world.SpawnActorDeferred(StarterType);
    REQUIRE(actor);
    REQUIRE(world.With<Actor>(actor.Value(),
                              [](Actor& value) noexcept { CHECK(value.SetEnabled(false)); }));
    REQUIRE(world.FinishSpawning(actor.Value()));
    CHECK(fixture.TraceIs(actor.Value(), TraceId, 1));
    CHECK(fixture.Vm().WaitingRpcCount() == 1);
    REQUIRE(fixture.Tick());
    CHECK(fixture.TraceIs(actor.Value(), TraceId, 15));
    CHECK(fixture.Vm().WaitingRpcCount() == 0);
    CHECK(logs.Warnings() == 0);
}

// 기다리다 파괴된 Actor의 호출은 버리고 알린다.
TEST(ScriptWorldRpc_DestroyedActorsDropTheirCalls) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.world->SetPaused(true);
    auto actor = fixture.world->SpawnActor(StarterType);
    REQUIRE(actor);
    REQUIRE(fixture.Tick());
    CHECK(fixture.Vm().WaitingRpcCount() == 2);
    REQUIRE(fixture.world->DestroyActor(actor.Value()));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(fixture.Vm().WaitingRpcCount() == 0);
    CHECK(fixture.Vm().DroppedRpcs() == 2);
    CHECK(logs.Contains("its object was destroyed or isolated before it ran"));
    CHECK(logs.Errors() == 0);
}

// RequestDestroy는 단계 끝에 적용하므로 앞서 부른 것은 돈다.
TEST(ScriptWorldRpc_RunsBeforeARequestedDestroy) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    auto actor = fixture.world->SpawnActor(LeaverType);
    REQUIRE(actor);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(!fixture.world->With<Actor>(actor.Value(), [](Actor&) noexcept {}));
    CHECK((fixture.Vm().DroppedRpcs() == 0 && fixture.Vm().Faults().IsEmpty()));
    CHECK((logs.Warnings() == 0 && logs.Errors() == 0));
}

// 생성 중에 Enable이 실패하면 생성이 실패하고, 만든 뒤에 켜다 실패하면 격리된다(SL 5.1절). 어느
// 쪽이든 Awake에서 부르고 기다리던 것은 돌지 않고, 남지도 않는다.
TEST(ScriptWorldRpc_FaultsInEnable) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    World& world = *fixture.world;
    CHECK(!world.SpawnActor(BreakerType));
    REQUIRE(fixture.Tick());
    CHECK(fixture.Vm().WaitingRpcCount() == 0);
    CHECK((fixture.Vm().Faults().Size() == 1 && fixture.Vm().DroppedRpcs() == 1));

    auto actor = world.SpawnActorDeferred(BreakerType);
    REQUIRE(actor);
    const auto enable = [&](bool enabled) noexcept {
        return world.With<Actor>(actor.Value(),
                                 [&](Actor& value) noexcept { CHECK(value.SetEnabled(enabled)); });
    };
    REQUIRE(enable(false));
    REQUIRE(world.FinishSpawning(actor.Value()));
    REQUIRE(enable(true));
    REQUIRE(fixture.Tick());
    CHECK(fixture.Vm().WaitingRpcCount() == 0);
    CHECK((fixture.Vm().Faults()[0].count == 2 && fixture.Vm().DroppedRpcs() == 3));
    CHECK(fixture.TraceIs(actor.Value(), TraceId, 1));
}

// 클라이언트 World의 서버 RPC는 아직 보내지 못하므로 부를 때 버리고 알린다. 전용 서버에서는 돈다.
TEST(ScriptWorldRpc_FollowsTheWorldRole) {
    {
        Logs logs;
        Fixture fixture;
        REQUIRE(fixture.prepared);
        fixture.world->SetHasAuthority(false);
        auto actor = fixture.world->SpawnActor(SenderType);
        REQUIRE(actor);
        CHECK(fixture.Vm().WaitingRpcCount() == 0);
        CHECK(fixture.Vm().DroppedRpcs() == 2);
        CHECK(logs.Contains("does not run on this machine"));
        REQUIRE(fixture.Tick());
        CHECK(fixture.TraceIs(actor.Value(), TraceId, 19));
    }

    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.world->SetDedicatedServer(true);
    auto actor = fixture.world->SpawnActor(SenderType);
    REQUIRE(actor);
    REQUIRE(fixture.Tick());
    CHECK(fixture.TraceIs(actor.Value(), TraceId, 1569));
    CHECK(logs.Warnings() == 0);
}

#if ROCKS_WITH_EDITOR_DATA
// 편집 World에는 시작 처리가 없다. 버튼이 부른 것은 기다리지 않고 버튼 안에서 돈다.
TEST(ScriptWorldRpc_EditorButtonsDoNotWait) {
    class Observer final : public EditorWriteObserver {
    public:
        Result<void> OnBeforeWrite(ObjectHandle, EditorWriteCertainty) noexcept override {
            return Result<void>::Success();
        }
    };

    Logs logs;
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.prepared);
    World& world = *fixture.world;
    auto actor = world.SpawnActor(SenderType);
    REQUIRE(actor);
    Observer observer;
    {
        EditorScriptScope scope(world.Objects(), observer);
        ObjectAccessScope access(world.Access());
        const EditorButtonOutcome pressed =
            CallEditorButton(world.Objects(), world.Access(), actor.Value(), PressId);
        CHECK(pressed.finished);
    }

    CHECK(fixture.TraceIs(actor.Value(), TraceId, 8));
    CHECK(fixture.Vm().WaitingRpcCount() == 0);
    CHECK(logs.Warnings() == 0);
}
#endif

} // namespace script_world_rpc_tests_file
