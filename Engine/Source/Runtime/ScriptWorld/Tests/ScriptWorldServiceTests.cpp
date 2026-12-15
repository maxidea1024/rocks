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
#include <World/World.h>
#include <stdio.h>

// WorldService 호스트 시험이다(Docs/Design/ScriptRuntime/15-EI3f.ko.md 19.5절 f2b-D8): 패키지
// manifest `services`의 Sparks 클래스마다 World가 instance를 만들고 Awake·Enable(Initialize)·
// Start(BeginPlay)·Tick·FixedTick(프레임)·Disable·Destroy(EndPlay)를 부른다. 정지 Start의 Tick
// 보류, Tick fault 격리, 생성 실패 되돌림, LateTick 거부를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_service_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;
constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "events": [
  { "name": "GameStarted", "id": @{ScriptWorldContext.gameStarted} } ] }
] })";

// Trace는 hook 순서의 십진 기록이다: Awake 1, Enable 2, Start 3(정지 뒤 4), Disable 5, Destroy 6.
// Destroy는 본 순서를 fault 위치로 알린다(정리 뒤 instance가 떨어져 필드를 읽을 수 없다): 시작한
// 뒤의 정리(12356·123456)면 TripEnd, 시작 전 정리(1256)면 TripUnstarted, 그 밖은 TripOrder.
constexpr StringView Program = R"(class Alpha : WorldService {
    var Trace: int = 0;
    var Ticks: int = 0;
    var Fixed: int = 0;
    var Notes: int = 0;

    on Awake() {
        Trace = Trace * 10 + 1;
    }

    on Enable() {
        Trace = Trace * 10 + 2;
    }

    on Start() {
        Trace = Trace * 10 + 3;
    }

    on Tick(dt: float) {
        if (dt > 0.0) {
            Ticks = Ticks + 1;
        }
    }

    on FixedTick(dt: float) {
        if (dt > 0.0) {
            Fixed = Fixed + 1;
        }
    }

    on Disable() {
        Trace = Trace * 10 + 5;
    }

    fn TripEnd(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    fn TripUnstarted(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    fn TripOrder(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    on Destroy() {
        Trace = Trace * 10 + 6;
        if (Trace == 12356) {
            Notes = TripEnd();
        }
        if (Trace == 1256) {
            Notes = TripUnstarted();
        }
        Notes = TripOrder();
    }
}

class Beta : WorldService {
    var Trace: int = 0;
    var Ticks: int = 0;
    var WaitStart = false;
    var TickFault = false;
    var Notes: int = 0;

    on Awake() {
        Trace = Trace * 10 + 1;
    }

    on Enable() {
        Trace = Trace * 10 + 2;
    }

    on Start() {
        Trace = Trace * 10 + 3;
    }

    async fn Hold() {
        Trace = Trace * 10 + 3;
        if (WaitStart) {
            await NextTick();
            Trace = Trace * 10 + 4;
        }
    }

    on Tick() {
        Ticks = Ticks + 1;
        if (TickFault) {
            Notes = Trip();
        }
    }

    fn Trip(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    fn TripEnd(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    fn TripOrder(): int {
        return int(uint8(Ticks - Ticks - 1));
    }

    on Disable() {
        Trace = Trace * 10 + 5;
    }

    on Destroy() {
        Trace = Trace * 10 + 6;
        if (Trace == 12356 || Trace == 123456) {
            Notes = TripEnd();
        }
        Notes = TripOrder();
    }
}

// Awake가 늘 fault다(범위 밖 변환).
class Broken : WorldService {
    var Ticks: int = 0;

    on Awake() {
        Ticks = int(uint8(Ticks - 1));
    }
}

// service는 LateTick을 아직 받지 않는다(f2b-D2).
class Laggard : WorldService {
    var Ticks: int = 0;

    on LateTick() {
        Ticks = Ticks + 1;
    }
}
)";

constexpr TypeId AlphaType{0, 0x901};
constexpr TypeId BetaType{0, 0x902};
constexpr Guid AlphaTraceId{0, 0x911};
constexpr Guid AlphaTicksId{0, 0x912};
constexpr Guid AlphaFixedId{0, 0x913};
constexpr Guid BetaTraceId{0, 0x921};
constexpr Guid BetaTicksId{0, 0x922};
constexpr Guid BetaWaitStartId{0, 0x923};
constexpr Guid BetaTickFaultId{0, 0x924};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Alpha", "id": "00000000000000000000000000000901", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Beta", "id": "00000000000000000000000000000902", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Broken", "id": "00000000000000000000000000000903", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Laggard", "id": "00000000000000000000000000000904", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Alpha.Trace", "id": "00000000000000000000000000000911", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Alpha.Ticks", "id": "00000000000000000000000000000912", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Alpha.Fixed", "id": "00000000000000000000000000000913", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Alpha.Notes", "id": "00000000000000000000000000000914", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Beta.Trace", "id": "00000000000000000000000000000921", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Beta.Ticks", "id": "00000000000000000000000000000922", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Beta.WaitStart", "id": "00000000000000000000000000000923", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Beta.TickFault", "id": "00000000000000000000000000000924", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Beta.Notes", "id": "00000000000000000000000000000925", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Broken.Ticks", "id": "00000000000000000000000000000931", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Laggard.Ticks", "id": "00000000000000000000000000000941", "aliases": [], "retired": false }
] })json";

