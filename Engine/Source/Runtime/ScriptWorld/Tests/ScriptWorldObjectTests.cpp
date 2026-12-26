#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/ScriptNodeSpecFixture.generated.h>
#include <ReflectionTestFixtures/ScriptOverrideFixture.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectAccessContext.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyPath.h>
#include <Object/ScriptProxy.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldContext.generated.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <ScriptWorld/WorldService.generated.h>
#include <TestSupport/Test.h>
#include <World/ScriptObjectHost.h>
#include <World/World.h>
#include <stdio.h>

// World 스크립트 객체 host 시험이다(Docs/Design/ScriptRuntime/46-ScriptObjects.ko.md 33.12절
// so-D10): S1 재정의 판정 공개판, S2 만들기(`$init` → prepare → Awake → Enable)·파괴(Disable →
// Destroy, 스크립트 호출 안이면 미룸)·World 끝, S3 대기 중 비동기 취소(아직 기다리지 않은 하위
// 실행은 남긴다). EI10f 에셋 범위 경계(47장 33.13절 f-D1)도 본다. 일반 Object 파생 Sparks
// 클래스는 hook·event handler를 선언할 수 없어(HookUnavailable) 재정의·`$init`·실행 중
// 만들기·파괴는 ScriptObjectProbe 파생으로, hook 순서·handler 취소는 WorldService 파생 클래스로
// 본다(host는 기반을 가리지 않는다).
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
using reflection_fixture::ScriptNodeSpec;
using reflection_fixture::ScriptObjectProbe;
namespace script_world_object_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;
constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Probe", "id": @{ScriptObjectProbe}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Ping", "id": @{ScriptObjectProbe:Ping}, "overridable": true, "parameters": [ { "name": "value", "type": "int32" } ] },
  { "name": "Call", "id": @{ScriptObjectProbe:Call}, "parameters": [ { "name": "code", "type": "int32" } ] },
  { "name": "Signal", "id": @{ScriptObjectProbe:Signal}, "static": true, "parameters": [ { "name": "code", "type": "int32" } ] } ] },
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "events": [
  { "name": "GameStarted", "id": @{ScriptWorldContext.gameStarted} } ] }
] })";

// Probe 파생(hook 없음)과 WorldService 파생(hook·handler)이다. Keeper의 Trace는 hook 순서의 십진
// 기록이다: Awake 1, Enable 2, Disable 5, Destroy 6. Destroy는 본 순서를 fault 위치로 알린다(정리
// 뒤 instance가 떨어져 필드를 읽을 수 없다): Enable 뒤 정리(1256)면 TripEnd, 그 밖은 TripOrder.
constexpr StringView Program = R"(class Node : Probe {
    var Seed: int = 3;
    var Mark: int = 0;
    var Code: int = 0;

    override fn Ping(value: int32) {
        Code = int(value);
        Call(value);
        Mark = Mark + 1;
    }
}

// 재정의가 없다(S1 NotOverridden).
class Quiet : Probe {
    var Trace: int = 0;
}

// `$init`을 Prime으로 바꿔 캡처할 수 없게 한다(Fixture::Prepare — 로그를 남기는 초기화, NeedsInit).
class Seeded : Probe {
    var Seed: int = 0;
    var Count: int = 0;

    fn Prime() {
        Log.Info("seed");
        Seed = 3;
        Count = Count + 1;
    }
}

// `$init`을 Boom으로 바꿔 생성 초기화가 fault한다.
class Faulty : Probe {
    var Ticks: int = 0;

    fn Boom() {
        Log.Info("boom");
        Ticks = int(uint8(Ticks - 1));
    }
}

class Keeper : WorldService {
    var Trace: int = 0;
    var Seed: int = 3;
    var Seen: int = 0;
    var Mark: int = 0;
    var Notes: int = 0;

    on Awake() {
        Trace = Trace * 10 + 1;
        Seen = Seed;
    }

    on Enable() {
        Trace = Trace * 10 + 2;
    }

    on Disable() {
        Trace = Trace * 10 + 5;
    }

    fn TripEnd(): int {
        return int(uint8(Mark - Mark - 1));
    }

    fn TripOrder(): int {
        return int(uint8(Mark - Mark - 1));
    }

    on Destroy() {
        Trace = Trace * 10 + 6;
        if (Trace == 1256) {
            Notes = TripEnd();
        }
        Notes = TripOrder();
    }

    @skipWhileBusy
    on World.GameStarted() {
        await NextTick();
        Mark = Mark + 100;
    }
}

// 이 host가 부르지 않는 hook이다(so-D4 거부).
class Ticker : WorldService {
    var Ticks: int = 0;

    on Tick(dt: float) {
        if (dt > 0.0) {
            Ticks = Ticks + 1;
        }
    }
}

class Starter : WorldService {
    var Ticks: int = 0;

    on Start() {
        Ticks = Ticks + 1;
    }
}

// Awake가 늘 fault다(범위 밖 변환).
class Broken : WorldService {
    var Ticks: int = 0;

    on Awake() {
        Ticks = int(uint8(Ticks - 1));
    }
}

// handler가 하위 실행 둘을 만든 뒤 기다린다: Stop이 자기 취소(Signal 3)를 낼 때 Hold는 정지했지만
// 아직 기다려지지 않았다 — 취소가 Hold를 남겨야 All이 끝난다(so-D9).
class Juggler : WorldService {
    var Mark: int = 0;

