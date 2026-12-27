#include <Base/InitializerList.h>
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
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <stdio.h>

// host 정의 엔진 함수와 spawn 범위 시험이다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.18절
// b-D2·b-D3·b-D6 — EI4b2). 시험 bridge가 `World.Spawn()`을 DefineHostFunction으로 정의하고, 부름
// 안에서 spawn 범위를 열어 World에 Actor를 만든다. 새 Actor의 Awake·Enable은 부른 조각 안에서
// 중첩으로 돌아 반환 전에 끝나고, Start는 뒤 단계에서 돈다. Awake fault는 null, 상한(조각
// 1,024·단계 8,192·중첩 16)은 부른 조각의 BudgetExceeded다. 범위를 열지 않는 엔진 함수의
// 생성(b-D9)은 World가 스스로 범위를 연다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_spawn_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;
constexpr double Frame = 1.0 / 60.0;

// `World.Spawn`은 C++ 함수가 없는 schema 함수다(안정 ID SpawnFunctionId — 29.18절 b-D2).
constexpr Guid SpawnFunctionId{0, 0xB01};

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "World", "id": @{World}, "kind": "object", "functions": [
  { "name": "Spawn", "id": "00000000000000000000000000000b01", "returns": "Actor?", "effects": [ "spawn" ] } ] }
] })";

// Maker의 Start가 Crate를 만들고 반환 즉시 Awake·Enable이 쓴 값을 읽는다. Burst는 한 조각에서
// 1,025번, Batch는 1,000번 만든다(상한). Chain은 Enable에서 다시 만든다(중첩 깊이).
constexpr StringView Program = R"(class Crate : Actor {
    var Value = 1;

    on Awake() {
        Value = 10;
    }

    on Enable() {
        Value += 1;
    }

    on Start() {
        Value += 100;
    }
}

class Maker : Actor {
    var Seen = 0;
    var Made = 0;

    on Start() {
        if (let crate = World.Spawn() as? Crate) {
            Seen = crate.Value;
            Made += 1;
        }
    }
}

class Broken : Actor {
    on Awake() {
        Assert(false, "broken awake");
    }
}

class Plain : Actor {
}

class Burst : Actor {
    on Start() {
        for (_ in 0..<1025) {
            _ = World.Spawn();
        }
    }
}

class Batch : Actor {
    on Start() {
        for (_ in 0..<1000) {
            _ = World.Spawn();
        }
    }
}

class Chain : Actor {
    on Enable() {
        _ = World.Spawn();
    }
}

class Gear : ScriptableComponent {
    var Value = 1;

    on Awake() {
        Value = 10;
    }

    on Enable() {
        Value += 1;
    }
}
)";

constexpr TypeId CrateType{0, 0xA01};
constexpr TypeId MakerType{0, 0xA02};
constexpr TypeId BrokenType{0, 0xA03};
constexpr TypeId PlainType{0, 0xA04};
constexpr TypeId BurstType{0, 0xA05};
constexpr TypeId BatchType{0, 0xA06};
constexpr TypeId ChainType{0, 0xA07};
constexpr TypeId GearType{0, 0xA08};
constexpr Guid CrateValueId{0, 0xA11};
constexpr Guid GearValueId{0, 0xA12};
constexpr Guid MakerSeenId{0, 0xA21};
constexpr Guid MakerMadeId{0, 0xA22};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Crate", "id": "00000000000000000000000000000a01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Maker", "id": "00000000000000000000000000000a02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Broken", "id": "00000000000000000000000000000a03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Plain", "id": "00000000000000000000000000000a04", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Burst", "id": "00000000000000000000000000000a05", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Batch", "id": "00000000000000000000000000000a06", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Chain", "id": "00000000000000000000000000000a07", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Gear", "id": "00000000000000000000000000000a08", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gear.Value", "id": "00000000000000000000000000000a12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Crate.Value", "id": "00000000000000000000000000000a11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Maker.Seen", "id": "00000000000000000000000000000a21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Maker.Made", "id": "00000000000000000000000000000a22", "aliases": [], "retired": false }
] })json";

