#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// 스크립트 `Log.*`를 엔진 로그로 보내는 시험이다(Docs/Design/ScriptRuntime/48-ScriptLog.ko.md
// 35.3절). VM: host OnScriptLog가 true면 실행 기록에 남지 않고 위치·수준·메시지가 host로 간다.
// false면 실행 기록에도 남는다. 실패한 Assert의 메시지는 Error이고 결과는 AssertFailed fault다.
// 엔진: ScriptHost가 범주 `Sparks`에 수준 그대로, 메시지는 인자로 남긴다.
// fault와 실행을 끝낸 `try` 실패(35.4절): 위치마다 한 번만 host에 알리고 다음부터는 수만 센다.
using namespace rocks;
using namespace rocks::sparks;
using namespace rocks::test::script_runtime;
using reflection_fixture::MathTarget;
namespace script_log_tests_file {

namespace {

constexpr uint32 MaxLogged = 16;
constexpr uint64 TypeBinding = 60;
constexpr uint64 SpeakerHandle = 2001;
constexpr usize SchemaBytes = 512;
constexpr usize TextBytes = 256;
constexpr usize ExpectedBytes = 256;
constexpr usize ReasonBytes = 256;
// 엔진 시험의 원문 파일과, 렌더 메시지의 `Module`(bytecode 모듈 경로 — 확장자 없는 모듈 이름)이다.
constexpr StringView EngineFile = "Main.spark";
constexpr StringView EnginePath = "Main";

// 각 `Log.*` 줄의 원문 위치다(아래 Program — 1부터, 8칸 들여쓰기 뒤 `Log`).
constexpr uint32 InfoLine = 3;
constexpr uint32 WarningLine = 4;
constexpr uint32 ErrorLine = 5;
constexpr uint32 DebugLine = 6;
constexpr uint32 AssertLine = 9;
constexpr uint32 DivideLine = 12;
constexpr uint32 TryLine = 15;
constexpr uint32 CallColumn = 9;
// `_ = ` 뒤의 식이다.
constexpr uint32 DiscardedColumn = 13;
// 같은 위치를 되풀이하는 수다(격리되는 세 번째 fault 앞에서 멈춘다).
constexpr uint32 Repeats = 2;

constexpr StringView SessionSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": "53534c47000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] }
] })";

constexpr StringView Program = R"(class Speaker : Actor {
    fn Say() {
        Log.Info("hello");
        Log.Warning("careful {x}");
        Log.Error("bad");
        Log.Debug("detail");
    }
    fn Check(ok: bool) {
        Assert(ok, "must hold");
    }
    fn Divide(by: int) {
        _ = Math.Div(10, by);
    }
    fn Stop(ok: bool) {
        _ = try Half(ok);
    }
}

fn Half(ok: bool): Result<int> {
    if (!ok) {
        return Error.LoadFailed;
    }
    return 1;
}

fn FaultInit(owner: Actor?) {
    Assert(owner == null && owner != null, "capture assert");
}

fn TryInit(owner: Actor?) {
    _ = try Half(owner != null);
}
)";

// host가 받은 기록 하나다.
struct Received {
    VmLogSite site;
    VmLogLevel level = VmLogLevel::Info;
    char message[TextBytes]{};
};

// 타입만 묶고 OnScriptLog를 적는 host다(take가 돌려줄 값).
class LogHost final : public VmHost {
public:
    Result<VmHostBinding> Bind(const VmBindRequest& request,
                               StringBuilderBase& reason) noexcept override {
        VmHostBinding binding;
        if (request.kind == BytecodeRefKind::Type) {
            binding.id = TypeBinding;
            return Result<VmHostBinding>::Success(binding);
        }

        reason.AppendFormat("'{}' is not bound by the log host", request.name);
        return Result<VmHostBinding>::Failure(ErrorCode::Unsupported);
    }

    bool IsAlive(uint64 handle) noexcept override {
        return handle != 0;
    }

    void ReleaseHeld(uint64) noexcept override {
    }

    LoadState WatchLoad(uint64, bool, VmLoadOutcome&) noexcept override {
        return LoadState::NotRequest;
    }