    async fn Hold() {
        await NextTick();
        Mark = Mark + 10;
    }

    async fn Stop() {
        Probe.Signal(3);
        await NextTick();
    }

    @skipWhileBusy
    on World.GameStarted() {
        await All(Hold(), Stop());
        Mark = Mark + 100;
    }
}

// 재정의가 떼어 낸 실행을 시작한다(ScriptRuntime 50장 — Launch): Ping은 기다리지 않고 돌아오고,
// Later의 첫 조각은 진입 끝에, 나머지는 다음 프레임에 돈다. Call은 hook 코드를 넘긴다(취소 시험).
class Launcher : Probe {
    var Mark: int = 0;

    async fn Later(value: int32) {
        Mark = Mark + 1;
        await NextTick();
        Mark = Mark + int(value);
        Probe.Signal(5);
    }

    override fn Ping(value: int32) {
        Launch(Later(value));
        Call(value);
    }
}
)";

constexpr TypeId NodeType{0, 0xa01};
constexpr TypeId QuietType{0, 0xa02};
constexpr TypeId SeededType{0, 0xa03};
constexpr TypeId FaultyType{0, 0xa04};
constexpr TypeId KeeperType{0, 0xa05};
constexpr TypeId TickerType{0, 0xa06};
constexpr TypeId StarterType{0, 0xa07};
constexpr TypeId BrokenType{0, 0xa08};
constexpr TypeId JugglerType{0, 0xa09};
constexpr TypeId LauncherType{0, 0xa0a};
constexpr Guid NodeSeedId{0, 0xa11};
constexpr Guid NodeMarkId{0, 0xa12};
constexpr Guid NodeCodeId{0, 0xa13};
constexpr Guid SeededSeedId{0, 0xa31};
constexpr Guid SeededCountId{0, 0xa32};
constexpr Guid KeeperTraceId{0, 0xa51};
constexpr Guid KeeperSeedId{0, 0xa52};
constexpr Guid KeeperSeenId{0, 0xa53};
constexpr Guid KeeperMarkId{0, 0xa54};
constexpr Guid JugglerMarkId{0, 0xa91};
constexpr Guid LauncherMarkId{0, 0xaa1};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Node", "id": "00000000000000000000000000000a01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Quiet", "id": "00000000000000000000000000000a02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Seeded", "id": "00000000000000000000000000000a03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Faulty", "id": "00000000000000000000000000000a04", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Keeper", "id": "00000000000000000000000000000a05", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Ticker", "id": "00000000000000000000000000000a06", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Starter", "id": "00000000000000000000000000000a07", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Broken", "id": "00000000000000000000000000000a08", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Juggler", "id": "00000000000000000000000000000a09", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Launcher", "id": "00000000000000000000000000000a0a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Node.Seed", "id": "00000000000000000000000000000a11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Node.Mark", "id": "00000000000000000000000000000a12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Node.Code", "id": "00000000000000000000000000000a13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Quiet.Trace", "id": "00000000000000000000000000000a21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Seeded.Seed", "id": "00000000000000000000000000000a31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Seeded.Count", "id": "00000000000000000000000000000a32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Faulty.Ticks", "id": "00000000000000000000000000000a41", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Trace", "id": "00000000000000000000000000000a51", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Seed", "id": "00000000000000000000000000000a52", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Seen", "id": "00000000000000000000000000000a53", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Mark", "id": "00000000000000000000000000000a54", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Notes", "id": "00000000000000000000000000000a55", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Ticker.Ticks", "id": "00000000000000000000000000000a61", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Starter.Ticks", "id": "00000000000000000000000000000a71", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Broken.Ticks", "id": "00000000000000000000000000000a81", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Juggler.Mark", "id": "00000000000000000000000000000a91", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Launcher.Mark", "id": "00000000000000000000000000000aa1", "aliases": [], "retired": false }
] })json";

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// hook 코드다(Node.Ping·Launcher.Ping이 Call로, Juggler.Stop·Launcher.Later가 Signal로 넘긴다).
enum class HookCode : int32 {
    CreateNode = 1,
    DestroyTarget = 2,
    CancelTarget = 3,
    CreateSeeded = 4,
    Count = 5
};

constexpr int32 CodeOf(HookCode code) noexcept {
    return static_cast<int32>(code);
}