constexpr StringView Package = R"({ name: "Game", sparks: 1, profile: "full" })";

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 시험 bridge가 객체를 만드는 방법이다. HostSpawn만 스스로 spawn 범위를 연다. 나머지는 스크립트에
// 드러난 보통 엔진 함수(예 `Ability.SpawnActor`)처럼 World 함수만 부른다.
enum class SpawnerMode : uint8 {
    HostSpawn,
    EngineSpawn,
    EngineDeferred,
    EngineComponent
};

// 시험 bridge: `World.Spawn()`을 정의하고 부름마다 type의 Actor를 만든다(spawn 범위 안).
struct Spawner {
    static Result<void> Install(void* context, ScriptSession&, ScriptRuntime& runtime,
                                StringBuilderBase& reason) noexcept {
        auto& self = *static_cast<Spawner*>(context);
        self.runtime = &runtime;
        ScriptHostFunctionDesc desc;
        desc.owner = TypeIdOf<ScriptWorldContext>();
        desc.id = SpawnFunctionId;
        desc.name = "World.Spawn";
        desc.context = &self;
        desc.bind = &Bind;
        desc.call = &Call;
        if (auto defined = runtime.DefineHostFunction(desc); !defined) {
            reason.Append("World.Spawn could not be defined");
            return defined;
        }

        return Result<void>::Success();
    }

    static Result<uint64> Bind(void* context, StringView, StringView, TypeId,
                               StringBuilderBase&) noexcept {
        ++static_cast<Spawner*>(context)->binds;
        return Result<uint64>::Success(0);
    }

    static sparks::VmFaultKind Call(void* context, uint64 bound,
                                    sparks::VmHostCall& call) noexcept {
        auto& self = *static_cast<Spawner*>(context);
        if (self.instead != nullptr) {
            return self.instead(self.insteadContext, bound, call);
        }

        if (call.Refs().IsEmpty() || self.world == nullptr) {
            return sparks::VmFaultKind::ContractViolation;
        }

        if (self.mode != SpawnerMode::HostSpawn) {
            call.Refs()[0] = self.MakeByEngine();
            return sparks::VmFaultKind::None;
        }

        auto scope = self.runtime->BeginSpawnScope();
        if (!scope) {
            ++self.refused;
            return scope.Error() == ErrorCode::CapacityExceeded
                       ? sparks::VmFaultKind::BudgetExceeded
                       : sparks::VmFaultKind::ContractViolation;
        }

        ++self.calls;
        uint64 value = 0;
        auto spawned = self.world->SpawnActor(self.type);
        if (spawned) {
            self.last = spawned.Value();
            if (auto encoded = self.runtime->Host().ToVm(spawned.Value()); encoded) {
                value = encoded.Value();
            }
        } else {
            ++self.failed;
        }

        if (auto ended = self.runtime->EndSpawnScope(scope.Value()); !ended) {
            return sparks::VmFaultKind::ContractViolation;
        }

        call.Refs()[0] = value;
        return sparks::VmFaultKind::None;
    }

    // 범위를 열지 않고 만든다. 실패는 null(0)이다.
    uint64 MakeByEngine() noexcept {
        ++calls;
        auto made = Make();
        if (!made) {
            ++failed;
            lastError = made.Error();
            return 0;
        }

        last = made.Value();
        // Component는 `World.Spawn`의 결과(Actor)가 아니다.
        if (mode == SpawnerMode::EngineComponent) {
            return 0;
        }

        auto encoded = runtime->Host().ToVm(last);
        return encoded ? encoded.Value() : 0;
    }

    Result<ObjectHandle> Make() noexcept {
        if (mode == SpawnerMode::EngineComponent) {
            return world->AddComponent(owner, type);
        }

        if (mode == SpawnerMode::EngineSpawn) {
            return world->SpawnActor(type);
        }

        auto deferred = world->SpawnActorDeferred(type);
        if (!deferred) {
            return deferred;
        }

        auto finished = world->FinishSpawning(deferred.Value());
        return finished ? Move(deferred) : Result<ObjectHandle>::Failure(finished.Error());
    }

