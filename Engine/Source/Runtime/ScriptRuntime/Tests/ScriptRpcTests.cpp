#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/RpcSend.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// 자기 기기에서 도는 Sparks RPC의 엔진 쪽 시험이다(Docs/Design/ScriptRuntime/58-Rpc.ko.md): World
// 역할과 대상마다의 갈래, 버린 호출의 알림, 본문이 도는 동안의 엔진 문맥, 시작을 기다리는 호출,
// Start를 부르기 직전의 알림, RPC 선언만 바꾼 reload의 새 revision을 본다. 큐와 대기의 규칙은
// SparksRpcTests가 VM만으로 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::MathTarget;
namespace script_rpc_tests_file {

namespace {

constexpr usize SchemaBytes = 1024;
constexpr usize ProgramBytes = 4096;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{MathTarget}, "kind": "object", "scriptExtensible": true, "fields": [] }
] })";

// Trace에는 돈 본문이 자기 숫자를 더한다.
constexpr StringView Program = R"(struct Load {
    var Weight: int = 0;
}

open class Probe : Actor {
    var Trace: int = 0;
    var Network: bool = false;

    open fn Allowed(value: int): bool {
        return value > 0;
    }

    fn Always(value: int): bool {
        return value > -1000;
    }

    @rpc(Server, Reliable, RateLimit: 5, Burst: 10, Validate: Allowed)
    open fn Up(value: int) {
        Trace += value;
        Network = FromNetwork;
    }

    @rpc(AllClients, SkipOwner) fn Down(load: Load) {
        Trace += load.Weight;
    }

    @rpc(OwnerClient) fn Own() {
        Trace += 100;
    }

    @rpc(Server) fn Roll() {
        Trace += Random.Int(1000, 1001);
    }

    on Start() {
        Trace += 7;
    }

    on Tick() {
        Server.Up(1);
        AllClients.Down(Load(Weight: 10));
        OwnerClient.Own();
    }

    on LateTick() {
        Server.Roll();
    }
}

class Heir : Probe {
    override fn Up(value: int) {
        Trace += value * 2;
    }
}
)";

constexpr TypeId ProbeType{0, 0xc01};
constexpr Guid TraceId{0, 0xc11};
constexpr Guid NetworkId{0, 0xc12};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Probe", "id": "00000000000000000000000000000c01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Heir", "id": "00000000000000000000000000000c02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Load", "id": "00000000000000000000000000000c03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.Trace", "id": "00000000000000000000000000000c11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.Network", "id": "00000000000000000000000000000c12", "aliases": [], "retired": false }
] })json";

// 타입 등록과 schema 글자다(컴파일한 것보다 오래 산다).
struct Stage {
    explicit Stage(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator) {
        ready = generated::ReflectionTestFixtures::RegisterModuleTypes(registration) &&
                ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema);
    }

    ~Stage() noexcept {
        static_cast<void>(registration.Unregister());
        static_cast<void>(types.Shutdown());
    }

    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
    bool ready = false;
};

// program 하나를 컴파일한 것이다(Bench보다 오래 산다).
struct Code {
    Code(Allocator& allocator, const Stage& stage, StringView program) noexcept
        : compiled(allocator),
          module(compiled.Build(stage.schema.View(), program, "Main.spark", Manifest)) {
        if (module == nullptr) {
            static_cast<void>(FailWith("compile", compiled.FirstDiagnostic()));
        }
    }

    Compiled compiled;
    const sparks::BytecodeModule* module;
};

struct Bench {
    Bench(Allocator& allocator, Stage& owner) noexcept
        : memory(allocator), registry(allocator, owner.types, {0x5250, 1}),
          access(registry.OwnerAccess()), runtime(allocator, registry, access), reason(allocator) {
        const Result<TypeLease> found = owner.types.Acquire(TypeIdOf<MathTarget>());
        CHECK(found);
        types = &owner.types;
    }

    ~Bench() noexcept {
        runtime.Host().SetStartWaitQuery(nullptr, nullptr);
        runtime.Host().SetRandomSeedQuery(nullptr, nullptr);
        roots.Clear();
        static_cast<void>(registry.Shutdown(access));
        static_cast<void>(runtime.UnregisterClasses());
    }

    Bench(const Bench&) = delete;
    Bench& operator=(const Bench&) = delete;