constexpr StringView TwoServices =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Alpha", "Main.Beta"] })";
constexpr StringView BrokenService =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Alpha", "Main.Broken"] })";
constexpr StringView LateTickService =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Alpha", "Main.Laggard"] })";

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// reload revision의 원문 크기 상한이다(Program보다 넉넉하다).
constexpr usize ProgramBytes = 8192;
// Beta의 Tick hook 머리다(Program에 한 번 나온다 — reload revision이 이 자리를 바꾼다).
constexpr StringView BetaTickHead = "    on Tick() {\n";

// 타입·컴파일·session과 World 한 벌이다(package의 `services`가 만들 service를 정한다). 소멸은 소유
// 순서(계약)를 따른다: Shutdown → EndWorld → World 소멸 → session → 타입.
struct Fixture {
    explicit Fixture(StringView package) noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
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

        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare(StringView package) noexcept {
        if (!RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "ScriptWorld types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest, package);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        // Beta의 Start 자리를 정지할 수 있는 Hold로 바꾼다.
        auto& hooks = const_cast<sparks::BytecodeModule*>(module)->hooks;
        const sparks::BytecodeClass& entry = module->classes[ClassNamed(*module, "Beta")];
        for (uint32 hook = entry.firstHook; hook < entry.firstHook + entry.hookCount; ++hook) {
            if (hooks[hook].kind == sparks::BytecodeHookKind::Start) {
                hooks[hook].function = FunctionNamed(*module, "Beta.Hold");
                return session.AddModule(*module, reason) ? true
                                                          : FailWith("module", reason.View());
            }
        }

        return FailWith("hook", "Beta Start");
    }

    // World를 만든다(Initialize 전).
    bool Make() noexcept {
        WorldDesc desc;
        desc.name = "Services";
        desc.context = {0x53525643ull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.kind = WorldKind::Game;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        return true;
    }

    ScriptWorldSubsystem& Service() noexcept {
        return *world->GetSubsystem<ScriptWorldSubsystem>();
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk();
    }

    // object의 런타임 타입이다(닿지 못하면 빈 TypeId).
    TypeId TypeOf(ObjectHandle object) noexcept {
        auto borrowed = world->Objects().Resolve<Object>(world->Access(), object);
        auto pointer =
            borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
        if (!pointer) {
            return TypeId{};
        }

        const TypeLease type = pointer.Value()->GetType();
        return type.Schema().id;
    }

    Result<int64> ReadInt(ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return Result<int64>::Failure(read.Error());
        }

        return Result<int64>::Success(value.signedInteger);
    }

    bool IntIs(ObjectHandle object, Guid id, int64 expected) noexcept {
        auto read = ReadInt(object, id);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (read.Value() != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %lld", static_cast<long long>(read.Value()));
            return FailWith("value", StringView(text));
        }

        return true;
    }

    Result<void> WriteBool(ObjectHandle object, Guid id, bool flag) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Bool;
        value.boolean = flag;
        const PathStep step{id};
        return PathWrite(world->Objects(), world->Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value);
    }