    ScriptRuntime* runtime = nullptr;
    World* world = nullptr;
    SpawnerMode mode = SpawnerMode::HostSpawn;
    ObjectHandle owner; // EngineComponent의 소유 Actor
    ErrorCode lastError = ErrorCode::None;
    TypeId type = CrateType;
    // 있으면 `World.Spawn()`이 만들지 않고 이것을 부른다.
    sparks::VmFaultKind (*instead)(void*, uint64, sparks::VmHostCall&) noexcept = nullptr;
    void* insteadContext = nullptr;
    ObjectHandle last;
    uint32 binds = 0;
    uint32 calls = 0;
    uint32 failed = 0;
    uint32 refused = 0;
};

// 타입·컴파일·session과 World 한 벌이다. 소멸은 소유 순서(계약)를 따른다: Shutdown → EndWorld →
// World 소멸 → session → 타입.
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

    // 컴파일해 session에 더하고 bridge를 붙인 뒤 World를 만들어 시작한다(거짓이면 원인 기록).
    // 편집 World(Editor)는 BeginPlay가 없다.
    bool Start(WorldKind kind = WorldKind::Game) noexcept {
        if (!RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "ScriptWorld types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest, Package);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if (!session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        if (!session.AddExtension({"Spawner", &spawner, &Spawner::Install})) {
            return FailWith("extension", "Spawner");
        }

        WorldDesc desc;
        desc.name = "Spawn";
        desc.context = {0x5350574eull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.kind = kind;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        spawner.world = world.Get();
        if (auto initialized = world->Initialize(); !initialized) {
            return FailWith("initialize", ErrorCodeName(initialized.Error()));
        }

        if (kind == WorldKind::Editor) {
            return true;
        }

        if (auto began = world->BeginPlay(); !began) {
            return FailWith("begin play", ErrorCodeName(began.Error()));
        }

        return true;
    }

    // object의 Start 본문을 VM에 바로 돌린다(편집 World는 수명 hook을 부르지 않는다).
    Result<sparks::VmCallResult> RunStart(ObjectHandle object) noexcept {
        ScriptRuntime& runtime = *session.Runtime();
        auto vm = runtime.Host().ToVm(object);
        if (!vm) {
            return Result<sparks::VmCallResult>::Failure(vm.Error());
        }

        return runtime.Session().RunHook(runtime.Session().Find(vm.Value()),
                                         sparks::BytecodeHookKind::Start, Span<const uint64>(),
                                         Span<const uint64>());
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk();
    }

    ObjectHandle Spawn(TypeId type) noexcept {
        auto spawned = world->SpawnActor(type);
        if (!spawned) {
            FailWith("spawn", ErrorCodeName(spawned.Error()));
            return ObjectHandle{};
        }

        return spawned.Value();
    }

    usize Faults() noexcept {
        return session.Runtime()->Session().Faults().Size();
    }

    // 첫 fault의 종류다(없으면 None).
    sparks::VmFaultKind FirstFault() noexcept {
        auto faults = session.Runtime()->Session().Faults();
        return faults.IsEmpty() ? sparks::VmFaultKind::None : faults[0].kind;
    }

    bool IntIs(ObjectHandle object, Guid id, int64 expected) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (value.signedInteger != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %lld",
                     static_cast<long long>(value.signedInteger));
            return FailWith("value", StringView(text));
        }

        return true;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    Spawner spawner;
    UniquePtr<World> world;
};

} // namespace

