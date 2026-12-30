#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FieldNotifications.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime 엔진 수명 통로(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절 EI3b1b)의 시험이다.
// World 없이 등록이 채운 lifecycle 칸을 직접 부른다: hook 비트(기반 사슬 누적), Awake의 `$init`·
// fault Detach, Enable의 spawn·재활성화 fault, Detach 뒤 엔진 경로(Destroyed), Start 상태 기계
// (즉시·정지·pause·정지 중 비활성화·기반 파생·fault)와 완료 관찰자, Tick 인자 맞춤·fault, Destroy
// 뒤 Detach, 스크립트 단계 키, 진입 끝 필드 통지, 실행 중 진입 거부.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::MathTarget;
namespace script_lifecycle_tests_file {

namespace {

constexpr usize SchemaBytes = 1024;

// 엔진 Actor를 MathTarget(리플렉션 fixture — Notify 엔진 필드 offset)에 묶는다 — Sparks 수명
// 클래스가 된다.
constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{MathTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Offset", "id": @{MathTarget.offset}, "type": "vec3", "access": "readWrite" } ] }
] })";

// Trace는 hook 순서의 십진 기록이다: Awake 1, Enable 2, Start 3(정지 뒤 4), Disable 5, Destroy 6,
// 파생 Start 7. 실패 표지는 0 나눗셈으로 fault를 낸다.
constexpr StringView Program = R"(open class Plain : Actor {
    var Trace: int = 0;
}

open class Probe : Actor {
    var Trace: int = 0;
    var Ticks: int = 0;
    var Seen: float = 0.0;
    var Zero: int = 0;
    var FailAwake = false;
    var FailEnable = false;
    var FailStart = false;
    var FailTick = false;
    var WaitStart = false;
    var WaitAll = false;
    var WaitTwice = false;
    var Touch = false;

    on Awake() {
        Trace = Trace * 10 + 1;
        if (FailAwake) {
            Trace = Math.Div(Trace, Zero);
        }
    }

    on Enable() {
        Trace = Trace * 10 + 2;
        if (FailEnable) {
            Trace = Math.Div(Trace, Zero);
        }
    }

    on Start() {
        Trace = Trace * 10 + 3;
    }

    // Start hook 자리에 바꿔 끼운다(Scene — SL Start는 준비 대기만 기다릴 수 있다, 정지하는 Start
    // 모사).
    async fn Hold() {
        Trace = Trace * 10 + 3;
        if (FailStart) {
            Trace = Math.Div(Trace, Zero);
        }
        if (WaitStart) {
            await NextTick();
            Trace = Trace * 10 + 4;
        }
        if (WaitAll) {
            await All(Later(), NextTick());
            Trace = Trace * 10 + 4;
        }
        if (WaitTwice) {
            await NextTick();
            Trace = Trace * 10 + 8;
            await NextTick();
            Trace = Trace * 10 + 9;
        }
    }

    // 하위 실행(All 인자) — 두 번 정지한다.
    async fn Later() {
        await NextTick();
        await NextTick();
    }

    on Tick(dt: float) {
        Ticks = Ticks + 1;
        Seen = dt;
        if (Touch) {
            Offset.X = Offset.X + 1.0;
        }
        if (FailTick) {
            Trace = Math.Div(Trace, Zero);
        }
    }

    on Disable() {
        Trace = Trace * 10 + 5;
    }

    on Destroy() {
        Trace = Trace * 10 + 6;
        Offset.X = 66.0;
    }
}

class Child : Probe {
    on Start() {
        Trace = Trace * 10 + 7;
    }

    on Tick() {
        Ticks = Ticks + 100;
    }
}

class Heir : Probe {
}

class Late : Plain {
    on LateTick() {
        Trace = Trace + 1;
    }
}

class Seeded : Actor {
    var Trace: int = 0;

    on Awake() {
        Trace = Trace * 10 + 1;
    }

    fn Prime() {
        Log.Info("seed");
        Trace = 7;
    }
}
)";