    // VM fault 기록 중 function(`클래스.함수`)에서 난 것의 수다.
    uint32 FaultsAt(StringView function) noexcept {
        const uint32 index = FunctionNamed(*module, function);
        uint32 count = 0;
        for (const sparks::VmSession::FaultRecord& fault : session.Runtime()->Session().Faults()) {
            count += fault.function == index ? 1 : 0;
        }

        return count;
    }

    // 문맥 객체의 `services` 배열이 subsystem 목록과 같은지다.
    bool ContextHoldsServices() noexcept {
        auto borrowed =
            world->Objects().Resolve<ScriptWorldContext>(world->Access(), Service().Context());
        if (!borrowed || !borrowed.Value().Get()) {
            return FailWith("context", "unreachable");
        }

        const Span<const ObjectHandle> held = borrowed.Value().Get().Value()->services.View();
        if (held.Size() != Service().ServiceCount()) {
            return FailWith("context", "service count");
        }

        for (usize index = 0; index < held.Size(); ++index) {
            if (held[index] != Service().Service(index)) {
                return FailWith("context", "service order");
            }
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
    UniquePtr<World> world;
    bool prepared = false;
};

} // namespace

// Program에서 Beta의 Tick hook 머리를 head로 바꾼 원문을 text에 만들어 빌드한다.
const sparks::BytecodeModule* BuildRevision(Fixture& fixture, Compiled& compiled,
                                            StringBuilderBase& text, StringView head) noexcept {
    const usize at = Program.Find(BetaTickHead, StringComparison::CaseSensitive);
    if (at == StringView::NotFound) {
        static_cast<void>(FailWith("revision", "Beta Tick hook"));
        return nullptr;
    }

    const usize rest = at + BetaTickHead.ByteCount();
    text.Append(Program.SliceBytes(0, at));
    text.Append(head);
    text.Append(Program.SliceBytes(rest, Program.ByteCount() - rest));
    const sparks::BytecodeModule* module =
        compiled.Build(fixture.schema.View(), text.View(), "Main.spark", Manifest, TwoServices);
    if (module == nullptr) {
        static_cast<void>(FailWith("compile", compiled.FirstDiagnostic()));
    }

    return module;
}

// 수명 순서(f2b-D3·D5·D6·D7): Initialize가 manifest 순으로 만들어 Awake·Enable을, BeginPlay가
// Start를, 프레임이 Tick(frame delta)·FixedTick(고정 스텝마다)을, EndPlay가 Disable → Destroy를
// 부른다. 끝난 뒤 목록·문맥 배열이 비고 붙은 instance가 없다.
TEST(ScriptWorldServices_Lifecycle) {
    Logs logs;
    Fixture fixture(TwoServices);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ScriptWorldSubsystem& service = fixture.Service();
    REQUIRE(service.ServiceCount() == 2);
    const ObjectHandle alpha = service.Service(0);
    const ObjectHandle beta = service.Service(1);
    CHECK(fixture.TypeOf(alpha) == AlphaType);
    CHECK(fixture.TypeOf(beta) == BetaType);
    CHECK(fixture.ContextHoldsServices());
    CHECK(fixture.IntIs(alpha, AlphaTraceId, 12));
    CHECK(fixture.IntIs(beta, BetaTraceId, 12));
    // BeginPlay 전 프레임은 service Tick이 없다(Start 전).
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(alpha, AlphaTicksId, 0));
    CHECK(fixture.IntIs(alpha, AlphaFixedId, 0));