// 링크가 `World.Spawn` 참조를 host 정의로 묶고(b-D2), Maker의 Start 안 생성은 Crate의
// Awake·Enable을 반환 전에 중첩으로 돌린다(Seen 11). Crate의 Start는 뒤 단계에서 돈다(111). 모듈을
// 더한 뒤의 정의와 실행 밖 spawn 범위는 거부된다.
TEST(ScriptWorldSpawn_AwakeAndEnableRunNested) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    CHECK(fixture.spawner.binds == 1);
    const ObjectHandle maker = fixture.Spawn(MakerType);
    REQUIRE(!maker.IsNull());
    REQUIRE(fixture.Tick());
    CHECK(fixture.spawner.calls == 1);
    CHECK(fixture.IntIs(maker, MakerSeenId, 11));
    CHECK(fixture.IntIs(maker, MakerMadeId, 1));
    const ObjectHandle crate = fixture.spawner.last;
    REQUIRE(!crate.IsNull());
    CHECK(fixture.IntIs(crate, CrateValueId, 11));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(crate, CrateValueId, 111));
    CHECK(fixture.Faults() == 0);

    ScriptRuntime& runtime = *fixture.session.Runtime();
    CHECK(runtime.BeginSpawnScope().Error() == ErrorCode::WrongContext);
    CHECK(runtime.EndSpawnScope(1).Error() == ErrorCode::InvalidArgument);
    ScriptHostFunctionDesc late;
    late.owner = TypeIdOf<ScriptWorldContext>();
    late.id = Guid{0, 0xB02};
    late.name = "World.Late";
    late.context = &fixture.spawner;
    late.bind = &Spawner::Bind;
    late.call = &Spawner::Call;
    CHECK(runtime.DefineHostFunction(late).Error() == ErrorCode::WrongContext);
    CHECK(logs.Contains("must be defined before any module is added"));
}

// 편집 World에서 도는 스크립트(편집 호출 구간)의 생성은 거부된다(55장 13a-D10): 부른 조각이 fault로
// 끝나고 Actor는 생기지 않는다.
TEST(ScriptWorldSpawn_EditModeRefuses) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Start(WorldKind::Editor));
    CHECK(fixture.session.Runtime()->CurrentEditMode() == ScriptEditMode::World);
    const ObjectHandle maker = fixture.Spawn(MakerType);
    REQUIRE(!maker.IsNull());
    auto ran = fixture.RunStart(maker);
    REQUIRE(ran);
    CHECK(ran.Value().outcome == sparks::VmOutcome::Faulted);
    CHECK(ran.Value().fault.kind == sparks::VmFaultKind::ContractViolation);
    CHECK(fixture.spawner.refused == 1);
    CHECK(fixture.spawner.calls == 0);
    CHECK(fixture.IntIs(maker, MakerMadeId, 0));
    CHECK(logs.Contains("cannot create objects in an edited world"));
}

// 편집 World에서 스크립트가 부른 C++ 함수의 생성(13a-D10): Sparks 클래스는 원인 로그와 함께
// 실패하고 엔진 클래스는 만들어진다. 스크립트 실행 밖의 생성은 그대로 된다.
TEST(ScriptWorldSpawn_EditedWorldEngineSpawn) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Start(WorldKind::Editor));
    const ObjectHandle maker = fixture.Spawn(MakerType);
    REQUIRE(!maker.IsNull());
    fixture.spawner.mode = SpawnerMode::EngineSpawn;
    auto refused = fixture.RunStart(maker);
    REQUIRE(refused);
    CHECK(refused.Value().outcome == sparks::VmOutcome::Returned);
    CHECK(fixture.spawner.failed == 1);
    CHECK(logs.Contains("cannot be created while script code runs in an edited world"));

    fixture.spawner.type = ObjectTypeIdOf<Actor>();
    auto native = fixture.RunStart(maker);
    REQUIRE(native);
    CHECK(fixture.spawner.failed == 1);
    CHECK(!fixture.spawner.last.IsNull());
    CHECK(!fixture.Spawn(CrateType).IsNull());
}

// 생성의 Awake fault는 그 생성의 실패다(SL 8.3절): `World.Spawn()`이 null을 돌려주고 부른 조각은
// 계속된다(Made 0). fault는 Broken의 것 하나다.
TEST(ScriptWorldSpawn_AwakeFaultReturnsNull) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    fixture.spawner.type = BrokenType;
    const ObjectHandle maker = fixture.Spawn(MakerType);
    REQUIRE(!maker.IsNull());
    REQUIRE(fixture.Tick());
    CHECK(fixture.spawner.calls == 1);
    CHECK(fixture.spawner.failed == 1);
    CHECK(fixture.IntIs(maker, MakerMadeId, 0));
    CHECK(fixture.Faults() == 1);
    CHECK(fixture.FirstFault() == sparks::VmFaultKind::AssertFailed);
}