// 타입·컴파일·session과 World 한 벌이다. 소멸은 소유 순서(계약)를 따른다: Shutdown → EndWorld →
// World 소멸 → session → 타입.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
        prepared = Prepare();
        ScriptObjectProbe::signal = &OnCall;
        ScriptObjectProbe::signalContext = this;
    }

    ~Fixture() {
        ScriptObjectProbe::signal = nullptr;
        ScriptObjectProbe::signalContext = nullptr;
        // 생성 루트는 World를 끝내기 전에 놓는다(Registry Shutdown은 밖의 루트가 있으면 Busy다).
        roots.Clear();
        if (world) {
            auto shut = world->Shutdown();
            CHECK(shut.IsOk() || FailWith("shutdown", ErrorCodeName(shut.Error())));
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterScriptWorldTypes(modules) ||
            !generated::ReflectionTestFixtures::RegisterModuleTypes(modules)) {
            return FailWith("register", "types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        // 손 bytecode 모사: Seeded·Faulty의 `$init`을 바꾼다(SL 필드 초기화는 상수뿐이다).
        auto& classes = const_cast<sparks::BytecodeModule*>(module)->classes;
        classes[ClassNamed(*module, "Seeded")].initializer = FunctionNamed(*module, "Seeded.Prime");
        classes[ClassNamed(*module, "Faulty")].initializer = FunctionNamed(*module, "Faulty.Boom");
        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    // World를 만든다(Initialize 전). scripts가 거짓이면 script subsystem이 없는 World다.
    bool Make(bool scripts = true) noexcept {
        WorldDesc desc;
        desc.name = "ScriptObjects";
        desc.context = {0x53434f42ull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        if (scripts) {
            desc.subsystems = ScriptOnly;
            desc.outerSubsystems = {&FindSession, &session};
        }

        desc.kind = WorldKind::Game;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        return true;
    }

    // World를 만들고 Initialize한다.
    bool Start() noexcept {
        return Make() && world->Initialize().IsOk();
    }

    ScriptWorldSubsystem& Host() noexcept {
        return *world->GetSubsystem<ScriptWorldSubsystem>();
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk();
    }

    // type의 스크립트 객체를 만들어 roots에 쥔다(실패면 null handle).
    ObjectHandle Create(TypeId type, const ScriptObjectPrepare& prepare = {}) noexcept {
        auto made = world->CreateScriptObject(type, Host().Context(), prepare);
        if (!made) {
            static_cast<void>(FailWith("create", ErrorCodeName(made.Error())));
            return ObjectHandle{};
        }

        const ObjectHandle handle = made.Value().Handle();
        if (!roots.TryPushBack(Move(made.Value()))) {
            static_cast<void>(FailWith("roots", "push"));
        }

        return handle;
    }

    // 파괴 요청 전의 생존 객체인지다(DestroyRequested는 거짓 — 루트가 쥐어도).
    bool Alive(ObjectHandle object) noexcept {
        return world->Objects().DescribeOuter(world->Access(), object).IsOk();
    }

    ScriptObjectProbe* Probe(ObjectHandle object) noexcept {
        auto borrow = world->Objects().ResolveForWrite<ScriptObjectProbe>(world->Access(), object);
        if (!borrow) {
            return nullptr;
        }

        auto target = borrow.Value().Get();
        return target ? target.Value() : nullptr;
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

    Result<void> WriteInt(ObjectHandle object, Guid id, int64 number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int64;
        value.signedInteger = number;
        const PathStep step{id};
        return PathWrite(world->Objects(), world->Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value);
    }

    // VM fault 기록 중 function(`클래스.함수`)에서 난 횟수다(위치별 기록의 count 합).
    uint32 FaultsAt(StringView function) noexcept {
        const uint32 index = FunctionNamed(*module, function);
        uint32 count = 0;
        for (const sparks::VmSession::FaultRecord& fault : session.Runtime()->Session().Faults()) {
            count += fault.function == index ? static_cast<uint32>(fault.count) : 0;
        }

        return count;
    }

    sparks::VmSession& Vm() noexcept {
        return session.Runtime()->Session();
    }

    // 스크립트 실행 중 hook(ScriptObjectProbe::Call)을 object에 꽂는다.
    bool Hook(ObjectHandle object) noexcept {
        ScriptObjectProbe* probe = Probe(object);
        if (probe == nullptr) {
            return FailWith("probe", "unreachable");
        }

        probe->hook = &OnCall;
        probe->hookContext = this;
        return true;
    }

    // 스크립트 실행 중(Node.Ping의 Call, Juggler.Stop의 Signal) 불린다: 코드대로 만들기·파괴·취소를
    // 내고 그 자리의 상태를 남긴다. 대상은 target이 있으면 그것, 없으면 부른 객체다.
    static void OnCall(void* context, ObjectHandle self, int32 code) noexcept {
        Fixture& fixture = *static_cast<Fixture*>(context);
        World& world = *fixture.world;
        const ObjectHandle subject = fixture.target.IsNull() ? self : fixture.target;
        fixture.running = fixture.Vm().Running();
        switch (static_cast<HookCode>(code)) {
        case HookCode::CreateNode:
        case HookCode::CreateSeeded: {
            const TypeId type =
                static_cast<HookCode>(code) == HookCode::CreateNode ? NodeType : SeededType;
            auto made = world.CreateScriptObject(type, fixture.Host().Context(), {});
            fixture.nestedError = made ? ErrorCode::None : made.Error();
            if (made) {
                fixture.nested = made.Value().Handle();
                static_cast<void>(fixture.roots.TryPushBack(Move(made.Value())));
            }

            break;
        }
        case HookCode::DestroyTarget:
            fixture.suspendedBefore = fixture.Vm().SuspendedCount();
            world.DestroyScriptObject(subject);
            fixture.suspendedAfter = fixture.Vm().SuspendedCount();
            fixture.deferredInCall = fixture.Host().DeferredScriptObjectDestroys();
            fixture.aliveInCall = fixture.Alive(subject);
            break;
        case HookCode::CancelTarget:
            fixture.suspendedBefore = fixture.Vm().SuspendedCount();
            fixture.launchesBefore = fixture.Vm().LaunchCount();
            world.CancelPendingScriptCalls(subject);
            fixture.suspendedAfter = fixture.Vm().SuspendedCount();
            fixture.launchesAfter = fixture.Vm().LaunchCount();
            break;
        case HookCode::Count:
            ++fixture.counted;
            break;
        }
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
    Array<RootRef<Object>> roots{allocator};
    bool prepared = false;
    // OnCall의 대상이다(null이면 부른 객체).
    ObjectHandle target;
    // OnCall이 남긴 것이다.
    bool running = false;
    ObjectHandle nested;
    ErrorCode nestedError = ErrorCode::None;
    usize deferredInCall = 0;
    bool aliveInCall = false;
    uint32 suspendedBefore = 0;
    uint32 suspendedAfter = 0;
    uint32 launchesBefore = 0;
    uint32 launchesAfter = 0;
    uint32 counted = 0;
};

// prepare: Keeper의 Seed를 7로 쓴다(Awake가 Seen으로 옮긴다 — `$init` 뒤·Awake 전이다).
Result<void> KeeperSeven(void* context, World&, ObjectHandle object) noexcept {
    return static_cast<Fixture*>(context)->WriteInt(object, KeeperSeedId, 7);
}

// prepare: Seeded의 Seed를 7로 쓴다(`$init` 뒤 — 덮이지 않는다).
Result<void> SeededSeven(void* context, World&, ObjectHandle object) noexcept {
    return static_cast<Fixture*>(context)->WriteInt(object, SeededSeedId, 7);
}

Result<void> PrepareFails(void*, World&, ObjectHandle) noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 에셋 범위 Registry의 문맥이다(World와 다르다 — ScriptRuntime이 묶이지 않는다).
constexpr ContextId AssetContext{0x41535354ull, 1};
constexpr ContextId LoadedContext{0x41535354ull, 2};

// schema의 name 필드 ID다(없으면 0).
Guid FieldNamed(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

// 정수 서술 하나를 묶음에 더하고 값을 쓴다.
Result<void> AddInt(TypeRegistry& types, Allocator& allocator, PropertyBag& bag, StringView name,
                    int64 number) noexcept {
    PropertyBagPropertyDesc desc(allocator);
    desc.valueType = PropertyBagPropertyType::Int64;
    if (auto named = desc.name.TryAssign(name); !named) {
        return named;
    }

    const Span<const PropertyBagPropertyDesc> descs(&desc, 1);
    if (auto added = bag.AddProperties(types, allocator, descs); !added) {
        return added;
    }

    return bag.SetInt64(name, number);
}

// 값 적용 prepare의 입력이다: 만드는 클래스와 적용할 묶음.
struct AppliedValues {
    Fixture* fixture = nullptr;
    TypeId type;
    const PropertyBag* values = nullptr;
};

// f-D3 시험 규칙: 서술마다 같은 이름의 Sparks 필드에 값을 경로로 쓴다(없는 이름은 NotFound).
Result<void> ApplyValues(void* context, World& world, ObjectHandle object) noexcept {
    const AppliedValues& applied = *static_cast<const AppliedValues*>(context);
    Fixture& fixture = *applied.fixture;
    auto lease = fixture.types.Acquire(applied.type);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    for (const PropertyBagPropertyDesc& desc : applied.values->Descs()) {
        const Guid field = FieldNamed(lease.Value().Schema(), desc.name.View());
        if (field == Guid{}) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        FieldValue value(fixture.allocator);
        if (auto read = applied.values->GetValue(desc.name.View(), value); !read) {
            return read;
        }

        const PathStep step{field};
        if (auto written = PathWrite(world.Objects(), world.Access(), object,
                                     PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

// 두 저장 결과의 byte가 같은지다.
bool SameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

// S1·S2: 만들기가 `@cvar` 거울 → `$init` → prepare → Awake → Enable 순으로 돌고(prepare 값을
// Awake가 본다) outer 아래 만들며, C++ 가상 호출이 Sparks 재정의에 닿는다. QueryScriptOverride는
// 재정의가 있는 클래스만 Overridden이다(Registry 밖 객체는 NotOverridden). 파괴는 Disable → Destroy
// 뒤 객체를 파괴한다.
TEST(ScriptObjects_CreateAndDestroy) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    ScriptWorldSubsystem& host = fixture.Host();
    CHECK(world.ScriptObjects() == &host);
    ScriptObjectPrepare prepare;
    prepare.run = &KeeperSeven;
    prepare.context = &fixture;
    const ObjectHandle keeper = fixture.Create(KeeperType, prepare);
    const ObjectHandle node = fixture.Create(NodeType);
    const ObjectHandle quiet = fixture.Create(QuietType);
    REQUIRE(!keeper.IsNull());
    REQUIRE(!node.IsNull());
    REQUIRE(!quiet.IsNull());
    CHECK(host.ScriptObjectCount() == 3);
    CHECK(fixture.IntIs(keeper, KeeperTraceId, 12));
    CHECK(fixture.IntIs(keeper, KeeperSeenId, 7));
    CHECK(fixture.IntIs(node, NodeSeedId, 3));
    auto outer = world.Objects().GetOuter(world.Access(), node);
    REQUIRE(outer);
    CHECK(outer.Value() == host.Context());

    auto pingFunction = fixture.types.FindFunctionByName(TypeIdOf<ScriptObjectProbe>(), "Ping");
    REQUIRE(pingFunction);
    const Guid ping = pingFunction.Value().Schema().id;
    ScriptObjectProbe* probe = fixture.Probe(node);
    ScriptObjectProbe* plain = fixture.Probe(quiet);
    REQUIRE(probe != nullptr);
    REQUIRE(plain != nullptr);
    CHECK(QueryScriptOverride(*probe, ping) == ScriptOverrideCheck::Overridden);
    CHECK(QueryScriptOverride(*plain, ping) == ScriptOverrideCheck::NotOverridden);
    // Registry 밖 객체는 스크립트 클래스가 아니다.
    const ScriptObjectProbe outside;
    CHECK(QueryScriptOverride(outside, ping) == ScriptOverrideCheck::NotOverridden);
    probe->Ping(9);
    CHECK(fixture.IntIs(node, NodeCodeId, 9));
    CHECK(fixture.IntIs(node, NodeMarkId, 1));
    CHECK(probe->calls == 0);
    plain->Ping(9);
    CHECK(plain->calls == 1);

    world.DestroyScriptObject(keeper);
    CHECK(host.ScriptObjectCount() == 2);
    CHECK(fixture.FaultsAt("Keeper.TripEnd") == 1);
    CHECK(fixture.FaultsAt("Keeper.TripOrder") == 0);
    CHECK(!fixture.Alive(keeper));
    // hook을 선언하지 않은 클래스도 파괴가 instance를 뗀다(Destroy 비트는 늘 있다).
    const uint32 attached = fixture.Vm().AttachedCount();
    world.DestroyScriptObject(node);
    CHECK(fixture.Vm().AttachedCount() + 1 == attached);
    CHECK(!fixture.Alive(node));
    CHECK(host.ScriptObjectCount() == 1);
    // 두 번 파괴·추적 밖 객체는 Warning 뒤 무시한다.
    world.DestroyScriptObject(node);
    CHECK(logs.Contains("not a live script object"));
    CHECK(host.ScriptObjectCount() == 1);
}

// 다른 Registry의 문맥 안(엔진 프레임, 에셋 객체를 다루는 코드)에서도 만들고 취소하고 파괴한다.
TEST(ScriptObjects_InsideAnotherContext) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    ObjectRegistry assets(fixture.allocator, fixture.types, AssetContext);
    ObjectAccessScope scope(assets.OwnerAccess());
    const ObjectHandle keeper = fixture.Create(KeeperType);
    REQUIRE(!keeper.IsNull());
    CHECK(fixture.Host().ScriptObjectCount() == 1);
    world.CancelPendingScriptCalls(keeper);
    world.DestroyScriptObject(keeper);
    CHECK(fixture.Host().ScriptObjectCount() == 0);
    CHECK(fixture.FaultsAt("Keeper.TripEnd") == 1);
    CHECK(!logs.Contains("script object"));
    // 부른 쪽의 문맥은 그대로다.
    const auto current = ObjectAccessScope::Current();
    REQUIRE(current);
    CHECK(current.Value().context == assets.OwnerAccess().context);
}

// so-D4 거부: Tick·Start hook 클래스는 Unsupported, Sparks 클래스가 아닌 타입은 InvalidArgument —
// 아무것도 만들지 않는다. 생성 hook(`$init`·Awake) fault는 DependencyFailed, prepare 실패는 그
// 오류이고 만든 객체·instance가 남지 않는다.
TEST(ScriptObjects_CreateRefusals) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    ScriptWorldSubsystem& host = fixture.Host();
    const ObjectHandle outer = host.Context();
    const uint32 attached = fixture.Vm().AttachedCount();
    auto ticker = world.CreateScriptObject(TickerType, outer, {});
    REQUIRE(!ticker);
    CHECK(ticker.Error() == ErrorCode::Unsupported);
    auto starter = world.CreateScriptObject(StarterType, outer, {});
    REQUIRE(!starter);
    CHECK(starter.Error() == ErrorCode::Unsupported);
    auto native = world.CreateScriptObject(TypeIdOf<ScriptObjectProbe>(), outer, {});
    REQUIRE(!native);
    CHECK(native.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Contains("is not a Sparks class"));
    auto broken = world.CreateScriptObject(BrokenType, outer, {});
    REQUIRE(!broken);
    CHECK(broken.Error() == ErrorCode::DependencyFailed);
    CHECK(logs.Contains("its Awake hook faulted"));
    auto faulty = world.CreateScriptObject(FaultyType, outer, {});
    REQUIRE(!faulty);
    CHECK(faulty.Error() == ErrorCode::DependencyFailed);
    CHECK(logs.Contains("its field initializers faulted"));
    ScriptObjectPrepare failing;
    failing.run = &PrepareFails;
    auto prepared = world.CreateScriptObject(NodeType, outer, failing);
    REQUIRE(!prepared);
    CHECK(prepared.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Contains("its prepare step failed"));
    CHECK(host.ScriptObjectCount() == 0);
    // 실패한 객체의 남은 instance는 파괴 요청 뒤 회수가 뗀다(hook 없음).
    REQUIRE(world.Objects().Collect(world.Access()));
    CHECK(fixture.Vm().AttachedCount() == attached);
}

// host가 없는 World: script subsystem이 없으면 만들기가 Unsupported다. EndPlay는 남은 객체를
// 역순으로 Disable → Destroy하고 host를 뗀다 — 그 뒤 만들기는 Unsupported, 파괴는 Registry 파괴
// 요청만이다. BeginPlay 없는 Shutdown도 남은 객체를 끝낸다.
TEST(ScriptObjects_WorldEnd) {
    Logs logs;
    {
        Fixture bare;
        REQUIRE(bare.prepared);
        REQUIRE(bare.Make(false));
        REQUIRE(bare.world->Initialize());
        CHECK(bare.world->ScriptObjects() == nullptr);
        auto made = bare.world->CreateScriptObject(NodeType, ObjectHandle{}, {});
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::Unsupported);
    }

    {
        Fixture early;
        REQUIRE(early.prepared);
        REQUIRE(early.Start());
        REQUIRE(!early.Create(KeeperType).IsNull());
        REQUIRE(!early.Create(NodeType).IsNull());
        early.roots.Clear();
        REQUIRE(early.world->Shutdown());
        CHECK(early.world->ScriptObjects() == nullptr);
        CHECK(early.FaultsAt("Keeper.TripEnd") == 1);
        CHECK(early.Vm().AttachedCount() == 0);
    }

    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    const ObjectHandle first = fixture.Create(KeeperType);
    const ObjectHandle second = fixture.Create(KeeperType);
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    REQUIRE(world.EndPlay(EndPlayReason::Quit));
    CHECK(world.ScriptObjects() == nullptr);
    CHECK(fixture.FaultsAt("Keeper.TripEnd") == 2);
    CHECK(fixture.FaultsAt("Keeper.TripOrder") == 0);
    CHECK(fixture.Vm().AttachedCount() == 0);
    // 객체는 소유자(여기서는 roots)가 쥔 채 남는다.
    CHECK(fixture.Alive(first));
    auto after = world.CreateScriptObject(KeeperType, ObjectHandle{}, {});
    REQUIRE(!after);
    CHECK(after.Error() == ErrorCode::Unsupported);
    world.DestroyScriptObject(first);
    CHECK(!fixture.Alive(first));
    CHECK(!logs.Contains("script object"));
}

// 스크립트 실행 중(Node.Ping 안의 Call): 만들기는 spawn 범위에서 생성 hook을 중첩으로
// 돌리고(캡처하지 않는 클래스의 `$init`도), 자기 파괴는 호출이 끝날 때까지 미뤄진다(그동안 객체는
// 산다 — 조각은 이어서 Mark를 올린다).
TEST(ScriptObjects_InsideScriptCall) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    ScriptWorldSubsystem& host = fixture.Host();
    const ObjectHandle node = fixture.Create(NodeType);
    REQUIRE(!node.IsNull());
    REQUIRE(fixture.Hook(node));
    ScriptObjectProbe* probe = fixture.Probe(node);
    REQUIRE(probe != nullptr);

    probe->Ping(CodeOf(HookCode::CreateNode));
    CHECK(fixture.running);
    CHECK(fixture.nestedError == ErrorCode::None);
    REQUIRE(!fixture.nested.IsNull());
    CHECK(fixture.IntIs(fixture.nested, NodeSeedId, 3));
    CHECK(fixture.IntIs(node, NodeMarkId, 1));
    CHECK(host.ScriptObjectCount() == 2);

    probe->Ping(CodeOf(HookCode::CreateSeeded));
    CHECK(fixture.nestedError == ErrorCode::None);
    REQUIRE(!fixture.nested.IsNull());
    CHECK(fixture.IntIs(fixture.nested, SeededSeedId, 3));
    CHECK(fixture.IntIs(fixture.nested, SeededCountId, 1));
    CHECK(host.ScriptObjectCount() == 3);

    probe->Ping(CodeOf(HookCode::DestroyTarget));
    CHECK(fixture.deferredInCall == 1);
    CHECK(fixture.aliveInCall);
    // 진입이 끝나며 적용됐다.
    CHECK(host.DeferredScriptObjectDestroys() == 0);
    CHECK(host.ScriptObjectCount() == 2);
    CHECK(!fixture.Alive(node));
    CHECK(!logs.Contains("script object"));
}

// S3: 그 객체를 this로 기다리는 handler 실행만 취소된다(다른 객체의 실행은 재개된다). 파괴도 대기를
// 취소하고, 실행 중 파괴는 미루지만 대기는 그 자리에서 취소한다(so-D5).
TEST(ScriptObjects_CancelPendingCalls) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    // BeginPlay 전에 만들어 GameStarted handler를 받는다.
    const ObjectHandle kept = fixture.Create(KeeperType);
    const ObjectHandle cancelled = fixture.Create(KeeperType);
    const ObjectHandle destroyed = fixture.Create(KeeperType);
    const ObjectHandle quieted = fixture.Create(KeeperType);
    const ObjectHandle doomed = fixture.Create(KeeperType);
    const ObjectHandle node = fixture.Create(NodeType);
    REQUIRE(!kept.IsNull() && !cancelled.IsNull() && !destroyed.IsNull() && !quieted.IsNull() &&
            !doomed.IsNull() && !node.IsNull());
    REQUIRE(fixture.Hook(node));
    REQUIRE(world.BeginPlay());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Vm().SuspendedCount() == 5);

    world.CancelPendingScriptCalls(cancelled);
    CHECK(fixture.Vm().SuspendedCount() == 4);
    world.DestroyScriptObject(destroyed);
    CHECK(fixture.Vm().SuspendedCount() == 3);
    ScriptObjectProbe* probe = fixture.Probe(node);
    REQUIRE(probe != nullptr);
    fixture.target = quieted;
    probe->Ping(CodeOf(HookCode::CancelTarget));
    CHECK(fixture.running);
    CHECK(fixture.suspendedBefore == 3);
    CHECK(fixture.suspendedAfter == 2);
    CHECK(fixture.IntIs(node, NodeMarkId, 1));
    fixture.target = doomed;
    probe->Ping(CodeOf(HookCode::DestroyTarget));
    CHECK(fixture.suspendedBefore == 2);
    CHECK(fixture.suspendedAfter == 1);
    CHECK(fixture.deferredInCall == 1);
    CHECK(fixture.aliveInCall);
    CHECK(fixture.Host().DeferredScriptObjectDestroys() == 0);
    CHECK(!fixture.Alive(doomed));
    CHECK(fixture.FaultsAt("Keeper.TripEnd") == 2);

    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(kept, KeeperMarkId, 100));
    CHECK(fixture.IntIs(cancelled, KeeperMarkId, 0));
    CHECK(fixture.IntIs(quieted, KeeperMarkId, 0));
    CHECK(fixture.Vm().SuspendedCount() == 0);
    CHECK(!logs.Contains("script object"));
    CHECK(!logs.Contains("pending script calls"));
}

// 50장 dl-D2·dl-D3: C++가 부른 재정의의 `Launch`는 그 진입 끝에 시작해 첫 조각(Mark 1)이 돌고,
// 다음 프레임에 재개돼 엔진 함수(Signal)까지 닿는다. 진입 안의 취소(시작 전)는 요청을 지우고, 시작
// 뒤의 취소는 대기 중 실행을 끊는다 — 둘 다 그 뒤 프레임에 아무것도 닿지 않는다.
TEST(ScriptObjects_LaunchFromOverride) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle launcher = fixture.Create(LauncherType);
    REQUIRE(!launcher.IsNull());
    REQUIRE(fixture.Hook(launcher));
    REQUIRE(world.BeginPlay());
    REQUIRE(fixture.Tick());
    ScriptObjectProbe* probe = fixture.Probe(launcher);
    REQUIRE(probe != nullptr);

    probe->Ping(7);
    CHECK(fixture.IntIs(launcher, LauncherMarkId, 1));
    CHECK(fixture.Vm().LaunchCount() == 0);
    CHECK(fixture.Vm().SuspendedCount() == 1);
    CHECK(fixture.counted == 0);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(launcher, LauncherMarkId, 8));
    CHECK(fixture.Vm().SuspendedCount() == 0);
    CHECK(fixture.counted == 1);

    // 시작 전 취소: Ping 안의 Call(3)이 자기 취소를 낸다(요청은 아직 큐에 있다).
    probe->Ping(CodeOf(HookCode::CancelTarget));
    CHECK(fixture.running);
    CHECK(fixture.launchesBefore == 1);
    CHECK(fixture.launchesAfter == 0);
    CHECK(fixture.IntIs(launcher, LauncherMarkId, 8));
    CHECK(fixture.Vm().SuspendedCount() == 0);

    // 시작 뒤 취소: 첫 조각은 돌았고 대기 중 실행만 끊긴다.
    probe->Ping(7);
    CHECK(fixture.IntIs(launcher, LauncherMarkId, 9));
    REQUIRE(fixture.Vm().SuspendedCount() == 1);
    world.CancelPendingScriptCalls(launcher);
    CHECK(fixture.Vm().SuspendedCount() == 0);

    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(launcher, LauncherMarkId, 9));
    CHECK(fixture.counted == 1);
    CHECK(fixture.FaultsAt("Launcher.Later") == 0);
    CHECK(!logs.Contains("launched calls"));
    CHECK(!logs.Contains("pending script calls"));
}