constexpr TypeId PlainType{0, 0x501};
constexpr TypeId ProbeType{0, 0x502};
constexpr TypeId ChildType{0, 0x503};
constexpr TypeId HeirType{0, 0x504};
constexpr TypeId LateType{0, 0x505};
constexpr TypeId SeededType{0, 0x506};
constexpr Guid TraceId{0, 0x601};
constexpr Guid TicksId{0, 0x602};
constexpr Guid SeenId{0, 0x603};
constexpr Guid FailAwakeId{0, 0x605};
constexpr Guid FailEnableId{0, 0x606};
constexpr Guid FailStartId{0, 0x607};
constexpr Guid FailTickId{0, 0x608};
constexpr Guid WaitStartId{0, 0x609};
constexpr Guid TouchId{0, 0x60a};
constexpr Guid SeededTraceId{0, 0x60c};
constexpr Guid WaitAllId{0, 0x60d};
constexpr Guid WaitTwiceId{0, 0x60e};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Plain", "id": "00000000000000000000000000000501", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Probe", "id": "00000000000000000000000000000502", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Child", "id": "00000000000000000000000000000503", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Heir", "id": "00000000000000000000000000000504", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Late", "id": "00000000000000000000000000000505", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Seeded", "id": "00000000000000000000000000000506", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.Trace", "id": "00000000000000000000000000000601", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.Ticks", "id": "00000000000000000000000000000602", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.Seen", "id": "00000000000000000000000000000603", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.Zero", "id": "00000000000000000000000000000604", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.FailAwake", "id": "00000000000000000000000000000605", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.FailEnable", "id": "00000000000000000000000000000606", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.FailStart", "id": "00000000000000000000000000000607", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.FailTick", "id": "00000000000000000000000000000608", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.WaitStart", "id": "00000000000000000000000000000609", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.Touch", "id": "0000000000000000000000000000060a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Plain.Trace", "id": "0000000000000000000000000000060b", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Seeded.Trace", "id": "0000000000000000000000000000060c", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.WaitAll", "id": "0000000000000000000000000000060d", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.WaitTwice", "id": "0000000000000000000000000000060e", "aliases": [], "retired": false }
] })json";

constexpr double Frame = 1.0 / 60.0;

// 등록할 fixture·schema·모듈의 묶음이다(손 bytecode 모사 둘): Seeded는 `$init`을 Prime으로 바꿔
// 캡처할 수 없게 하고(NeedsInit — 로그를 남기는 초기화), Probe의 Start hook을 정지할 수 있는
// Hold로 바꾼다.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator), compiled(allocator) {
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;

    bool Prepare() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration) ||
            !ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return false;
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        auto& classes = const_cast<sparks::BytecodeModule*>(module)->classes;
        classes[ClassNamed(*module, "Seeded")].initializer = FunctionNamed(*module, "Seeded.Prime");
        auto& hooks = const_cast<sparks::BytecodeModule*>(module)->hooks;
        const sparks::BytecodeClass& probe = module->classes[ClassNamed(*module, "Probe")];
        bool patched = false;
        for (uint32 hook = probe.firstHook; hook < probe.firstHook + probe.hookCount; ++hook) {
            if (hooks[hook].kind == sparks::BytecodeHookKind::Start) {
                hooks[hook].function = FunctionNamed(*module, "Probe.Hold");
                patched = true;
            }
        }

        return patched;
    }
};

// Registry·runtime 한 벌이다(소멸 때 종료 순서 — 객체 회수, 타입 해제, runtime, Registry).
struct Bench {
    Bench(Allocator& allocator, Scene& owner) noexcept
        : memory(allocator), scene(owner), registry(allocator, owner.types, {0x5343, 2}),
          access(registry.OwnerAccess()), runtime(allocator, registry, access), reason(allocator) {
    }

    ~Bench() noexcept {
        static_cast<void>(registry.Shutdown(access));
        static_cast<void>(runtime.UnregisterClasses());
    }

    bool Start() noexcept {
        auto linked = runtime.AddModule(*scene.module, reason);
        if (!linked) {
            return FailWith("link", reason.View());
        }

        auto registered = runtime.RegisterClasses(*linked.Value(), reason);
        return registered || FailWith("register", reason.View());
    }

    const RuntimeExternalInstanceOps* OpsOf(TypeId type) noexcept {
        auto lease = scene.types.Acquire(type);
        return lease ? &lease.Value().Ops().externalInstance : nullptr;
    }

    // type 클래스 객체의 수명 통로를 부른다.
    Result<ExternalLifecycleOutcome> Run(TypeId type, ObjectHandle object,
                                         const ExternalLifecycleCall& call) noexcept {
        const RuntimeExternalInstanceOps* ops = OpsOf(type);
        if (ops == nullptr || ops->lifecycle == nullptr) {
            return Result<ExternalLifecycleOutcome>::Failure(ErrorCode::Unsupported);
        }

        return ops->lifecycle(*ops, object, call);
    }

    uint32 InstanceOf(ObjectHandle object) noexcept {
        auto vm = runtime.Host().ToVm(object);
        return vm ? runtime.Session().Find(vm.Value()) : sparks::NoBytecodeIndex;
    }

    Result<int64> ReadInt(ObjectHandle object, Guid id) noexcept {
        FieldValue value(memory);
        const PathStep step{id};
        if (auto read = PathRead(registry, access, object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return Result<int64>::Failure(read.Error());
        }

        return Result<int64>::Success(value.signedInteger);
    }

    Result<void> WriteBool(ObjectHandle object, Guid id, bool flag) noexcept {
        FieldValue value(memory);
        value.kind = ValueKind::Bool;
        value.boolean = flag;
        const PathStep step{id};
        return PathWrite(registry, access, object, PropertyPath{Span<const PathStep>(&step, 1)},
                         value);
    }

    // 엔진 Offset 필드(MathTarget.offset)의 FieldId다.
    Guid OffsetId() noexcept {
        auto lease = scene.types.Acquire(TypeIdOf<MathTarget>());
        if (!lease) {
            return Guid{};
        }

        for (const FieldSchema& field : lease.Value().Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == "offset") {
                return field.id;
            }
        }

        return Guid{};
    }

