#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptHost 가상 호출(Docs/Design/ScriptRuntime/41-EI10b.ko.md 33.8.14)의 시험이다. 두 모듈(Base·
// Main — Main이 Base를 import)의 Sparks 클래스에서 Awake가 `open fn` 호출과 Sparks interface 호출을
// CALLV로 하고, host가 수신자 클래스 사슬에서 대상을 고른다: 같은 모듈 파생·다른 모듈 파생 재정의,
// 물려받은 구현, 표에 없는 이름(원인 로그 뒤 Faulted), instance 없는 수신자(Awake fault로 뗀 객체 —
// 원인 로그 뒤 Faulted), async 재정의의 정지·재개. 죽은 수신자는 VM이 host 앞에서
// 거른다(SparksVmHost 시험).
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::MathTarget;
namespace script_virtual_call_tests_file {

namespace {

constexpr usize SchemaBytes = 1024;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{MathTarget}, "kind": "object", "scriptExtensible": true }
] })";

// Trace = Step(1) * 100 + Score()다: Root 101, Near 2101(같은 모듈 파생), Leaf 1105(다른 모듈 파생
// — base 호출 포함), Plain 101(물려받은 구현). Enable은 Peer의 Step을 가상 호출한다.
constexpr StringView BaseProgram = R"(interface Scorer {
    fn Score(): int;
}

open class Root : Actor, Scorer {
    var Trace: int = 0;
    var Zero: int = 0;
    var FailAwake = false;
    var Peer: Root?;

    on Awake() {
        if (FailAwake) {
            Trace = Math.Div(Trace, Zero);
        }

        let scorer: Scorer = this;
        Trace = Step(1) * 100 + scorer.Score();
    }

    on Enable() {
        if (let other = Peer) {
            Trace = other.Step(2);
        }
    }

    open fn Step(value: int): int {
        return value;
    }

    open fn Score(): int {
        return 1;
    }

    // async 가상 호출(정지하는 재정의 — Leaf)을 기다린다.
    async fn Drive() {
        await Settle();
    }

    open async fn Settle() {
        await NextTick();
        Trace = Trace + 1;
    }
}

class Near : Root {
    override fn Step(value: int): int {
        return value + 20;
    }
}
)";

constexpr StringView MainProgram = R"(import Base;

class Leaf : Root {
    override fn Step(value: int): int {
        return base.Step(value) + 10;
    }

    override fn Score(): int {
        return 5;
    }

    override async fn Settle() {
        await NextTick();
        Trace = Trace + 7;
    }
}

class Plain : Root {
}
)";

constexpr double Frame = 1.0 / 60.0;
constexpr TypeId RootType{0, 0x701};
constexpr TypeId NearType{0, 0x702};
constexpr TypeId LeafType{0, 0x703};
constexpr TypeId PlainType{0, 0x704};
constexpr Guid TraceId{0, 0x801};
constexpr Guid FailAwakeId{0, 0x803};
constexpr Guid PeerId{0, 0x804};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Base.Root", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Base.Near", "id": "00000000000000000000000000000702", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Leaf", "id": "00000000000000000000000000000703", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Plain", "id": "00000000000000000000000000000704", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Base.Root.Trace", "id": "00000000000000000000000000000801", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Base.Root.Zero", "id": "00000000000000000000000000000802", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Base.Root.FailAwake", "id": "00000000000000000000000000000803", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Base.Root.Peer", "id": "00000000000000000000000000000804", "aliases": [], "retired": false }
] })json";

// 컴파일한 두 모듈이다. missing이면 Base의 `Root.Step` 가상 참조 이름을 `Root.Missing`으로 바꾼다
// (표에 없는 이름 — 묶음은 이름만 기억하므로 링크는 된다).
struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator), compiled(allocator) {
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;

    bool Prepare(bool missing) noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration) ||
            !ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return false;
        }

        if (!compiled.BuildPair(schema.View(), "Base.spark", BaseProgram, "Main.spark", MainProgram,
                                Manifest)) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        return !missing || Rename(*const_cast<sparks::BytecodeModule*>(compiled.Module(0)));
    }

    // Step 가상 참조의 이름을 새 문자열 `Root.Missing`으로 바꾼다.
    static bool Rename(sparks::BytecodeModule& module) noexcept {
        constexpr StringView Missing = "Root.Missing";
        const uint32 offset = static_cast<uint32>(module.stringBytes.Size());
        for (const char byte : Missing) {
            if (!module.stringBytes.TryPushBack(byte)) {
                return false;
            }
        }

        if (!module.stringOffsets.TryPushBack(offset) ||
            !module.stringLengths.TryPushBack(static_cast<uint32>(Missing.ByteCount()))) {
            return false;
        }

        bool renamed = false;
        for (sparks::BytecodeRef& ref : module.refs) {
            if (ref.kind == sparks::BytecodeRefKind::VirtualFunction &&
                module.String(ref.name).EndsWith(".Step", StringComparison::CaseSensitive)) {
                ref.name = static_cast<uint32>(module.stringOffsets.Size() - 1);
                renamed = true;
            }
        }

        return renamed;
    }
};