    VmFaultKind GetContext(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind GetField(VmHostCall&, uint64) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind SetField(VmHostCall&, uint64) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind CallNative(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind MakeLiteral(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    bool OnScriptLog(const VmLogSite& site, VmLogLevel level,
                     StringView message) noexcept override {
        if (count == MaxLogged) {
            ++overflow;
            return take;
        }

        Received& out = received[count++];
        out.site = site;
        out.level = level;
        const usize bytes =
            message.ByteCount() < TextBytes - 1 ? message.ByteCount() : TextBytes - 1;
        memcpy(out.message, message.Data(), bytes);
        out.message[bytes] = 0;
        return take;
    }

    void OnFault(const VmFault& fault, uint64 instance) noexcept override {
        ++faults;
        lastFault = fault;
        lastFaultInstance = instance;
    }

    void OnTryFailed(const VmFailedTrySite& site) noexcept override {
        ++tries;
        lastTry = site;
    }

    bool take = true;
    uint32 faults = 0;
    VmFault lastFault;
    uint64 lastFaultInstance = 0;
    uint32 tries = 0;
    VmFailedTrySite lastTry;
    Received received[MaxLogged];
    uint32 count = 0;
    uint32 overflow = 0;
};

struct SessionScene {
    explicit SessionScene(Allocator& allocator) noexcept
        : compiled(allocator), linked(allocator), session(allocator, &host) {
    }

    ~SessionScene() {
        session.DetachAll();
    }

    bool Build(Allocator& allocator) noexcept {
        module = compiled.Build(SessionSchema, Program);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        StringBuilder<ReasonBytes> reason(allocator);
        if (!LinkModule(*module, &host, linked, reason)) {
            return FailWith("link", reason.View());
        }

        if (!session.AddModule(linked)) {
            return FailWith("add", "module");
        }

        VmCallResult init;
        auto created =
            session.CreateInstance(SpeakerHandle, linked, ClassNamed(*module, "Speaker"), init);
        if (!created) {
            return FailWith("create", ErrorCodeName(created.Error()));
        }

        instance = created.Value();
        return true;
    }

    Result<VmCallResult> Run(StringView name, Span<const uint64> scalars) noexcept {
        return session.Call(instance, linked, FunctionNamed(*module, name), scalars,
                            Span<const uint64>(), Span<VmBuffer* const>());
    }

    Compiled compiled;
    LogHost host;
    VmLinkedModule linked;
    VmSession session;
    const BytecodeModule* module = nullptr;
    uint32 instance = NoBytecodeIndex;
};

// host가 받은 index번 기록이 수준·메시지·줄·함수·instance와 맞는지다.
bool Matches(const SessionScene& scene, uint32 index, VmLogLevel level, StringView message,
             uint32 line, StringView function) noexcept {
    const Received& got = scene.host.received[index];
    return got.level == level && StringView(got.message) == message &&
           got.site.module == &scene.linked &&
           got.site.function == FunctionNamed(*scene.module, function) &&
           got.site.address != NoBytecodeIndex && got.site.location.line == line &&
           got.site.location.column == CallColumn && got.site.instance == SpeakerHandle;
}

// 범주 `Sparks` 기록을 수준·렌더 메시지·`Message` 속성과 함께 복사하는 sink다.
class SparksLogCapture final : public RuntimeLogSink {
public:
    struct Record {
        LogLevel level = LogLevel::Info;
        char rendered[TextBytes]{};
        char message[TextBytes]{};
    };

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category != "Sparks") {
            return Result<void>::Success();
        }

        if (count == MaxLogged) {
            ++overflow;
            return Result<void>::Success();
        }

        Record& out = records[count++];
        out.level = event.level;
        Copy(event.message, out.rendered);
        for (const LogProperty& property : event.properties) {
            if (property.name == "Message") {
                Copy(property.text, out.message);
            }
        }

        return Result<void>::Success();
    }

    static void Copy(StringView text, char (&out)[TextBytes]) noexcept {
        const usize bytes = text.ByteCount() < TextBytes - 1 ? text.ByteCount() : TextBytes - 1;
        memcpy(out, text.Data(), bytes);
        out[bytes] = 0;
    }

    Record records[MaxLogged];
    uint32 count = 0;
    uint32 overflow = 0;
};

// 엔진 범주를 받는 Manual LogSystem이다(ManualScriptLogs와 같은 설치 — 앞 시험의 버린 기록 알림은
// 버리는 설치 하나로 먼저 소비한다).
struct ManualSparksLogs {
    ManualSparksLogs() noexcept : logs(allocator, ManualScriptLogs::MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    void Pump() noexcept {
        (void)logs.Pump();
    }

    SystemAllocator allocator;
    SparksLogCapture capture;
    LogSystem logs;
};

constexpr StringView EngineSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{MathTarget}, "kind": "object", "scriptExtensible": true },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] }
] })";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Speaker", "id": "000000000000000000000000000007e0", "aliases": [], "retired": false }
] })json";