    // 엔진 Offset 필드의 X다(C++ 객체를 읽는다 — 없으면 NaN 대신 -1).
    double OffsetX(ObjectHandle object) noexcept {
        auto borrow = registry.Resolve<MathTarget>(access, object);
        if (!borrow) {
            return -1.0;
        }

        auto target = borrow.Value().Get();
        return target ? static_cast<double>(target.Value()->offset.x) : -1.0;
    }

    Allocator& memory;
    Scene& scene;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
};

ExternalLifecycleCall Call(ExternalLifecycleHook hook, uint64 frame = 1, uint8 phase = 0) noexcept {
    ExternalLifecycleCall call;
    call.hook = hook;
    call.frameIndex = frame;
    call.phase = phase;
    return call;
}

ExternalLifecycleCall Spawning(ExternalLifecycleHook hook) noexcept {
    ExternalLifecycleCall call = Call(hook);
    call.spawning = true;
    call.fresh = hook == ExternalLifecycleHook::Awake;
    return call;
}

bool Outcome(const Result<ExternalLifecycleOutcome>& result,
             ExternalLifecycleOutcome expected) noexcept {
    if (!result) {
        return FailWith("lifecycle", ErrorCodeName(result.Error()));
    }

    return result.Value() == expected;
}

// 완료 관찰자 기록이다.
struct Observed {
    uint32 count = 0;
    ObjectHandle last;
};

void Observe(void* user, ObjectHandle handle) noexcept {
    Observed& observed = *static_cast<Observed*>(user);
    ++observed.count;
    observed.last = handle;
}

// 생성 묶음의 Awake·Enable(spawning)을 부른다.
bool Spawn(Bench& bench, TypeId type, ObjectHandle object) noexcept {
    return Outcome(bench.Run(type, object, Spawning(ExternalLifecycleHook::Awake)),
                   ExternalLifecycleOutcome::Done) &&
           Outcome(bench.Run(type, object, Spawning(ExternalLifecycleHook::Enable)),
                   ExternalLifecycleOutcome::Done);
}

bool TraceIs(Bench& bench, ObjectHandle object, int64 expected) noexcept {
    auto trace = bench.ReadInt(object, TraceId);
    if (!trace) {
        return FailWith("trace", ErrorCodeName(trace.Error()));
    }

    return trace.Value() == expected;
}

constexpr uint32 Bit(ExternalLifecycleHook hook) noexcept {
    return ExternalLifecycleHookBit(hook);
}

constexpr uint32 AlwaysBits =
    Bit(ExternalLifecycleHook::Awake) | Bit(ExternalLifecycleHook::Enable) |
    Bit(ExternalLifecycleHook::Disable) | Bit(ExternalLifecycleHook::Destroy) |
    Bit(ExternalLifecycleHook::Construct);

} // namespace

// hook 비트: hook 없는 클래스는 늘 싣는 넷, 선언한 Start·Tick 계열이 더해지고 기반 Sparks 사슬이
// 누적된다.
TEST(ScriptLifecycle_HookBits) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    const uint32 probeBits =
        AlwaysBits | Bit(ExternalLifecycleHook::Start) | Bit(ExternalLifecycleHook::Tick);
    REQUIRE(bench.OpsOf(PlainType));
    CHECK(bench.OpsOf(PlainType)->lifecycleHooks == AlwaysBits);
    CHECK(bench.OpsOf(PlainType)->lifecycle != nullptr);
    CHECK(bench.OpsOf(ProbeType)->lifecycleHooks == probeBits);
    CHECK(bench.OpsOf(ChildType)->lifecycleHooks == probeBits);
    CHECK(bench.OpsOf(HeirType)->lifecycleHooks == probeBits);
    CHECK(bench.OpsOf(LateType)->lifecycleHooks ==
          (AlwaysBits | Bit(ExternalLifecycleHook::LateTick)));
}