// Registry·runtime 한 벌이다(소멸 때 종료 순서 — 객체 회수, 타입 해제, runtime, Registry).
struct Bench {
    Bench(Allocator& allocator, Scene& owner) noexcept
        : memory(allocator), scene(owner), registry(allocator, owner.types, {0x5356, 2}),
          access(registry.OwnerAccess()), runtime(allocator, registry, access), reason(allocator) {
    }

    ~Bench() noexcept {
        static_cast<void>(registry.Shutdown(access));
        static_cast<void>(runtime.UnregisterClasses());
    }

    bool Start() noexcept {
        for (uint32 index = 0; index < 2; ++index) {
            auto linked = runtime.AddModule(*scene.compiled.Module(index), reason);
            if (!linked) {
                return FailWith("link", reason.View());
            }

            modules[index] = linked.Value();
            if (auto registered = runtime.RegisterClasses(*linked.Value(), reason); !registered) {
                return FailWith("register", reason.View());
            }
        }

        return true;
    }

    // type 클래스 객체의 수명 통로를 부른다(생성 묶음).
    Result<ExternalLifecycleOutcome> Run(TypeId type, ObjectHandle object,
                                         ExternalLifecycleHook hook) noexcept {
        auto lease = scene.types.Acquire(type);
        if (!lease || lease.Value().Ops().externalInstance.lifecycle == nullptr) {
            return Result<ExternalLifecycleOutcome>::Failure(ErrorCode::Unsupported);
        }

        ExternalLifecycleCall call;
        call.hook = hook;
        call.frameIndex = 1;
        call.spawning = true;
        call.fresh = hook == ExternalLifecycleHook::Awake;
        const RuntimeExternalInstanceOps& ops = lease.Value().Ops().externalInstance;
        return ops.lifecycle(ops, object, call);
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

    Result<void> Write(ObjectHandle object, Guid id, FieldValue& value) noexcept {
        const PathStep step{id};
        return PathWrite(registry, access, object, PropertyPath{Span<const PathStep>(&step, 1)},
                         value);
    }

    Allocator& memory;
    Scene& scene;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
    const sparks::VmLinkedModule* modules[2] = {};
};

bool Outcome(const Result<ExternalLifecycleOutcome>& result,
             ExternalLifecycleOutcome expected) noexcept {
    if (!result) {
        return FailWith("lifecycle", ErrorCodeName(result.Error()));
    }

    return result.Value() == expected;
}

// type 객체를 만들어 Awake를 부르고 Trace를 돌려준다(실패는 -1).
int64 AwakeTrace(Bench& bench, TypeId type) noexcept {
    auto made = bench.registry.NewObject<MathTarget>(bench.access, type, {}, {});
    if (!made) {
        return -1;
    }

    const ObjectHandle handle = made.Value().Handle();
    if (!Outcome(bench.Run(type, handle, ExternalLifecycleHook::Awake),
                 ExternalLifecycleOutcome::Done)) {
        return -1;
    }

    auto trace = bench.ReadInt(handle, TraceId);
    return trace ? trace.Value() : -1;
}

} // namespace

// 파생 선택: 같은 모듈 파생(Near), 다른 모듈 파생(Leaf — Step은 base 호출을 더한다, Score는
// interface 호출의 재정의), 물려받은 구현(Plain), 기반 자신(Root).
TEST(ScriptVirtualCall_SelectsDerived) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare(false));
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    CHECK(AwakeTrace(bench, RootType) == 101);
    CHECK(AwakeTrace(bench, NearType) == 2101);
    CHECK(AwakeTrace(bench, LeafType) == 1105);
    CHECK(AwakeTrace(bench, PlainType) == 101);
}

// 표에 없는 이름: 수신자 사슬 어디에도 없는 메서드는 원인 로그(클래스·메서드) 뒤 계약 위반이라
// Awake가 Faulted다.
TEST(ScriptVirtualCall_UnknownMethodFaults) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare(true));
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    auto made = bench.registry.NewObject<MathTarget>(bench.access, LeafType, {}, {});
    REQUIRE(made);
    CHECK(Outcome(bench.Run(LeafType, made.Value().Handle(), ExternalLifecycleHook::Awake),
                  ExternalLifecycleOutcome::Faulted));
    logs.Pump();
    CHECK(CapturedScriptLogs.Contains("has no method Missing"));
    CHECK(CapturedScriptLogs.Contains("Leaf"));
}