    bool Start(const Code& code) noexcept {
        if (code.module == nullptr) {
            return false;
        }

        auto linked = runtime.AddModule(*code.module, reason);
        return (linked && runtime.RegisterClasses(*linked.Value(), reason)) ||
               FailWith("register", reason.View());
    }

    // 새 revision이 된 클래스 수다(실패면 ~0).
    uint32 Reload(const Code& code) noexcept {
        reason.Clear();
        auto report =
            runtime.ReloadModules(Span<const sparks::BytecodeModule* const>(&code.module, 1),
                                  sparks::VmReloadExecutions::Cancel, reason);
        if (!report) {
            static_cast<void>(FailWith("reload", reason.View()));
            return NumericLimits<uint32>::Max();
        }

        return report.Value().typeRevisions;
    }

    // Awake와 Enable을 마친 Probe다(실패면 빈 handle).
    ObjectHandle Spawn() noexcept {
        auto made = registry.NewObject<MathTarget>(access, ProbeType, {}, {});
        if (!made) {
            return ObjectHandle{};
        }

        const ObjectHandle object = made.Value().Handle();
        if (!roots.TryPushBack(Move(made.Value())) ||
            !Run(object, ExternalLifecycleHook::Awake, true) ||
            !Run(object, ExternalLifecycleHook::Enable, true)) {
            return ObjectHandle{};
        }

        return object;
    }

    bool Run(ObjectHandle object, ExternalLifecycleHook hook, bool spawning = false,
             bool paused = false) noexcept {
        auto lease = types->Acquire(ProbeType);
        if (!lease) {
            return false;
        }

        ExternalLifecycleCall call;
        call.hook = hook;
        call.frameIndex = ++frame;
        call.spawning = spawning;
        call.fresh = spawning && hook == ExternalLifecycleHook::Awake;
        call.paused = paused;
        const RuntimeExternalInstanceOps& ops = lease.Value().Ops().externalInstance;
        auto ran = ops.lifecycle(ops, object, call);
        return ran && ran.Value() == (paused ? ExternalLifecycleOutcome::Pending
                                             : ExternalLifecycleOutcome::Done);
    }

    // 읽지 못하면 실패 기록을 남기고 0이다.
    int64 Read(ObjectHandle object, Guid field) noexcept {
        FieldValue value(memory);
        const PathStep step{field};
        if (auto read = PathRead(registry, access, object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            static_cast<void>(FailWith("read", ErrorCodeName(read.Error())));
            return 0;
        }

        return value.kind == ValueKind::Bool ? (value.boolean ? 1 : 0) : value.signedInteger;
    }

    int64 Trace(ObjectHandle object) noexcept {
        return Read(object, TraceId);
    }

    Allocator& memory;
    TypeRegistry* types = nullptr;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
    Array<RootRef<MathTarget>> roots{memory};
    uint64 frame = 0;
};

// 범주 `Sparks`의 기록 수와 마지막 메시지다.
class RpcLogCapture final : public RuntimeLogSink {
public:
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category != "Sparks") {
            return Result<void>::Success();
        }

        ++count;
        FixedStringBuilder text(Span<char>(last, TextBytes));
        text.Append(event.message);
        return Result<void>::Success();
    }

    uint32 count = 0;
    char last[TextBytes]{};
};

struct RpcLogs {
    RpcLogs() noexcept : logs(allocator, ManualScriptLogs::MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            static_cast<void>(reset.Start());
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    // 지금까지 온 기록 수다.
    uint32 Count() noexcept {
        static_cast<void>(logs.Pump());
        return capture.count;
    }

    SystemAllocator allocator;
    RpcLogCapture capture;
    LogSystem logs;
};

// 글자 from을 to로 한 번 바꾼 program이다.
bool Replaced(StringBuilderBase& out, StringView from, StringView to) noexcept {
    const usize at = Program.Find(from, StringComparison::CaseSensitive);
    if (at == StringView::NotFound) {
        return FailWith("replace", from);
    }

    const usize after = at + from.ByteCount();
    out.Append(Program.SliceBytes(0, at)).Append(to);
    out.Append(Program.SliceBytes(after, Program.ByteCount() - after));
    return !out.HasFailed();
}

} // namespace