    REQUIRE(world.BeginPlay());
    CHECK(fixture.IntIs(alpha, AlphaTraceId, 123));
    CHECK(fixture.IntIs(beta, BetaTraceId, 123));
    uint32 fixedSteps = 0;
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(fixture.Tick());
        fixedSteps += world.LastStep().fixedSteps;
    }

    CHECK(fixedSteps != 0);
    CHECK(fixture.IntIs(alpha, AlphaTicksId, 3));
    CHECK(fixture.IntIs(beta, BetaTicksId, 3));
    CHECK(fixture.IntIs(alpha, AlphaFixedId, fixedSteps));

    // pause 중에는 Tick 계열이 없다.
    world.SetPaused(true);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(alpha, AlphaTicksId, 3));
    CHECK(fixture.IntIs(alpha, AlphaFixedId, fixedSteps));
    world.SetPaused(false);

    REQUIRE(world.EndPlay(EndPlayReason::Quit));
    CHECK(service.ServiceCount() == 0);
    CHECK(fixture.ContextHoldsServices());
    // 둘 다 시작한 뒤의 Disable → Destroy 순서로 정리됐다.
    CHECK(fixture.FaultsAt("Alpha.TripEnd") == 1);
    CHECK(fixture.FaultsAt("Alpha.TripOrder") == 0);
    CHECK(fixture.FaultsAt("Beta.TripEnd") == 1);
    CHECK(fixture.FaultsAt("Beta.TripOrder") == 0);
    CHECK(fixture.session.Runtime()->Session().AttachedCount() == 0);
    CHECK(!logs.Contains("world service"));
}

// 정지하는 Start(f2b-D5): 재개 단계에서 끝날 때까지 그 service의 Tick이 없고, 다른 service는 돈다.
TEST(ScriptWorldServices_PendingStartHoldsTick) {
    Logs logs;
    Fixture fixture(TwoServices);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle alpha = fixture.Service().Service(0);
    const ObjectHandle beta = fixture.Service().Service(1);
    REQUIRE(fixture.WriteBool(beta, BetaWaitStartId, true));
    REQUIRE(world.BeginPlay());
    CHECK(fixture.IntIs(beta, BetaTraceId, 123));
    // BeginPlay(첫 프레임 경계 앞)에서 등록한 NextTick은 첫 프레임 재개 단계에서 풀린다. 끝난
    // Start는 같은 프레임 LateUpdate의 service Tick부터 돈다.
    uint32 frames = 0;
    for (; frames < 4; ++frames) {
        auto trace = fixture.ReadInt(beta, BetaTraceId);
        REQUIRE(trace);
        if (trace.Value() == 1234) {
            break;
        }

        CHECK(fixture.IntIs(beta, BetaTicksId, 0));
        REQUIRE(fixture.Tick());
    }

    CHECK(frames == 1);
    CHECK(fixture.IntIs(beta, BetaTicksId, 1));
    CHECK(fixture.IntIs(alpha, AlphaTicksId, 1));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(beta, BetaTicksId, 2));
    REQUIRE(world.EndPlay(EndPlayReason::Quit));
    CHECK(fixture.FaultsAt("Beta.TripEnd") == 1);
    CHECK(!logs.Contains("world service"));
}

// Tick fault(f2b-D6): VM이 그 service의 Tick만 멈추고 다른 service는 돈다. 멈춘 service도 끝에
// Disable → Destroy를 받는다.
TEST(ScriptWorldServices_TickFaultStopsOnlyThatService) {
    Logs logs;
    Fixture fixture(TwoServices);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make());
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    const ObjectHandle alpha = fixture.Service().Service(0);
    const ObjectHandle beta = fixture.Service().Service(1);
    REQUIRE(fixture.WriteBool(beta, BetaTickFaultId, true));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(beta, BetaTicksId, 1));
    CHECK(fixture.IntIs(alpha, AlphaTicksId, 2));
    CHECK(fixture.FaultsAt("Beta.Trip") == 1);
    REQUIRE(world.EndPlay(EndPlayReason::Quit));
    CHECK(fixture.FaultsAt("Beta.TripEnd") == 1);
    CHECK(fixture.FaultsAt("Alpha.TripEnd") == 1);
    CHECK(fixture.session.Runtime()->Session().AttachedCount() == 0);
    CHECK(!logs.Contains("world service"));
}