// Awake: NeedsInit 클래스의 새 객체는 `$init`이 Awake hook 앞이고, fresh가 아니면 없다. Awake
// fault는 Faulted이고 instance를 뗀다 — 뒤 Destroy 통로는 할 일이 없고, 엔진 경로 읽기·쓰기는
// Destroyed다.
TEST(ScriptLifecycle_AwakeInitAndFault) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    auto fresh = bench.registry.NewObject<MathTarget>(bench.access, SeededType, {}, {});
    auto loaded = bench.registry.NewObject<MathTarget>(bench.access, SeededType, {}, {});
    REQUIRE(fresh);
    REQUIRE(loaded);
    CHECK(Outcome(
        bench.Run(SeededType, fresh.Value().Handle(), Spawning(ExternalLifecycleHook::Awake)),
        ExternalLifecycleOutcome::Done));
    auto seeded = bench.ReadInt(fresh.Value().Handle(), SeededTraceId);
    REQUIRE(seeded);
    CHECK(seeded.Value() == 71);
    ExternalLifecycleCall adopted = Spawning(ExternalLifecycleHook::Awake);
    adopted.fresh = false;
    CHECK(Outcome(bench.Run(SeededType, loaded.Value().Handle(), adopted),
                  ExternalLifecycleOutcome::Done));
    auto plain = bench.ReadInt(loaded.Value().Handle(), SeededTraceId);
    REQUIRE(plain);
    CHECK(plain.Value() == 1);

    auto broken = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    REQUIRE(broken);
    const ObjectHandle handle = broken.Value().Handle();
    REQUIRE(bench.WriteBool(handle, FailAwakeId, true));
    CHECK(Outcome(bench.Run(ProbeType, handle, Spawning(ExternalLifecycleHook::Awake)),
                  ExternalLifecycleOutcome::Faulted));
    CHECK(bench.InstanceOf(handle) == sparks::NoBytecodeIndex);
    CHECK(Outcome(bench.Run(ProbeType, handle, Call(ExternalLifecycleHook::Destroy)),
                  ExternalLifecycleOutcome::Done));
    CHECK(bench.ReadInt(handle, TraceId).Error() == ErrorCode::Destroyed);
    CHECK(bench.WriteBool(handle, FailAwakeId, false).Error() == ErrorCode::Destroyed);
    REQUIRE(bench.registry.RequestDestroy(bench.access, handle));
    broken.Value().Reset();
    REQUIRE(bench.registry.Collect(bench.access));
    CHECK(bench.runtime.Session().AttachedCount() == 2);
}

// Enable: spawning fault는 Faulted·Detach, 재활성화(꺼진 채 Spawn 뒤 켜기 — 첫 Enable이어도
// spawning 거짓) fault는 Done이고 VM이 격리한다(뒤 Tick hook 없음).
TEST(ScriptLifecycle_EnableFaults) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    auto spawned = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    auto later = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    REQUIRE(spawned);
    REQUIRE(later);
    const ObjectHandle first = spawned.Value().Handle();
    const ObjectHandle second = later.Value().Handle();
    REQUIRE(bench.WriteBool(first, FailEnableId, true));
    REQUIRE(bench.WriteBool(second, FailEnableId, true));
    CHECK(Outcome(bench.Run(ProbeType, first, Spawning(ExternalLifecycleHook::Awake)),
                  ExternalLifecycleOutcome::Done));
    CHECK(Outcome(bench.Run(ProbeType, first, Spawning(ExternalLifecycleHook::Enable)),
                  ExternalLifecycleOutcome::Faulted));
    CHECK(bench.InstanceOf(first) == sparks::NoBytecodeIndex);

    CHECK(Outcome(bench.Run(ProbeType, second, Spawning(ExternalLifecycleHook::Awake)),
                  ExternalLifecycleOutcome::Done));
    CHECK(Outcome(bench.Run(ProbeType, second, Call(ExternalLifecycleHook::Enable)),
                  ExternalLifecycleOutcome::Done));
    CHECK(bench.InstanceOf(second) != sparks::NoBytecodeIndex);
    CHECK(Outcome(bench.Run(ProbeType, second, Call(ExternalLifecycleHook::Tick)),
                  ExternalLifecycleOutcome::Done));
    auto ticks = bench.ReadInt(second, TicksId);
    REQUIRE(ticks);
    CHECK(ticks.Value() == 0);
}

// Start: 즉시 끝은 Done(관찰자 없음), 정지는 Pending → 재개 뒤 SettleStarts에서 관찰자 한 번,
// pause는 Pending·hook 없음 → RunWantedStarts가 돌림, 정지 중 Disable → 재활성화 Enable이 처음부터
// 다시 돌림(바로 끝나면 진입 끝에 관찰자), 기반·파생 중 기반만 정지, Start fault는 Done.
// 프레임 경계(VM BeginFrame): 연 프레임 안에서 등록한 NextTick은 그 프레임 Advance에서 풀리지 않고
// 다음 프레임(BeginFrame → Advance)에서 풀린다. 단계 밖 BeginFrame은 실행 중이면 WrongContext다.
TEST(ScriptLifecycle_BeginFrameDefersNextTick) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    Observed observed;
    bench.runtime.SetStartObserver(&Observe, &observed);
    auto waiting = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    REQUIRE(waiting);
    const ObjectHandle object = waiting.Value().Handle();
    REQUIRE(bench.WriteBool(object, WaitStartId, true));
    const uint64 frame = bench.runtime.Session().Frame();
    REQUIRE(bench.runtime.BeginFrame());
    CHECK(bench.runtime.Session().Frame() == frame + 1);
    REQUIRE(Spawn(bench, ProbeType, object));
    CHECK(Outcome(bench.Run(ProbeType, object, Call(ExternalLifecycleHook::Start)),
                  ExternalLifecycleOutcome::Pending));
    REQUIRE(bench.runtime.Advance(Frame, Frame));
    CHECK(bench.runtime.Session().Frame() == frame + 1);
    bench.runtime.SettleStarts();
    CHECK(TraceIs(bench, object, 123));
    CHECK(observed.count == 0);
    REQUIRE(bench.runtime.BeginFrame());
    REQUIRE(bench.runtime.Advance(Frame, Frame));
    CHECK(bench.runtime.Session().Frame() == frame + 2);
    bench.runtime.SettleStarts();
    CHECK(TraceIs(bench, object, 1234));
    CHECK(observed.count == 1);
    // BeginFrame 없는 Advance는 프레임을 올린다(단독 VM).
    REQUIRE(bench.runtime.Advance(Frame, Frame));
    CHECK(bench.runtime.Session().Frame() == frame + 3);
}