// instance 없는 수신자: Awake fault로 instance를 뗀 객체(살아 있음)를 다른 객체가 가상 호출하면
// 원인 로그 뒤 계약 위반이다. 살아 있는 Peer의 호출은 그 클래스 재정의로 간다.
TEST(ScriptVirtualCall_DetachedReceiverFaults) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare(false));
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    auto live = bench.registry.NewObject<MathTarget>(bench.access, NearType, {}, {});
    auto broken = bench.registry.NewObject<MathTarget>(bench.access, LeafType, {}, {});
    auto first = bench.registry.NewObject<MathTarget>(bench.access, RootType, {}, {});
    auto second = bench.registry.NewObject<MathTarget>(bench.access, RootType, {}, {});
    REQUIRE(live);
    REQUIRE(broken);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(Outcome(bench.Run(NearType, live.Value().Handle(), ExternalLifecycleHook::Awake),
                  ExternalLifecycleOutcome::Done));
    FieldValue flag(allocator);
    flag.kind = ValueKind::Bool;
    flag.boolean = true;
    REQUIRE(bench.Write(broken.Value().Handle(), FailAwakeId, flag));
    CHECK(Outcome(bench.Run(LeafType, broken.Value().Handle(), ExternalLifecycleHook::Awake),
                  ExternalLifecycleOutcome::Faulted));

    // first는 살아 있는 Near, second는 뗀 Leaf를 Peer로 둔다.
    const ObjectHandle callers[] = {first.Value().Handle(), second.Value().Handle()};
    const ObjectHandle peers[] = {live.Value().Handle(), broken.Value().Handle()};
    for (usize index = 0; index < 2; ++index) {
        CHECK(Outcome(bench.Run(RootType, callers[index], ExternalLifecycleHook::Awake),
                      ExternalLifecycleOutcome::Done));
        FieldValue peer(allocator);
        peer.kind = ValueKind::WeakObjectReference; // Sparks 객체 필드는 약한 참조다
        peer.reference = peers[index];
        REQUIRE(bench.Write(callers[index], PeerId, peer));
    }

    CHECK(Outcome(bench.Run(RootType, callers[0], ExternalLifecycleHook::Enable),
                  ExternalLifecycleOutcome::Done));
    auto trace = bench.ReadInt(callers[0], TraceId);
    REQUIRE(trace);
    CHECK(trace.Value() == 22);
    CHECK(Outcome(bench.Run(RootType, callers[1], ExternalLifecycleHook::Enable),
                  ExternalLifecycleOutcome::Faulted));
    logs.Pump();
    CHECK(CapturedScriptLogs.Contains("without a Sparks class instance"));
}

// async 가상 호출: Root.Drive의 `await Settle()`은 수신자(Leaf)의 async 재정의로 가서 정지하고,
// 다음 프레임에 그 재정의가 이어 돈다(Leaf +7 — Root는 +1).
TEST(ScriptVirtualCall_AsyncOverrideSuspends) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare(false));
    Bench bench(allocator, scene);
    REQUIRE(bench.Start());
    auto made = bench.registry.NewObject<MathTarget>(bench.access, LeafType, {}, {});
    REQUIRE(made);
    const ObjectHandle handle = made.Value().Handle();
    REQUIRE(Outcome(bench.Run(LeafType, handle, ExternalLifecycleHook::Awake),
                    ExternalLifecycleOutcome::Done));
    auto vm = bench.runtime.Host().ToVm(handle);
    REQUIRE(vm);
    const uint32 instance = bench.runtime.Session().Find(vm.Value());
    auto called = bench.runtime.Session().Call(
        instance, *bench.modules[0], FunctionNamed(bench.modules[0]->Module(), "Root.Drive"),
        Span<const uint64>(), Span<const uint64>(), Span<sparks::VmBuffer* const>());
    REQUIRE(called);
    CHECK(called.Value().outcome == sparks::VmOutcome::Suspended);
    bench.runtime.FlushFieldWrites();
    auto before = bench.ReadInt(handle, TraceId);
    REQUIRE(before);
    CHECK(before.Value() == 1105);
    REQUIRE(bench.runtime.Advance(Frame, Frame));
    bench.runtime.FlushFieldWrites();
    auto after = bench.ReadInt(handle, TraceId);
    REQUIRE(after);
    CHECK(after.Value() == 1112);
}

} // namespace script_virtual_call_tests_file