// so-D4: 캡처하지 않는(NeedsInit) 클래스의 `$init`은 prepare 앞에서 한 번 돈다 — prepare 값(7)이
// 남고 `$init`의 증가(Count 1)는 한 번이다.
TEST(ScriptObjects_InitBeforePrepare) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    ScriptObjectPrepare prepare;
    prepare.run = &SeededSeven;
    prepare.context = &fixture;
    const ObjectHandle seeded = fixture.Create(SeededType, prepare);
    REQUIRE(!seeded.IsNull());
    CHECK(fixture.IntIs(seeded, SeededSeedId, 7));
    CHECK(fixture.IntIs(seeded, SeededCountId, 1));
    const ObjectHandle plain = fixture.Create(SeededType);
    REQUIRE(!plain.IsNull());
    CHECK(fixture.IntIs(plain, SeededSeedId, 3));
    CHECK(fixture.IntIs(plain, SeededCountId, 1));
}

// so-D9: 실행 중 자기 취소는 정지했지만 아직 기다려지지 않은 하위 실행을 남긴다 — 남기지 않으면
// All이 영영 끝나지 않는다. 취소할 것이 없어 정지 수가 그대로다.
TEST(ScriptObjects_CancelKeepsUnawaitedChildren) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle juggler = fixture.Create(JugglerType);
    REQUIRE(!juggler.IsNull());
    fixture.target = juggler;
    REQUIRE(world.BeginPlay());
    REQUIRE(fixture.Tick());
    CHECK(fixture.running);
    CHECK(fixture.suspendedBefore == 1);
    CHECK(fixture.suspendedAfter == 1);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(juggler, JugglerMarkId, 110));
    CHECK(fixture.Vm().SuspendedCount() == 0);
    CHECK(!logs.Contains("pending script calls"));
}