// pause 중 미룬 Start는 객체가 파괴 대기가 되면 pause를 풀어도 돌지 않는다(b2-D7). 원함으로 남아
// 파괴 적용의 Detach가 지운다 — 파괴 대기가 풀리는 경로는 없지만 남은 것을 보이려 조회를 끈다.
TEST(ScriptLifecycle_WantedStartSkipsPendingDestroy) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    Observed observed;
    bench.runtime.SetStartObserver(&Observe, &observed);
    auto created = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    REQUIRE(created);
    ObjectHandle object = created.Value().Handle();
    REQUIRE(Spawn(bench, ProbeType, object));
    ExternalLifecycleCall pausedStart = Call(ExternalLifecycleHook::Start);
    pausedStart.paused = true;
    CHECK(Outcome(bench.Run(ProbeType, object, pausedStart), ExternalLifecycleOutcome::Pending));
    CHECK(TraceIs(bench, object, 12));

    bench.runtime.Host().SetPendingDestroyQuery(
        [](void* context, ObjectHandle candidate) noexcept {
            return candidate == *static_cast<const ObjectHandle*>(context);
        },
        &object);
    REQUIRE(bench.runtime.RunWantedStarts(false));
    CHECK(TraceIs(bench, object, 12));
    CHECK(bench.runtime.PendingDestroyHookSkips() == 1);
    CHECK(observed.count == 0);

    bench.runtime.Host().SetPendingDestroyQuery(nullptr, nullptr);
    REQUIRE(bench.runtime.RunWantedStarts(false));
    CHECK(TraceIs(bench, object, 123));
    CHECK(observed.count == 1);
}

TEST(ScriptLifecycle_StartStates) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    Observed observed;
    bench.runtime.SetStartObserver(&Observe, &observed);
    auto quick = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    auto waiting = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    auto paused = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    auto cancelled = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    auto derived = bench.registry.NewObject<MathTarget>(bench.access, ChildType, {}, {});
    auto faulty = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    REQUIRE(quick && waiting && paused && cancelled && derived && faulty);

    // 즉시 끝.
    const ObjectHandle a = quick.Value().Handle();
    REQUIRE(Spawn(bench, ProbeType, a));
    CHECK(Outcome(bench.Run(ProbeType, a, Call(ExternalLifecycleHook::Start)),
                  ExternalLifecycleOutcome::Done));
    CHECK(TraceIs(bench, a, 123));
    CHECK(observed.count == 0);

    // 정지 → 재개 → SettleStarts.
    const ObjectHandle b = waiting.Value().Handle();
    REQUIRE(bench.WriteBool(b, WaitStartId, true));
    REQUIRE(Spawn(bench, ProbeType, b));
    CHECK(Outcome(bench.Run(ProbeType, b, Call(ExternalLifecycleHook::Start)),
                  ExternalLifecycleOutcome::Pending));
    CHECK(bench.runtime.Session().StartExecutions(bench.InstanceOf(b)) == 1);
    bench.runtime.SettleStarts();
    CHECK(observed.count == 0);
    REQUIRE(bench.runtime.Advance(Frame, Frame));
    CHECK(TraceIs(bench, b, 1234));
    CHECK(observed.count == 0);
    bench.runtime.SettleStarts();
    CHECK(observed.count == 1);
    CHECK(observed.last == b);
    bench.runtime.SettleStarts();
    CHECK(observed.count == 1);

    // pause: hook 없이 보류 → pause 중 RunWantedStarts는 없음 → 풀린 뒤 돈다.
    const ObjectHandle c = paused.Value().Handle();
    REQUIRE(Spawn(bench, ProbeType, c));
    ExternalLifecycleCall pausedStart = Call(ExternalLifecycleHook::Start);
    pausedStart.paused = true;
    CHECK(Outcome(bench.Run(ProbeType, c, pausedStart), ExternalLifecycleOutcome::Pending));
    CHECK(TraceIs(bench, c, 12));
    REQUIRE(bench.runtime.RunWantedStarts(true));
    CHECK(TraceIs(bench, c, 12));
    REQUIRE(bench.runtime.RunWantedStarts(false));
    CHECK(TraceIs(bench, c, 123));
    CHECK(observed.count == 2);
    CHECK(observed.last == c);

    // 정지 중 Disable → 재활성화가 Start를 처음부터(이번엔 바로 끝난다).
    const ObjectHandle d = cancelled.Value().Handle();
    REQUIRE(bench.WriteBool(d, WaitStartId, true));
    REQUIRE(Spawn(bench, ProbeType, d));
    CHECK(Outcome(bench.Run(ProbeType, d, Call(ExternalLifecycleHook::Start)),
                  ExternalLifecycleOutcome::Pending));
    CHECK(Outcome(bench.Run(ProbeType, d, Call(ExternalLifecycleHook::Disable)),
                  ExternalLifecycleOutcome::Done));
    CHECK(bench.runtime.Session().StartExecutions(bench.InstanceOf(d)) == 0);
    REQUIRE(bench.runtime.RunWantedStarts(false)); // 꺼진 instance는 돌리지 않는다
    CHECK(TraceIs(bench, d, 1235));
    REQUIRE(bench.WriteBool(d, WaitStartId, false));
    CHECK(Outcome(bench.Run(ProbeType, d, Call(ExternalLifecycleHook::Enable)),
                  ExternalLifecycleOutcome::Done));
    CHECK(TraceIs(bench, d, 123523));
    CHECK(observed.count == 3);
    CHECK(observed.last == d);

    // 기반 Start만 정지: 실행 수 1, 재개 뒤 끝.
    const ObjectHandle e = derived.Value().Handle();
    REQUIRE(bench.WriteBool(e, WaitStartId, true));
    REQUIRE(Spawn(bench, ChildType, e));
    CHECK(Outcome(bench.Run(ChildType, e, Call(ExternalLifecycleHook::Start)),
                  ExternalLifecycleOutcome::Pending));
    CHECK(TraceIs(bench, e, 1237));
    CHECK(bench.runtime.Session().StartExecutions(bench.InstanceOf(e)) == 1);
    REQUIRE(bench.runtime.Advance(Frame, Frame));
    bench.runtime.SettleStarts();
    CHECK(TraceIs(bench, e, 12374));
    CHECK(observed.count == 4);
    CHECK(observed.last == e);

    // Start fault: VM이 격리하고 끝이다(관찰자 없음).
    const ObjectHandle f = faulty.Value().Handle();
    REQUIRE(bench.WriteBool(f, FailStartId, true));
    REQUIRE(Spawn(bench, ProbeType, f));
    CHECK(Outcome(bench.Run(ProbeType, f, Call(ExternalLifecycleHook::Start)),
                  ExternalLifecycleOutcome::Done));
    CHECK(observed.count == 4);
}