// 생성 실패(f2b-D3): 뒤 service의 Awake fault는 World 초기화 실패이고, 앞서 만든 service는 시작
// 전 정리(Disable → Destroy)를 받으며, runtime 문맥이 비고 붙은 instance가 없다.
TEST(ScriptWorldServices_AwakeFaultFailsInitialize) {
    Logs logs;
    Fixture fixture(BrokenService);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make());
    World& world = *fixture.world;
    CHECK(world.Initialize().Error() == ErrorCode::DependencyFailed);
    CHECK(logs.Contains("its Awake hook faulted"));
    CHECK(fixture.FaultsAt("Alpha.TripUnstarted") == 1);
    CHECK(fixture.FaultsAt("Alpha.TripOrder") == 0);
    ScriptRuntime& runtime = *fixture.session.Runtime();
    CHECK(runtime.Host().Context(ScriptContextKind::World).IsNull());
    CHECK(runtime.Session().AttachedCount() == 0);
}

// LateTick hook이 있는 service는 받지 않는다(f2b-D2): 아무것도 만들지 않고 World 초기화가
// 실패한다.
TEST(ScriptWorldServices_LateTickRefused) {
    Logs logs;
    Fixture fixture(LateTickService);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make());
    World& world = *fixture.world;
    CHECK(world.Initialize().Error() == ErrorCode::Unsupported);
    CHECK(logs.Contains("LateTick is not supported on a WorldService yet"));
    ScriptRuntime& runtime = *fixture.session.Runtime();
    CHECK(runtime.Session().AttachedCount() == 0);
    CHECK(runtime.Session().Faults().Size() == 0);
}

// R2 reload(ScriptRuntime 29장 32.9절 b2-D5): service 클래스의 hook이 바뀌면 subsystem이 캐시한
// 함수표·hook 비트를 새 revision에서 다시 읽는다 — 새로 선언한 FixedTick이 돌고 옛 revision은
// 회수된다. service가 받지 않는 LateTick을 선언한 revision은 Error 로그 뒤 그것만 무시한다(Tick은
// 없어졌다).
TEST(ScriptWorldServices_ReloadRefreshesHooks) {
    Logs logs;
    // reload한 모듈은 session(Fixture)보다 오래 산다(정리 hook이 그 revision을 돌린다).
    SystemAllocator buildAllocator;
    Compiled fixedBuild(buildAllocator);
    StringBuilder<ProgramBytes> fixedText(buildAllocator);
    Compiled lateBuild(buildAllocator);
    StringBuilder<ProgramBytes> lateText(buildAllocator);
    Fixture fixture(TwoServices);
    REQUIRE(fixture.prepared);
    const sparks::BytecodeModule* fixed =
        BuildRevision(fixture, fixedBuild, fixedText,
                      "    on FixedTick() {\n        Ticks = Ticks + 1000;\n    }\n\n"
                      "    on Tick() {\n");
    const sparks::BytecodeModule* late =
        BuildRevision(fixture, lateBuild, lateText, "    on LateTick() {\n");
    REQUIRE(fixed != nullptr && late != nullptr);
    REQUIRE(fixture.Make());
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    const ObjectHandle beta = fixture.Service().Service(1);
    REQUIRE(fixture.Tick());

    const sparks::BytecodeModule* const fixedProgram[] = {fixed};
    REQUIRE(fixture.session.RequestReload(fixedProgram, sparks::VmReloadExecutions::Cancel));
    REQUIRE(fixture.Tick());
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.session.LastReload().report.typeRevisions == 1);
    CHECK(fixture.session.LastReload().report.replacedObjects == 1);
    CHECK(fixture.TypeOf(beta) == BetaType);
    CHECK(fixture.types.Stats().retiredTypes == 0);
    auto before = fixture.ReadInt(beta, BetaTicksId);
    REQUIRE(before);
    REQUIRE(fixture.Tick());
    auto after = fixture.ReadInt(beta, BetaTicksId);
    REQUIRE(after);
    const int64 added = after.Value() - before.Value();
    CHECK(added >= 1001 && added % 1000 == 1);

    const sparks::BytecodeModule* const lateProgram[] = {late};
    REQUIRE(fixture.session.RequestReload(lateProgram, sparks::VmReloadExecutions::Cancel));
    REQUIRE(fixture.Tick());
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(logs.Contains("which a WorldService does not support yet; they are ignored"));
    auto stopped = fixture.ReadInt(beta, BetaTicksId);
    REQUIRE(stopped);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(beta, BetaTicksId, stopped.Value()));
    CHECK(fixture.types.Stats().retiredTypes == 0);
}

} // namespace script_world_service_tests_file