// e10-D14·f-D1: 에셋 범위 Registry에는 Sparks 객체를 만들 수 없고(WrongContext), 노드는 클래스
// 참조(Sparks 클래스 TypeId — Base 밖은 거부)와 값 묶음으로 저장해 그래프로 왕복한다. World 범위가
// 읽은 클래스의 객체를 만들며 prepare가 묶음 값을 Sparks 필드에 적용한다. 없는 필드 이름은 만들기
// 실패이고 객체가 남지 않는다.
TEST(ScriptObjects_AssetBoundary) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TypeRegistry& types = fixture.types;
    Allocator& allocator = fixture.allocator;
    auto specType = types.Acquire(TypeIdOf<ScriptNodeSpec>());
    REQUIRE(specType);
    const Guid nodeField = FieldNamed(specType.Value().Schema(), "node");
    REQUIRE(nodeField != Guid{});
    {
        ObjectRegistry assets(allocator, types, AssetContext);
        ObjectRegistry loadedAssets(allocator, types, LoadedContext);
        {
            const uint32 warnings = logs.Warnings();
            auto stray = assets.NewObject<Object>(assets.OwnerAccess(), NodeType);
            REQUIRE(!stray);
            CHECK(stray.Error() == ErrorCode::WrongContext);
            CHECK(logs.Warnings() == warnings + 1);
            CHECK(logs.Contains("can only be made in the World its script session is bound to"));

            auto made =
                assets.NewObject<ScriptNodeSpec>(assets.OwnerAccess(), TypeIdOf<ScriptNodeSpec>());
            REQUIRE(made);
            const ObjectHandle spec = made.Value().Handle();
            {
                auto borrow = assets.ResolveForWrite<ScriptNodeSpec>(assets.OwnerAccess(), spec);
                REQUIRE(borrow);
                auto target = borrow.Value().Get();
                REQUIRE(target);
                ScriptNodeSpec& record = *target.Value();
                record.node = ClassRef<ScriptObjectProbe>(NodeType);
                REQUIRE(AddInt(types, allocator, record.values, "Seed", 9));
                REQUIRE(AddInt(types, allocator, record.values, "Code", 4));
            }

            FieldValue keeper(allocator);
            keeper.kind = ValueKind::ClassReference;
            keeper.guid = KeeperType;
            const PathStep nodeStep{nodeField};
            auto refused = PathWrite(assets, assets.OwnerAccess(), spec,
                                     PropertyPath{Span<const PathStep>(&nodeStep, 1)}, keeper);
            REQUIRE(!refused);
            CHECK(refused.Error() == ErrorCode::InvalidArgument);
            {
                auto kept = assets.Resolve<ScriptNodeSpec>(assets.OwnerAccess(), spec);
                REQUIRE(kept);
                auto keptRecord = kept.Value().Get();
                REQUIRE(keptRecord);
                CHECK(keptRecord.Value()->node.Id() == NodeType);
            }

            auto saved = SaveObjectGraph(allocator, assets, assets.OwnerAccess(), spec);
            REQUIRE(saved);
            auto loaded = LoadObjectGraph(allocator, loadedAssets, types,
                                          loadedAssets.OwnerAccess(), saved.Value().View());
            REQUIRE(loaded);
            const ObjectHandle copy = loaded.Value().Handle();
            auto again = SaveObjectGraph(allocator, loadedAssets, loadedAssets.OwnerAccess(), copy);
            REQUIRE(again);
            CHECK(SameBytes(saved.Value(), again.Value()));

            auto read = loadedAssets.Resolve<ScriptNodeSpec>(loadedAssets.OwnerAccess(), copy);
            REQUIRE(read);
            auto loadedRecord = read.Value().Get();
            REQUIRE(loadedRecord);
            const ScriptNodeSpec& record = *loadedRecord.Value();
            CHECK(record.node.Id() == NodeType);
            auto seed = record.values.GetInt64("Seed");
            CHECK(seed && seed.Value() == 9);
            auto code = record.values.GetInt64("Code");
            CHECK(code && code.Value() == 4);

            // World 범위: 읽은 클래스 참조를 World의 타입으로 확인하고 그 객체를 만든다.
            auto resolved = record.node.Resolve(types);
            REQUIRE(resolved);
            CHECK(resolved.Value().IsA(TypeIdOf<ScriptObjectProbe>()));
            AppliedValues applied{&fixture, record.node.Id(), &record.values};
            ScriptObjectPrepare prepare;
            prepare.run = &ApplyValues;
            prepare.context = &applied;
            const ObjectHandle node = fixture.Create(record.node.Id(), prepare);
            REQUIRE(!node.IsNull());
            CHECK(fixture.IntIs(node, NodeSeedId, 9));
            CHECK(fixture.IntIs(node, NodeCodeId, 4));
            CHECK(fixture.IntIs(node, NodeMarkId, 0));
            CHECK(fixture.Host().ScriptObjectCount() == 1);

            // 없는 필드 이름은 prepare 실패 — 만들기가 그 오류이고 객체가 남지 않는다.
            PropertyBag stale;
            REQUIRE(AddInt(types, allocator, stale, "Seed", 1));
            REQUIRE(AddInt(types, allocator, stale, "Missing", 2));
            AppliedValues missing{&fixture, NodeType, &stale};
            prepare.context = &missing;
            const uint32 errors = logs.Errors();
            auto failed = world.CreateScriptObject(NodeType, fixture.Host().Context(), prepare);
            REQUIRE(!failed);
            CHECK(failed.Error() == ErrorCode::NotFound);
            CHECK(logs.Errors() == errors + 1);
            CHECK(logs.Contains("its prepare step failed"));
            CHECK(fixture.Host().ScriptObjectCount() == 1);
        }

        CHECK(assets.Shutdown(assets.OwnerAccess()).IsOk());
        CHECK(loadedAssets.Shutdown(loadedAssets.OwnerAccess()).IsOk());
    }
}

} // namespace script_world_object_tests_file