constexpr TypeId SpeakerType{0, 0x7e0};

struct Bench {
    explicit Bench(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator), compiled(allocator),
          registry(allocator, types, {0x534c, 1}), access(registry.OwnerAccess()),
          runtime(allocator, registry, access), reason(allocator) {
    }

    bool Start() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration) ||
            !ExpandSchema(types, Span<const NamedTypeId>(), EngineSchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, EngineFile, Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        auto added = runtime.AddModule(*module, reason);
        if (!added) {
            return FailWith("link", reason.View());
        }

        linked = added.Value();
        return runtime.RegisterClasses(*linked, reason) || FailWith("register", reason.View());
    }

    // Awake까지 마친 Speaker의 function을 scalars로 부르고 결과를 돌려준다.
    Result<VmCallResult> Run(StringView function, Span<const uint64> scalars) noexcept {
        auto made = registry.NewObject<MathTarget>(access, SpeakerType, {}, {});
        if (!made) {
            FailWith("make", ErrorCodeName(made.Error()));
            return Result<VmCallResult>::Failure(made.Error());
        }

        auto lease = types.Acquire(SpeakerType);
        if (!lease) {
            FailWith("lease", ErrorCodeName(lease.Error()));
            return Result<VmCallResult>::Failure(lease.Error());
        }

        const ObjectHandle handle = made.Value().Handle();
        last = handle;
        const RuntimeExternalInstanceOps& ops = lease.Value().Ops().externalInstance;
        ExternalLifecycleCall call;
        call.hook = ExternalLifecycleHook::Awake;
        call.frameIndex = 1;
        call.spawning = true;
        call.fresh = true;
        auto awake = ops.lifecycle(ops, handle, call);
        if (!awake || awake.Value() != ExternalLifecycleOutcome::Done) {
            FailWith("awake", "not done");
            return Result<VmCallResult>::Failure(ErrorCode::DependencyFailed);
        }

        const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
        return runtime.Session().Call(instance, *linked, FunctionNamed(*module, function), scalars,
                                      Span<const uint64>(), Span<VmBuffer* const>());
    }

    bool Say() noexcept {
        auto said = Run("Speaker.Say", Span<const uint64>());
        return (said && said.Value().outcome == VmOutcome::Returned) ||
               FailWith("say", said ? StringView("not returned") : ErrorCodeName(said.Error()));
    }

    // 기대 렌더 메시지 `"<메시지> (<모듈 경로>:<줄>:<열> in Speaker.Say)"`다(경로는 리터럴 — 빈
    // 경로가 빈 기대값과 맞아 통과하지 않게).
    static void Expected(StringView message, uint32 line, StringBuilderBase& out) noexcept {
        out.Clear();
        out.AppendFormat("{} ({}:{}:{} in Speaker.Say)", message, EnginePath, line, CallColumn);
    }

    bool Finish() noexcept {
        return registry.Shutdown(access) && runtime.UnregisterClasses();
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const BytecodeModule* module = nullptr;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<ReasonBytes> reason;
    const VmLinkedModule* linked = nullptr;
    // 마지막 Run이 만든 Speaker다.
    ObjectHandle last;
};

} // namespace