// 한 조각의 생성은 1,024번까지다(b-D6): 1,025번째 생성이 원인 Error와 함께 부른 조각의
// BudgetExceeded다.
TEST(ScriptWorldSpawn_FragmentLimit) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    fixture.spawner.type = PlainType;
    REQUIRE(!fixture.Spawn(BurstType).IsNull());
    REQUIRE(fixture.Tick());
    CHECK(fixture.spawner.calls == ScriptMaxSpawnsPerFragment);
    CHECK(fixture.spawner.refused == 1);
    CHECK(fixture.Faults() == 1);
    CHECK(fixture.FirstFault() == sparks::VmFaultKind::BudgetExceeded);
    CHECK(logs.Contains("more than 1024 spawns in one execution fragment"));
}

// 한 단계(같은 프레임의 Start 묶음)의 생성은 8,192번까지다(b-D6): 9개 Batch가 1,000번씩 만들면
// 9번째 Batch의 193번째 생성이 BudgetExceeded다. 다음 단계에서는 다시 만든다.
TEST(ScriptWorldSpawn_StageLimit) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    fixture.spawner.type = PlainType;
    constexpr uint32 Batches = 9;
    for (uint32 at = 0; at < Batches; ++at) {
        REQUIRE(!fixture.Spawn(BatchType).IsNull());
    }

    REQUIRE(fixture.Tick());
    CHECK(fixture.spawner.calls == ScriptMaxSpawnsPerStage);
    CHECK(fixture.spawner.refused == 1);
    CHECK(fixture.Faults() == 1);
    CHECK(fixture.FirstFault() == sparks::VmFaultKind::BudgetExceeded);
    CHECK(logs.Contains("more than 8192 spawns in one script stage"));

    fixture.spawner.type = CrateType;
    const ObjectHandle maker = fixture.Spawn(MakerType);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(maker, MakerMadeId, 1));
}

// 생성 중 Enable이 다시 만드는 사슬은 spawn 범위 16단까지다(b-D3): 17번째 범위가 거부되어 가장 안쪽
// Chain의 Enable이 BudgetExceeded로 fault하고 그 생성만 실패한다.
TEST(ScriptWorldSpawn_NestingLimit) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    fixture.spawner.type = ChainType;
    REQUIRE(!fixture.Spawn(ChainType).IsNull());
    CHECK(fixture.spawner.calls == sparks::VmMaxSpawnNesting);
    CHECK(fixture.spawner.refused == 1);
    CHECK(fixture.spawner.failed == 1);
    CHECK(fixture.Faults() == 1);
    CHECK(fixture.FirstFault() == sparks::VmFaultKind::BudgetExceeded);
    CHECK(logs.Contains("spawns nest deeper than 16"));
}

// 스크립트가 부른 엔진 함수의 생성도 같다(b-D9): 범위를 열지 않아도 World가 열어 Crate의 Awake·
// Enable이 부른 조각 안에서 돌고 반환 전에 끝난다. 만들기와 깨우기를 나눠도 같다.
TEST(ScriptWorldSpawn_EngineFunctionRunsNested) {
    for (const SpawnerMode mode : {SpawnerMode::EngineSpawn, SpawnerMode::EngineDeferred}) {
        Logs logs;
        Fixture fixture;
        REQUIRE(fixture.Start());
        fixture.spawner.mode = mode;
        const ObjectHandle maker = fixture.Spawn(MakerType);
        REQUIRE(!maker.IsNull());
        REQUIRE(fixture.Tick());
        CHECK(fixture.spawner.calls == 1);
        CHECK(fixture.spawner.failed == 0);
        CHECK(fixture.IntIs(maker, MakerSeenId, 11));
        CHECK(fixture.IntIs(maker, MakerMadeId, 1));
        const ObjectHandle crate = fixture.spawner.last;
        REQUIRE(!crate.IsNull());
        REQUIRE(fixture.Tick());
        CHECK(fixture.IntIs(crate, CrateValueId, 111));
        CHECK(fixture.Faults() == 0);
    }
}