// 세 World 역할과 세 대상의 아홉 칸이다(rp-D1). 여기서 돌지 않는 호출은 위치마다 한 번 알리고 수를
// 센다.
TEST(ScriptRpc_Routes) {
    struct Case {
        RpcWorldKind kind;
        int64 trace;
        uint32 dropped;
    };
    const Case cases[] = {
        {RpcWorldKind::Standalone, 111, 0},
        {RpcWorldKind::Server, 1, 2},
        {RpcWorldKind::Client, 0, 3},
    };
    for (const Case& entry : cases) {
        SystemAllocator allocator;
        Stage stage(allocator);
        REQUIRE(stage.ready);
        const Code code(allocator, stage, Program);
        Bench bench(allocator, stage);
        REQUIRE(bench.Start(code));
        REQUIRE(bench.registry.SetRpcWorld(bench.access, entry.kind, nullptr));
        const ObjectHandle object = bench.Spawn();
        RpcLogs logs;
        LogInstallScope installed(logs.logs);
        CHECK(bench.Run(object, ExternalLifecycleHook::Tick));
        CHECK(bench.Trace(object) == entry.trace);
        CHECK(bench.runtime.Session().DroppedRpcs() == entry.dropped);
        CHECK(logs.Count() == entry.dropped);
        CHECK(bench.Run(object, ExternalLifecycleHook::Tick));
        CHECK(bench.Trace(object) == entry.trace * 2);
        CHECK(bench.runtime.Session().DroppedRpcs() == uint64{entry.dropped} * 2);
        CHECK(logs.Count() == entry.dropped);
        if (entry.dropped != 0) {
            // 호출은 Main.spark의 세 문장이고 마지막이 Own이다.
            CHECK(StringView(logs.capture.last).StartsWith("RPC Probe.Own was dropped: it does "));
            CHECK(StringView(logs.capture.last).Contains("Main:"));
            CHECK(StringView(logs.capture.last).Contains("in Probe.on Tick)"));
        }
    }
}

// 본문이 도는 동안 엔진의 RPC 문맥이 있고, 끝나면 없다(rp-D9). 본문이 부르는 엔진 쪽은 Random이
// 처음 쓰일 때 묻는 seed로 본다.
TEST(ScriptRpc_OpensTheEngineContext) {
    struct Seen {
        ScriptRuntime* runtime;
        uint32 count = 0;
        ObjectRegistry* registry = nullptr;
        ObjectHandle object{};
        RpcTarget target = RpcTarget::AllClients;
        bool fromNetwork = true;
        uint64 tick = 1;
        RpcTime time{};
        ErrorCode nested = ErrorCode::None;
    };
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    const Code code(allocator, stage, Program);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(code));
    const ObjectHandle object = bench.Spawn();
    Seen seen{&bench.runtime};
    bench.runtime.Host().SetRandomSeedQuery(
        [](void* context, ObjectHandle) noexcept -> uint64 {
            Seen& out = *static_cast<Seen*>(context);
            ++out.count;
            if (const detail::RpcCall* const call = detail::RpcScope::Current()) {
                out.registry = call->registry;
                out.object = call->object;
                out.target = call->target;
                out.fromNetwork = call->fromNetwork;
                out.tick = call->serverTick;
                out.time = call->time;
            }

            // 스크립트가 도는 동안에는 기다리던 호출을 돌릴 수 없다.
            out.nested = out.runtime->RunWaitingRpcs().Error();
            return 5;
        },
        &seen);
    CHECK(bench.Run(object, ExternalLifecycleHook::LateTick));
    CHECK(bench.Trace(object) >= 1000);
    CHECK(seen.count == 1);
    CHECK(seen.registry == &bench.registry);
    CHECK(seen.object == object);
    CHECK(seen.target == RpcTarget::Server);
    CHECK(!seen.fromNetwork);
    CHECK((seen.tick == 0 && seen.time == RpcTime{}));
    CHECK(seen.nested == ErrorCode::WrongContext);
    CHECK(detail::RpcScope::Current() == nullptr);

    // 세션이 있으면 지금 tick에 부른 것이다.
    class TickSink final : public NetRpcSink {
    public:
        RpcRoute Route(ObjectHandle, uint32) noexcept override {
            return RpcRoute::Local;
        }

        void Submit(ObjectHandle, uint32, Span<const void* const>) noexcept override {
        }

        void Fail(ObjectHandle, uint32, ErrorCode) noexcept override {
        }

        uint64 ServerTick() const noexcept override {
            return 77;
        }
    };
    TickSink sink;
    REQUIRE(bench.registry.SetNetRpcSink(bench.access, &sink));
    CHECK(bench.Run(object, ExternalLifecycleHook::LateTick));
    REQUIRE(bench.registry.SetNetRpcSink(bench.access, nullptr));
    CHECK((seen.count == 2 && seen.tick == 77 && seen.time == RpcTime::At(77)));
}