// host가 받으면(true) 실행 기록이 비고 기록 넷이 위치와 함께 순서대로 host에 간다. 메시지의 `{x}`는
// 그대로다(lg-D1·lg-D2).
TEST(ScriptLog_HostTakesMessages) {
    SystemAllocator allocator;
    SessionScene scene(allocator);
    REQUIRE(scene.Build(allocator));
    auto said = scene.Run("Speaker.Say", Span<const uint64>());
    REQUIRE(said);
    CHECK(said.Value().outcome == VmOutcome::Returned);
    REQUIRE(scene.host.count == 4);
    CHECK(Matches(scene, 0, VmLogLevel::Info, "hello", InfoLine, "Speaker.Say"));
    CHECK(Matches(scene, 1, VmLogLevel::Warning, "careful {x}", WarningLine, "Speaker.Say"));
    CHECK(Matches(scene, 2, VmLogLevel::Error, "bad", ErrorLine, "Speaker.Say"));
    CHECK(Matches(scene, 3, VmLogLevel::Debug, "detail", DebugLine, "Speaker.Say"));
    CHECK(scene.session.Execution().LogCount() == 0);
    CHECK(scene.session.Execution().DroppedLogs() == 0);
    CHECK(scene.host.overflow == 0);
}

// host가 받지 않으면(false — 기본 구현과 같다) host가 본 뒤에도 실행 기록에 남는다(lg-D1).
TEST(ScriptLog_HostDeclinesKeepsExecutionRecord) {
    SystemAllocator allocator;
    SessionScene scene(allocator);
    REQUIRE(scene.Build(allocator));
    scene.host.take = false;
    auto said = scene.Run("Speaker.Say", Span<const uint64>());
    REQUIRE(said);
    CHECK(said.Value().outcome == VmOutcome::Returned);
    CHECK(scene.host.count == 4);
    const VmExecution& execution = scene.session.Execution();
    REQUIRE(execution.LogCount() == 4);
    CHECK(execution.LogLevel(0) == VmLogLevel::Info);
    CHECK(execution.LogMessage(0) == "hello");
    CHECK(execution.LogLevel(1) == VmLogLevel::Warning);
    CHECK(execution.LogMessage(1) == "careful {x}");
    CHECK(execution.LogLevel(2) == VmLogLevel::Error);
    CHECK(execution.LogMessage(2) == "bad");
    CHECK(execution.LogLevel(3) == VmLogLevel::Debug);
    CHECK(execution.LogMessage(3) == "detail");
}

// 실패한 Assert의 메시지는 Error 하나로 host에 가고 결과는 AssertFailed다. 참이면 아무것도 없다
// (lg-D4).
TEST(ScriptLog_AssertMessageIsError) {
    SystemAllocator allocator;
    SessionScene scene(allocator);
    REQUIRE(scene.Build(allocator));
    const uint64 holds = 1;
    auto passed = scene.Run("Speaker.Check", Span<const uint64>(&holds, 1));
    REQUIRE(passed);
    CHECK(passed.Value().outcome == VmOutcome::Returned);
    CHECK(scene.host.count == 0);

    const uint64 fails = 0;
    auto failed = scene.Run("Speaker.Check", Span<const uint64>(&fails, 1));
    REQUIRE(failed);
    CHECK(failed.Value().outcome == VmOutcome::Faulted);
    CHECK(failed.Value().fault.kind == VmFaultKind::AssertFailed);
    REQUIRE(scene.host.count == 1);
    CHECK(Matches(scene, 0, VmLogLevel::Error, "must hold", AssertLine, "Speaker.Check"));
    CHECK(scene.session.Execution().LogCount() == 0);
}

// 초기값 캡처 중 실패한 Assert는 host를 부르지 않고 실행 기록에만 남는다(33장 캡처 중 host 호출
// 금지 — lg-D5). 캡처 결과는 NeedsInit이다.
TEST(ScriptLog_CaptureAssertStaysInExecution) {
    SystemAllocator allocator;
    SessionScene scene(allocator);
    REQUIRE(scene.Build(allocator));
    const uint32 speaker = ClassNamed(*scene.module, "Speaker");
    auto& classes = const_cast<BytecodeModule*>(scene.module)->classes;
    classes[speaker].initializer = FunctionNamed(*scene.module, "FaultInit");
    VmInitialValues values(allocator);
    auto captured = scene.session.CaptureInitialValues(scene.linked, speaker, values);
    REQUIRE(captured);
    CHECK(captured.Value() == VmCaptureOutcome::NeedsInit);
    CHECK(scene.host.count == 0);
    const VmExecution& execution = scene.session.Execution();
    REQUIRE(execution.LogCount() == 1);
    CHECK(execution.LogLevel(0) == VmLogLevel::Error);
    CHECK(execution.LogMessage(0) == "capture assert");
}