// Start 실행 수: All로 정지한 Start는 루트 실행 하나(하위 실행 제외 — 하위가 다시 정지해도 같다),
// 재개 뒤 다시 정지한 Start는 같은 실행이다.
TEST(ScriptLifecycle_StartExecutionCount) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    Observed observed;
    bench.runtime.SetStartObserver(&Observe, &observed);
    auto all = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    auto twice = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    REQUIRE(all && twice);
    const ObjectHandle a = all.Value().Handle();
    const ObjectHandle b = twice.Value().Handle();
    REQUIRE(bench.WriteBool(a, WaitAllId, true));
    REQUIRE(bench.WriteBool(b, WaitTwiceId, true));
    REQUIRE(Spawn(bench, ProbeType, a));
    REQUIRE(Spawn(bench, ProbeType, b));
    CHECK(Outcome(bench.Run(ProbeType, a, Call(ExternalLifecycleHook::Start)),
                  ExternalLifecycleOutcome::Pending));
    CHECK(Outcome(bench.Run(ProbeType, b, Call(ExternalLifecycleHook::Start)),
                  ExternalLifecycleOutcome::Pending));
    const uint32 instanceA = bench.InstanceOf(a);
    const uint32 instanceB = bench.InstanceOf(b);
    CHECK(bench.runtime.Session().StartExecutions(instanceA) == 1);
    CHECK(bench.runtime.Session().StartExecutions(instanceB) == 1);

    REQUIRE(bench.runtime.Advance(Frame, Frame));
    bench.runtime.SettleStarts();
    CHECK(bench.runtime.Session().StartExecutions(instanceA) == 1); // 하위가 다시 정지했다
    CHECK(bench.runtime.Session().StartExecutions(instanceB) == 1); // 같은 실행이 다시 정지했다
    CHECK(TraceIs(bench, b, 1238));
    CHECK(observed.count == 0);

    for (uint32 frame = 0; frame < 4 && observed.count < 2; ++frame) {
        REQUIRE(bench.runtime.Advance(Frame, Frame));
        bench.runtime.SettleStarts();
    }

    CHECK(bench.runtime.Session().StartExecutions(instanceA) == 0);
    CHECK(bench.runtime.Session().StartExecutions(instanceB) == 0);
    CHECK(TraceIs(bench, a, 1234));
    CHECK(TraceIs(bench, b, 12389));
    CHECK(observed.count == 2);
}