// FromNetwork는 엔진 문맥의 값이다(rp-D10). 여기서 부른 호출은 네트워크로 온 호출 안에서도 자기
// 문맥을 열어 거짓이다.
TEST(ScriptRpc_FromNetworkFollowsTheContext) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    const Code code(allocator, stage, Program);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(code));
    const ObjectHandle object = bench.Spawn();
    sparks::VmHost& host = bench.runtime.Host();
    CHECK(!host.IsRpcFromNetwork());
    detail::RpcCall call;
    call.registry = &bench.registry;
    call.object = object;
    call.fromNetwork = true;
    detail::RpcScope scope(call);
    CHECK(host.IsRpcFromNetwork());
    CHECK(bench.Run(object, ExternalLifecycleHook::Tick));
    CHECK(bench.Trace(object) == 111);
    CHECK(bench.Read(object, NetworkId) == 0);
    CHECK(host.IsRpcFromNetwork());
}

// 시작 전 객체의 호출은 RunWaitingRpcs가 돌린다(rp-D4·rp-D5). 같은 묶음의 다른 객체로 간 호출도
// 뒤에 선다.
TEST(ScriptRpc_WaitsForTheStart) {
    struct Waits {
        ObjectHandle object;
        ObjectHandle root;
        uint32 asked = 0;
    };
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    const Code code(allocator, stage, Program);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(code));
    const ObjectHandle early = bench.Spawn();
    const ObjectHandle ready = bench.Spawn();
    const ObjectHandle apart = bench.Spawn();
    Waits waits{early, early};
    bench.runtime.Host().SetStartWaitQuery(
        [](void* context, ObjectHandle object, ObjectHandle& root) noexcept {
            Waits& state = *static_cast<Waits*>(context);
            ++state.asked;
            root = state.root;
            return object == state.object;
        },
        &waits);
    CHECK(bench.runtime.RunWaitingRpcs());
    CHECK(waits.asked == 0);
    CHECK(bench.Run(early, ExternalLifecycleHook::Tick));
    CHECK(bench.Run(ready, ExternalLifecycleHook::Tick));
    waits.root = ObjectHandle{}; // 묶음을 답하지 않으면 자기만의 묶음이다
    CHECK(bench.Run(apart, ExternalLifecycleHook::Tick));
    CHECK(bench.Trace(early) == 0);
    CHECK(bench.Trace(ready) == 0);
    CHECK(bench.Trace(apart) == 111);
    CHECK(bench.runtime.Session().WaitingRpcCount() == 6);
    waits.root = early;
    REQUIRE(bench.runtime.RunWaitingRpcs());
    CHECK(bench.runtime.Session().WaitingRpcCount() == 6);
    waits.object = ObjectHandle{};
    REQUIRE(bench.runtime.RunWaitingRpcs());
    CHECK(bench.runtime.Session().WaitingRpcCount() == 0);
    CHECK(bench.Trace(early) == 111);
    CHECK(bench.Trace(ready) == 111);
}

// Start를 부르기 직전에 알린다(rp-D4). pause에 붙잡힌 Start는 실제로 부를 때이고, 알릴 때 hook은
// 아직 돌지 않았다.
TEST(ScriptRpc_TellsWhenTheStartBegins) {
    struct Begun {
        Bench* bench;
        uint32 count = 0;
        ObjectHandle object{};
        int64 trace = -1;
    };
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    const Code code(allocator, stage, Program);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(code));
    Begun begun{&bench};
    bench.runtime.SetStartBeginObserver(
        [](void* context, ObjectHandle object) noexcept {
            Begun& out = *static_cast<Begun*>(context);
            ++out.count;
            out.object = object;
            out.trace = out.bench->Trace(object);
        },
        &begun);
    const ObjectHandle first = bench.Spawn();
    CHECK(begun.count == 0);
    CHECK(bench.Run(first, ExternalLifecycleHook::Start));
    CHECK(begun.count == 1);
    CHECK(begun.object == first);
    CHECK(begun.trace == 0);
    CHECK(bench.Trace(first) == 7);

    const ObjectHandle held = bench.Spawn();
    CHECK(bench.Run(held, ExternalLifecycleHook::Start, false, true));
    CHECK(begun.count == 1);
    REQUIRE(bench.runtime.RunWantedStarts(true));
    CHECK(begun.count == 1);
    REQUIRE(bench.runtime.RunWantedStarts(false));
    CHECK(begun.count == 2);
    CHECK(begun.object == held);
    CHECK(begun.trace == 0);
    CHECK(bench.Trace(held) == 7);
    bench.runtime.SetStartBeginObserver(nullptr, nullptr);
}