// fault는 위치·종류마다 한 번만 host에 알린다. 다음 fault는 수만 늘고, 다른 위치는 새로 알린다
// (lg-D6).
TEST(ScriptLog_FaultReportedOncePerSite) {
    SystemAllocator allocator;
    SessionScene scene(allocator);
    REQUIRE(scene.Build(allocator));
    const uint64 two = 2;
    auto passed = scene.Run("Speaker.Divide", Span<const uint64>(&two, 1));
    REQUIRE(passed);
    CHECK(passed.Value().outcome == VmOutcome::Returned);
    CHECK(scene.host.faults == 0);

    const uint64 zero = 0;
    for (uint32 round = 0; round < Repeats; ++round) {
        auto failed = scene.Run("Speaker.Divide", Span<const uint64>(&zero, 1));
        REQUIRE(failed);
        CHECK(failed.Value().outcome == VmOutcome::Faulted);
    }

    CHECK(scene.host.faults == 1);
    CHECK(scene.host.lastFault.kind == VmFaultKind::DivideByZero);
    CHECK(scene.host.lastFault.module == &scene.linked);
    CHECK(scene.host.lastFault.function == FunctionNamed(*scene.module, "Speaker.Divide"));
    CHECK(scene.host.lastFault.location.line == DivideLine);
    CHECK(scene.host.lastFault.location.column == DiscardedColumn);
    CHECK(scene.host.lastFaultInstance == SpeakerHandle);
    REQUIRE(scene.session.Faults().Size() == 1);
    CHECK(scene.session.Faults()[0].count == Repeats);

    auto asserted = scene.Run("Speaker.Check", Span<const uint64>(&zero, 1));
    REQUIRE(asserted);
    CHECK(asserted.Value().outcome == VmOutcome::Faulted);
    CHECK(scene.host.faults == 2);
    CHECK(scene.host.lastFault.kind == VmFaultKind::AssertFailed);
    CHECK(scene.host.tries == 0);
}

// 실행을 끝낸 `try` 실패는 위치마다 한 번만 host에 알린다. fault가 아니라 격리도 하지 않는다
// (lg-D7).
TEST(ScriptLog_FailedTryReportedOncePerSite) {
    // 격리되는 fault 수보다 많이 되풀이한다.
    constexpr uint32 Failures = VmSession::IsolationFaults + 1;
    SystemAllocator allocator;
    SessionScene scene(allocator);
    REQUIRE(scene.Build(allocator));
    const uint64 holds = 1;
    auto passed = scene.Run("Speaker.Stop", Span<const uint64>(&holds, 1));
    REQUIRE(passed);
    CHECK(passed.Value().outcome == VmOutcome::Returned);
    CHECK(scene.host.tries == 0);
    CHECK(scene.session.FailedTrySites().IsEmpty());

    const uint64 fails = 0;
    const uint64 errorCode = static_cast<uint64>(VmScriptError::LoadFailed) + 1;
    for (uint32 round = 0; round < Failures; ++round) {
        auto ended = scene.Run("Speaker.Stop", Span<const uint64>(&fails, 1));
        REQUIRE(ended);
        CHECK(ended.Value().outcome == VmOutcome::Ended);
        CHECK(ended.Value().errorCode == errorCode);
    }

    CHECK(scene.host.tries == 1);
    const VmFailedTrySite& site = scene.host.lastTry;
    CHECK(site.module == &scene.linked);
    CHECK(site.function == FunctionNamed(*scene.module, "Speaker.Stop"));
    CHECK(site.address != NoBytecodeIndex);
    CHECK(site.errorCode == errorCode);
    CHECK(site.location.line == TryLine);
    CHECK(site.location.column == DiscardedColumn);
    CHECK(site.instance == SpeakerHandle);
    CHECK(site.count == 1); // 알림은 첫 기록 때다
    REQUIRE(scene.session.FailedTrySites().Size() == 1);
    CHECK(scene.session.FailedTrySites()[0].count == Failures);
    CHECK(scene.host.faults == 0);
    CHECK(scene.session.Faults().IsEmpty());
    CHECK(scene.session.StateOf(scene.instance) == VmSession::InstanceState::Normal);
    REQUIRE(scene.session.CloseSession());
    CHECK(scene.session.FailedTrySites().IsEmpty());
}