// 미뤄 만든 Actor를 나중 조각에서 깨운다: 실행 밖에서 붙인 instance도 깨우는 범위로 옮겨 hook이
// 돈다.
TEST(ScriptWorldSpawn_EngineFinishesWhatWasMadeOutside) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto waiting = fixture.world->SpawnActorDeferred(CrateType);
    REQUIRE(waiting);
    struct Finisher {
        static sparks::VmFaultKind Call(void* context, uint64, sparks::VmHostCall& call) noexcept {
            auto& self = *static_cast<Finisher*>(context);
            self.finished = self.world->FinishSpawning(self.actor).IsOk();
            call.Refs()[0] = 0;
            return sparks::VmFaultKind::None;
        }

        World* world = nullptr;
        ObjectHandle actor;
        bool finished = false;
    } finisher{fixture.world.Get(), waiting.Value()};
    fixture.spawner.instead = &Finisher::Call;
    fixture.spawner.insteadContext = &finisher;
    REQUIRE(!fixture.Spawn(MakerType).IsNull());
    REQUIRE(fixture.Tick());
    CHECK(finisher.finished);
    CHECK(fixture.IntIs(waiting.Value(), CrateValueId, 11));
    CHECK(fixture.Faults() == 0);
}

// 엔진 함수가 스크립트 Component를 더해도 Awake·Enable이 반환 전에 끝난다.
TEST(ScriptWorldSpawn_EngineFunctionAddsComponents) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    fixture.spawner.mode = SpawnerMode::EngineComponent;
    fixture.spawner.type = GearType;
    const ObjectHandle maker = fixture.Spawn(MakerType);
    REQUIRE(!maker.IsNull());
    fixture.spawner.owner = maker;
    REQUIRE(fixture.Tick());
    CHECK(fixture.spawner.calls == 1);
    CHECK(fixture.spawner.failed == 0);
    REQUIRE(!fixture.spawner.last.IsNull());
    CHECK(fixture.IntIs(fixture.spawner.last, GearValueId, 11));
    CHECK(fixture.Faults() == 0);
}

// 엔진 함수의 생성은 생성 수 상한에 세지 않는다: 한 조각에서 1,025번 만들어도 된다. 생성 hook의
// fault는 엔진 함수에 생성 실패로 가고 부른 조각은 계속된다.
TEST(ScriptWorldSpawn_EngineFunctionIsNotCounted) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    fixture.spawner.mode = SpawnerMode::EngineSpawn;
    fixture.spawner.type = PlainType;
    REQUIRE(!fixture.Spawn(BurstType).IsNull());
    REQUIRE(fixture.Tick());
    CHECK(fixture.spawner.calls == ScriptMaxSpawnsPerFragment + 1);
    CHECK(fixture.spawner.failed == 0);
    CHECK(fixture.Faults() == 0);

    fixture.spawner.type = BrokenType;
    const ObjectHandle maker = fixture.Spawn(MakerType);
    REQUIRE(fixture.Tick());
    CHECK(fixture.spawner.failed == 1);
    CHECK(fixture.IntIs(maker, MakerMadeId, 0));
    CHECK(fixture.Faults() == 1);
    CHECK(fixture.FirstFault() == sparks::VmFaultKind::AssertFailed);
}

// 깊이 상한은 엔진 함수의 생성에도 걸린다: 17번째 생성이 CapacityExceeded로 실패하고 만들던 Actor는
// 남지 않는다. 엔진 함수의 실패라 부른 조각은 fault하지 않는다.
TEST(ScriptWorldSpawn_EngineFunctionNestingLimit) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.Start());
    fixture.spawner.mode = SpawnerMode::EngineSpawn;
    fixture.spawner.type = ChainType;
    REQUIRE(!fixture.Spawn(ChainType).IsNull());
    CHECK(fixture.spawner.calls == sparks::VmMaxSpawnNesting + 1);
    CHECK(fixture.spawner.failed == 1);
    CHECK(fixture.spawner.lastError == ErrorCode::CapacityExceeded);
    CHECK(fixture.Faults() == 0);
    CHECK(logs.Contains("spawns nest deeper than 16"));
}

} // namespace script_world_spawn_tests_file