// RPC 선언의 어느 하나만 바꿔도 그 클래스의 새 revision이다(rp-D12). 기반이 바뀌면 파생도 새
// revision이다.
TEST(ScriptRpc_ReloadFollowsTheDeclaration) {
    struct Change {
        StringView from;
        StringView to;
        uint32 revised;
        // 바꾼 Own을 부르는 문장이다.
        StringView call = "OwnerClient.Own();";
    };
    const Change changes[] = {
        {"@rpc(OwnerClient) fn Own", "@rpc(AllClients) fn Own", 2, "AllClients.Own();"},
        {"@rpc(OwnerClient) fn Own", "@rpc(OwnerClient, Reliable) fn Own", 2},
        {"@rpc(AllClients, SkipOwner)", "@rpc(AllClients)", 2},
        {"RateLimit: 5", "RateLimit: 6", 2},
        {"Burst: 10", "Burst: 11", 2},
        {", Validate: Allowed", "", 2},
        {"Validate: Allowed", "Validate: Always", 2},
        {"fn Own() {", "fn Own(extra: bool) {\n        if (extra) { Trace += 1; }", 2,
         "OwnerClient.Own(true);"},
        {"    @rpc(Server) fn Roll() {",
         "    @rpc(Server) fn More() {\n    }\n\n"
         "    @rpc(Server) fn Roll() {",
         2},
        // 배치가 달라진 struct를 인자로 받는다.
        {"var Weight: int = 0;", "var Weight: int = 0;\n    var Extra: bool = false;", 2},
        // 재정의를 없앤 것도 파생 클래스의 항목이 달라진 것이다.
        {"    override fn Up(value: int) {\n        Trace += value * 2;\n    }\n", "", 1},
        // 본문만 바꾼 것과 선언을 옮긴 것은 아니다.
        {"Trace += 100;", "Trace += 200;", 0},
        {"    @rpc(OwnerClient) fn Own() {\n        Trace += 100;\n    }\n\n"
         "    @rpc(Server) fn Roll() {\n        Trace += Random.Int(1000, 1001);\n    }\n",
         "    @rpc(Server) fn Roll() {\n        Trace += Random.Int(1000, 1001);\n    }\n\n"
         "    @rpc(OwnerClient) fn Own() {\n        Trace += 100;\n    }\n",
         0},
    };
    for (const Change& change : changes) {
        SystemAllocator allocator;
        Stage stage(allocator);
        REQUIRE(stage.ready);
        StringBuilder<ProgramBytes> text(allocator);
        REQUIRE(Replaced(text, change.from, change.to));
        StringBuilder<ProgramBytes> fitted(allocator);
        const StringView call = "OwnerClient.Own();";
        const usize at = text.View().Find(call, StringComparison::CaseSensitive);
        REQUIRE(at != StringView::NotFound);
        const usize after = at + call.ByteCount();
        fitted.Append(text.View().SliceBytes(0, at));
        fitted.Append(change.call);
        fitted.Append(text.View().SliceBytes(after, text.View().ByteCount() - after));
        const Code first(allocator, stage, Program);
        const Code again(allocator, stage, Program);
        const Code changed(allocator, stage, fitted.View());
        REQUIRE(first.module != nullptr && again.module != nullptr && changed.module != nullptr);
        CHECK(ScriptModuleRevisionChanged(*first.module, *changed.module));
        Bench bench(allocator, stage);
        REQUIRE(bench.Start(first));
        CHECK(bench.Reload(again) == 0);
        if (const uint32 revised = bench.Reload(changed); revised != change.revised) {
            StringBuilder<128> note(allocator);
            note.AppendFormat("{} new revisions instead of {}: ", revised, change.revised);
            note.Append(change.to);
            static_cast<void>(FailWith("revisions", note.View()));
        }
    }
}

} // namespace script_rpc_tests_file