// 초기값 캡처 중의 `try` 실패는 host를 부르지 않고 기록하지도 않는다(lg-D7). 캡처 결과는
// NeedsInit이다.
TEST(ScriptLog_CaptureFailedTryIsNotReported) {
    SystemAllocator allocator;
    SessionScene scene(allocator);
    REQUIRE(scene.Build(allocator));
    const uint32 speaker = ClassNamed(*scene.module, "Speaker");
    auto& classes = const_cast<BytecodeModule*>(scene.module)->classes;
    classes[speaker].initializer = FunctionNamed(*scene.module, "TryInit");
    VmInitialValues values(allocator);
    auto captured = scene.session.CaptureInitialValues(scene.linked, speaker, values);
    REQUIRE(captured);
    CHECK(captured.Value() == VmCaptureOutcome::NeedsInit);
    CHECK(scene.host.tries == 0);
    CHECK(scene.session.FailedTrySites().IsEmpty());
}

// ScriptHost는 범주 `Sparks`에 수준 그대로 남기고, 스크립트 문자열은 인자 `Message`로만 넘긴다
// (lg-D3).
TEST(ScriptLog_EngineCategoryAndLevels) {
    ManualSparksLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    {
        Bench bench(allocator);
        REQUIRE(bench.Start());
        REQUIRE(bench.Say());
        logs.Pump();
        const SparksLogCapture& capture = logs.capture;
        // Debug는 컴파일 하한(LogCompiledMinimum — Release는 Info)보다 낮으면 빠진다(lg-D5).
        const bool debugKept = LogLevel::Debug >= LogCompiledMinimum;
        REQUIRE(capture.count == (debugKept ? 4u : 3u));
        CHECK(capture.overflow == 0);
        CHECK(capture.records[0].level == LogLevel::Info);
        CHECK(capture.records[1].level == LogLevel::Warning);
        CHECK(capture.records[2].level == LogLevel::Error);
        CHECK(StringView(capture.records[1].message) == "careful {x}");

        StringBuilder<ExpectedBytes> expected(allocator);
        bench.Expected("hello", InfoLine, expected);
        CHECK(StringView(capture.records[0].rendered) == expected.View());
        bench.Expected("careful {x}", WarningLine, expected);
        CHECK(StringView(capture.records[1].rendered) == expected.View());
        bench.Expected("bad", ErrorLine, expected);
        CHECK(StringView(capture.records[2].rendered) == expected.View());
        if (debugKept) {
            CHECK(capture.records[3].level == LogLevel::Debug);
            bench.Expected("detail", DebugLine, expected);
            CHECK(StringView(capture.records[3].rendered) == expected.View());
        }

        CHECK(bench.runtime.Session().Execution().LogCount() == 0);
        REQUIRE(bench.Finish());
    }
}

// 엔진 경로의 실패한 Assert는 범주 `Sparks`에 메시지 Error 하나와 fault Error 하나를 남기고
// 결과는 AssertFailed다(lg-D4·lg-D6).
TEST(ScriptLog_EngineAssertIsSparksError) {
    ManualSparksLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    {
        Bench bench(allocator);
        REQUIRE(bench.Start());
        const uint64 fails = 0;
        auto failed = bench.Run("Speaker.Check", Span<const uint64>(&fails, 1));
        REQUIRE(failed);
        CHECK(failed.Value().outcome == VmOutcome::Faulted);
        CHECK(failed.Value().fault.kind == VmFaultKind::AssertFailed);
        logs.Pump();
        const SparksLogCapture& capture = logs.capture;
        REQUIRE(capture.count == 2);
        CHECK(capture.records[0].level == LogLevel::Error);
        CHECK(StringView(capture.records[0].message) == "must hold");
        CHECK(capture.records[1].level == LogLevel::Error);
        CHECK(StringView(capture.records[1].rendered)
                  .StartsWith("Script fault AssertFailed (Main:9:9 in Speaker.Check, object #"));
        REQUIRE(bench.Finish());
    }
}