// Tick: dt 전달, 한 사슬의 dt 있는·없는 hook, fault 뒤 다음 Tick hook 없음.
TEST(ScriptLifecycle_TickArguments) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    auto probe = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    auto child = bench.registry.NewObject<MathTarget>(bench.access, ChildType, {}, {});
    auto faulty = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    REQUIRE(probe && child && faulty);
    const ObjectHandle a = probe.Value().Handle();
    const ObjectHandle b = child.Value().Handle();
    const ObjectHandle c = faulty.Value().Handle();
    REQUIRE(Spawn(bench, ProbeType, a));
    REQUIRE(Spawn(bench, ChildType, b));
    REQUIRE(bench.WriteBool(c, FailTickId, true));
    REQUIRE(Spawn(bench, ProbeType, c));

    ExternalLifecycleCall tick = Call(ExternalLifecycleHook::Tick);
    tick.deltaSeconds = 0.25;
    CHECK(Outcome(bench.Run(ProbeType, a, tick), ExternalLifecycleOutcome::Done));
    FieldValue seen(allocator);
    const PathStep step{SeenId};
    REQUIRE(PathRead(bench.registry, bench.access, a, PropertyPath{Span<const PathStep>(&step, 1)},
                     seen));
    CHECK(seen.float64 == 0.25);
    CHECK(bench.ReadInt(a, TicksId).Value() == 1);

    CHECK(Outcome(bench.Run(ChildType, b, tick), ExternalLifecycleOutcome::Done));
    CHECK(bench.ReadInt(b, TicksId).Value() == 101);

    CHECK(Outcome(bench.Run(ProbeType, c, tick), ExternalLifecycleOutcome::Done));
    CHECK(bench.ReadInt(c, TicksId).Value() == 1);
    CHECK(Outcome(bench.Run(ProbeType, c, tick), ExternalLifecycleOutcome::Done));
    CHECK(bench.ReadInt(c, TicksId).Value() == 1);
}

// Destroy: hook 뒤 instance가 없고(엔진 경로 Destroyed), 뒤 release(회수)는 할 일이 없다.
TEST(ScriptLifecycle_DestroyDetaches) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    auto probe = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    REQUIRE(probe);
    const ObjectHandle a = probe.Value().Handle();
    REQUIRE(Spawn(bench, ProbeType, a));
    CHECK(Outcome(bench.Run(ProbeType, a, Call(ExternalLifecycleHook::Destroy)),
                  ExternalLifecycleOutcome::Done));
    CHECK(bench.InstanceOf(a) == sparks::NoBytecodeIndex);
    CHECK(bench.ReadInt(a, TraceId).Error() == ErrorCode::Destroyed);
    // Destroy hook이 엔진 필드에 쓴 값은 남는다(hook이 돌았다).
    CHECK(bench.OffsetX(a) == 66.0);
    CHECK(Outcome(bench.Run(ProbeType, a, Call(ExternalLifecycleHook::Tick)),
                  ExternalLifecycleOutcome::Done));
    REQUIRE(bench.registry.RequestDestroy(bench.access, a));
    probe.Value().Reset();
    REQUIRE(bench.registry.Collect(bench.access));
    CHECK(bench.runtime.Session().AttachedCount() == 0);
}

// 스크립트 단계: 같은 (프레임, phase, 종류) 진입 여럿에 단계 하나, 프레임·phase·종류가 바뀌거나
// 사이에 재개 단계가 끼면 다시, FixedTick·Awake·Enable·Start 다시 돌리기는 열지 않는다.
TEST(ScriptLifecycle_StageKey) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    auto first = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    auto second = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    REQUIRE(first && second);
    const ObjectHandle a = first.Value().Handle();
    const ObjectHandle b = second.Value().Handle();
    const uint64 start = bench.runtime.LifecycleStagesOpened();
    REQUIRE(Spawn(bench, ProbeType, a));
    REQUIRE(Spawn(bench, ProbeType, b));
    CHECK(bench.runtime.LifecycleStagesOpened() == start);

    REQUIRE(bench.Run(ProbeType, a, Call(ExternalLifecycleHook::Tick, 1, 0)));
    REQUIRE(bench.Run(ProbeType, b, Call(ExternalLifecycleHook::Tick, 1, 0)));
    CHECK(bench.runtime.LifecycleStagesOpened() == start + 1);
    REQUIRE(bench.Run(ProbeType, a, Call(ExternalLifecycleHook::Tick, 1, 2)));
    CHECK(bench.runtime.LifecycleStagesOpened() == start + 2);
    REQUIRE(bench.Run(ProbeType, a, Call(ExternalLifecycleHook::Tick, 2, 2)));
    REQUIRE(bench.Run(ProbeType, b, Call(ExternalLifecycleHook::Tick, 2, 2)));
    CHECK(bench.runtime.LifecycleStagesOpened() == start + 3);
    REQUIRE(bench.runtime.Advance(Frame, Frame));
    REQUIRE(bench.Run(ProbeType, a, Call(ExternalLifecycleHook::Tick, 2, 2)));
    CHECK(bench.runtime.LifecycleStagesOpened() == start + 4);
    REQUIRE(bench.Run(ProbeType, a, Call(ExternalLifecycleHook::FixedTick, 2, 2)));
    CHECK(bench.runtime.LifecycleStagesOpened() == start + 4);
    REQUIRE(bench.Run(ProbeType, a, Call(ExternalLifecycleHook::Start, 2, 2)));
    CHECK(bench.runtime.LifecycleStagesOpened() == start + 5);

    // 정지 중 비활성화 → 재활성화의 Start 다시 돌리기는 단계를 열지 않는다.
    REQUIRE(bench.WriteBool(b, WaitStartId, true));
    REQUIRE(bench.Run(ProbeType, b, Call(ExternalLifecycleHook::Start, 2, 2)));
    CHECK(bench.runtime.LifecycleStagesOpened() == start + 5);
    REQUIRE(bench.Run(ProbeType, b, Call(ExternalLifecycleHook::Disable, 3, 0)));
    REQUIRE(bench.Run(ProbeType, b, Call(ExternalLifecycleHook::Enable, 3, 0)));
    CHECK(TraceIs(bench, b, 123523));
    CHECK(bench.runtime.LifecycleStagesOpened() == start + 5);
}