// 엔진 경로의 fault는 위치와 함께 범주 `Sparks`의 Error 하나다. 실행을 끝낸 `try` 실패는
// Warning 하나다(lg-D6·lg-D7). 다시 나도 새 기록은 없다.
TEST(ScriptLog_EngineFaultAndFailedTry) {
    ManualSparksLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    {
        Bench bench(allocator);
        REQUIRE(bench.Start());
        const uint64 zero = 0;
        // 기록에는 처음 실패한 객체의 slot이 남는다.
        ObjectHandle divided;
        ObjectHandle stopped;
        for (uint32 round = 0; round < Repeats; ++round) {
            auto failed = bench.Run("Speaker.Divide", Span<const uint64>(&zero, 1));
            REQUIRE(failed);
            CHECK(failed.Value().outcome == VmOutcome::Faulted);
            divided = round == 0 ? bench.last : divided;
            auto ended = bench.Run("Speaker.Stop", Span<const uint64>(&zero, 1));
            REQUIRE(ended);
            CHECK(ended.Value().outcome == VmOutcome::Ended);
            stopped = round == 0 ? bench.last : stopped;
        }

        REQUIRE(divided.slot != stopped.slot);

        logs.Pump();
        const SparksLogCapture& capture = logs.capture;
        REQUIRE(capture.count == 2);
        CHECK(capture.records[0].level == LogLevel::Error);
        StringBuilder<ExpectedBytes> expected(allocator);
        expected.AppendFormat("Script fault DivideByZero (Main:12:13 in Speaker.Divide, object "
                              "#{}). Later faults here are counted, not logged",
                              divided.slot);
        CHECK(StringView(capture.records[0].rendered) == expected.View());
        CHECK(capture.records[1].level == LogLevel::Warning);
        expected.Clear();
        expected.AppendFormat("'try' failed with Error.LoadFailed and ended the execution "
                              "(Main:15:13 in Speaker.Stop, object #{}). Later failures here are "
                              "counted, not logged",
                              stopped.slot);
        CHECK(StringView(capture.records[1].rendered) == expected.View());
        REQUIRE(bench.Finish());
    }
}

// 객체 없는 실행의 fault와 `try` 실패는 번호 대신 `no object`로 남긴다(lg-D6 — slot 0과 구별).
TEST(ScriptLog_EngineFaultWithoutObject) {
    ManualSparksLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    {
        Bench bench(allocator);
        REQUIRE(bench.Start());
        VmFault fault;
        fault.kind = VmFaultKind::DivideByZero;
        fault.module = bench.linked;
        fault.function = FunctionNamed(*bench.module, "Half");
        fault.location.line = TryLine;
        fault.location.column = CallColumn;
        VmFailedTrySite site;
        site.module = bench.linked;
        site.function = fault.function;
        site.errorCode = static_cast<uint64>(VmScriptError::LoadFailed) + 1;
        site.location = fault.location;
        VmHost& host = bench.runtime.Host();
        host.OnFault(fault, 0);
        host.OnTryFailed(site);

        logs.Pump();
        const SparksLogCapture& capture = logs.capture;
        REQUIRE(capture.count == 2);
        CHECK(capture.records[0].level == LogLevel::Error);
        CHECK(StringView(capture.records[0].rendered) ==
              "Script fault DivideByZero (Main:15:9 in Half, no object). Later faults here are "
              "counted, not logged");
        CHECK(capture.records[1].level == LogLevel::Warning);
        CHECK(StringView(capture.records[1].rendered) ==
              "'try' failed with Error.LoadFailed and ended the execution (Main:15:9 in Half, no "
              "object). Later failures here are counted, not logged");
        REQUIRE(bench.Finish());
    }
}

} // namespace script_log_tests_file