// 진입 끝에 필드 통지가 나간다(FlushFieldWrites를 따로 부르지 않는다).
TEST(ScriptLifecycle_EntryFlushesWrites) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    auto probe = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    REQUIRE(probe);
    const ObjectHandle a = probe.Value().Handle();
    REQUIRE(Spawn(bench, ProbeType, a));
    uint32 changes = 0;
    auto subscribed = bench.registry.TrySubscribe(
        bench.access, a, NotifyTarget{TicksId},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept { ++changes; }));
    REQUIRE(subscribed);
    REQUIRE(bench.Run(ProbeType, a, Call(ExternalLifecycleHook::Tick)));
    CHECK(changes == 1);
}

// 바깥 진입 끝의 필드 통지 안에서 다시 들어온 수명 진입(엔진 handler → 활성 전환)의 스크립트 필드
// 쓰기도 같은 바깥 진입 안에서 통지된다(안쪽 진입 끝은 비우지 않고 바깥이 빌 때까지 돈다).
TEST(ScriptLifecycle_ReentrantWritesNotifyInSameEntry) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    auto first = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    auto second = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    REQUIRE(first && second);
    const ObjectHandle a = first.Value().Handle();
    const ObjectHandle b = second.Value().Handle();
    REQUIRE(Spawn(bench, ProbeType, a));
    REQUIRE(Spawn(bench, ProbeType, b));
    REQUIRE(bench.Run(ProbeType, b, Call(ExternalLifecycleHook::Disable)));
    uint32 traceChanges = 0;
    bool enabled = false;
    auto onTicks = bench.registry.TrySubscribe(
        bench.access, a, NotifyTarget{TicksId},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            if (!enabled) {
                enabled = true;
                auto inner = bench.Run(ProbeType, b, Call(ExternalLifecycleHook::Enable));
                CHECK(inner.IsOk());
            }
        }));
    auto onTrace = bench.registry.TrySubscribe(
        bench.access, b, NotifyTarget{TraceId},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept { ++traceChanges; }));
    REQUIRE(onTicks);
    REQUIRE(onTrace);
    REQUIRE(bench.Run(ProbeType, a, Call(ExternalLifecycleHook::Tick)));
    CHECK(enabled);
    CHECK(traceChanges == 1);
    CHECK(TraceIs(bench, b, 1252));
    // 다시 쓰면 또 알린다(큐 표지가 남아 막히지 않는다).
    REQUIRE(bench.Run(ProbeType, b, Call(ExternalLifecycleHook::Disable)));
    CHECK(traceChanges == 2);
}

// VM 실행 중(native 호출 안 — 스크립트의 엔진 필드 쓰기 통지)의 수명 진입은 WrongContext다.
TEST(ScriptLifecycle_NestedEntryRefused) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    auto probe = bench.registry.NewObject<MathTarget>(bench.access, ProbeType, {}, {});
    REQUIRE(probe);
    const ObjectHandle a = probe.Value().Handle();
    REQUIRE(Spawn(bench, ProbeType, a));
    REQUIRE(bench.WriteBool(a, TouchId, true));
    const Guid offsetId = bench.OffsetId();
    REQUIRE(offsetId != Guid{});
    uint32 calls = 0;
    ErrorCode nested = ErrorCode::None;
    auto subscribed = bench.registry.TrySubscribe(
        bench.access, a, NotifyTarget{offsetId},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            ++calls;
            if (bench.runtime.Session().Running()) {
                auto inner = bench.Run(ProbeType, a, Call(ExternalLifecycleHook::Tick));
                nested = inner ? ErrorCode::None : inner.Error();
            }
        }));
    REQUIRE(subscribed);
    REQUIRE(bench.Run(ProbeType, a, Call(ExternalLifecycleHook::Tick)));
    CHECK(calls >= 1);
    CHECK(nested == ErrorCode::WrongContext);
    CHECK(bench.ReadInt(a, TicksId).Value() == 1);
}

} // namespace script_lifecycle_tests_file
