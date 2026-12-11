#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// VM trace 관찰(VmTraceSink)의 시험이다(Docs/Design/ScriptRuntime/16-EI3g.ko.md 20.6절 g3-D1 —
// EI3g g3a): 실행 조각(새 실행·재개)마다 시작·끝 한 쌍과 그 instance·바닥 함수, fault 기록마다
// 관찰, 건너뜀 셋(`@skipWhileBusy`·동시 실행 상한·격리 한 번), sink를 끄면 더 부르지 않음이다.
using namespace rocks;
using namespace rocks::sparks;
using namespace rocks::test::script_runtime;
namespace script_session_trace_tests_file {

namespace {

constexpr StringView Schema = R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": "53535452000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "Beacon", "id": "53535452000000000000000000000002", "kind": "object",
  "events": [ { "name": "Pinged", "id": "53535452000000000000000000000211" } ] }
] })";

constexpr StringView Program = R"(class Watcher : Actor {
    var Source: Beacon?;
    var Heard: int32 = 0;
    var Zero: int32 = 0;

    @skipWhileBusy
    on Source.Pinged() {
        await NextTick();
        Heard = Heard + 1;
    }

    async fn Wait() {
        await NextTick();
    }

    fn Boom() {
        Heard = Heard % Zero;
    }

    fn Track(b: Beacon?) { Source = b; }
}
)";

constexpr uint64 TypeBinding = 50;
constexpr uint64 PingedBinding = 1;
constexpr uint64 Publisher = 7000;
constexpr uint64 WatcherA = 1001;
constexpr uint64 WatcherB = 1002;
constexpr double FrameSeconds = 1.0 / 60.0;
constexpr uint32 MaxLogged = 64; // 시험 기록 상한(넘으면 overflow로 센다)

const VmEventKey PingedKey{StringView(), "engine/pinged"};

class TraceHost final : public VmHost {
public:
    Result<VmHostBinding> Bind(const VmBindRequest& request,
                               StringBuilderBase& reason) noexcept override {
        VmHostBinding binding;
        if (request.kind == BytecodeRefKind::Type) {
            binding.id = TypeBinding;
            return Result<VmHostBinding>::Success(binding);
        }

        if (request.kind == BytecodeRefKind::Event &&
            request.name.Find("Pinged", StringComparison::CaseSensitive) != StringView::NotFound) {
            binding.id = PingedBinding;
            binding.eventKey = PingedKey;
            return Result<VmHostBinding>::Success(binding);
        }

        reason.AppendFormat("'{}' is not bound by the trace host", request.name);
        return Result<VmHostBinding>::Failure(ErrorCode::Unsupported);
    }

    Result<void> OnEventConnected(uint64, uint64, uint64, const VmEventKey&) noexcept override {
        return Result<void>::Success();
    }

    void OnEventDisconnected(uint64, uint64, uint64) noexcept override {
    }

    bool IsAlive(uint64 handle) noexcept override {
        return handle != 0;
    }

    void ReleaseHeld(uint64) noexcept override {
    }

    uint64 StartLoad(uint64, uint64) noexcept override {
        return 0;
    }

    LoadState WatchLoad(uint64, bool, uint64&, uint64&) noexcept override {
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
};

// sink가 받은 것을 차례로 적는다(조각 열림 깊이로 쌍을 본다).
struct TraceLog {
    struct Begin {
        uint64 instance = 0;
        const VmLinkedModule* module = nullptr;
        uint32 function = NoBytecodeIndex;
    };

    struct End {
        bool hasResult = false;
        VmOutcome outcome = VmOutcome::Returned;
    };

    struct Fault {
        uint64 instance = 0;
        VmFaultKind kind = VmFaultKind::None;
    };

    struct Skip {
        uint64 instance = 0;
        VmTraceSkip reason = VmTraceSkip::BusyHandler;
        const VmLinkedModule* module = nullptr;
        uint32 function = NoBytecodeIndex;
    };

    Begin begins[MaxLogged];
    End ends[MaxLogged];
    Fault faults[MaxLogged];
    Skip skips[MaxLogged];
    uint32 beginCount = 0;
    uint32 endCount = 0;
    uint32 faultCount = 0;
    uint32 skipCount = 0;
    uint32 overflow = 0;
    int32 open = 0;        // 열린 조각 수(0 또는 1이어야 한다)
    int32 maxOpen = 0;     // 지금까지 가장 깊이 열린 조각 수
    bool unpaired = false; // 열린 조각 없이 끝이 왔다

    void Clear() noexcept {
        *this = TraceLog();
    }

    static void OnBegin(void* context, uint64 instance, const VmLinkedModule& module,
                        uint32 function) noexcept {
        TraceLog& log = *static_cast<TraceLog*>(context);
        ++log.open;
        log.maxOpen = log.open > log.maxOpen ? log.open : log.maxOpen;
        if (log.beginCount == MaxLogged) {
            ++log.overflow;
            return;
        }

        log.begins[log.beginCount++] = Begin{instance, &module, function};
    }

    static void OnEnd(void* context, const VmCallResult* result) noexcept {
        TraceLog& log = *static_cast<TraceLog*>(context);
        log.unpaired = log.unpaired || log.open == 0;
        --log.open;
        if (log.endCount == MaxLogged) {
            ++log.overflow;
            return;
        }

        log.ends[log.endCount++] =
            End{result != nullptr, result != nullptr ? result->outcome : VmOutcome::Returned};
    }

    static void OnFault(void* context, uint64 instance, const VmFault& fault) noexcept {
        TraceLog& log = *static_cast<TraceLog*>(context);
        if (log.faultCount == MaxLogged) {
            ++log.overflow;
            return;
        }

        log.faults[log.faultCount++] = Fault{instance, fault.kind};
    }

    static void OnSkip(void* context, uint64 instance, VmTraceSkip reason,
                       const VmLinkedModule* module, uint32 function) noexcept {
        TraceLog& log = *static_cast<TraceLog*>(context);
        if (log.skipCount == MaxLogged) {
            ++log.overflow;
            return;
        }

        log.skips[log.skipCount++] = Skip{instance, reason, module, function};
    }

    VmTraceSink Sink() noexcept {
        VmTraceSink sink;
        sink.context = this;
        sink.segmentBegin = &OnBegin;
        sink.segmentEnd = &OnEnd;
        sink.fault = &OnFault;
        sink.skipped = &OnSkip;
        return sink;
    }
};

struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : compiled(allocator), linked(allocator), session(allocator, &host) {
    }

    ~Scene() {
        session.DetachAll();
    }

    Compiled compiled;
    TraceHost host;
    VmLinkedModule linked;
    VmSession session;
    const BytecodeModule* module = nullptr;

    bool Build(Allocator& allocator) noexcept {
        module = compiled.Build(Schema, Program);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        StringBuilder<256> reason(allocator);
        if (!LinkModule(*module, &host, linked, reason)) {
            return FailWith("link", reason.View());
        }

        return session.AddModule(linked).IsOk();
    }

    uint32 Function(StringView name) const noexcept {
        return FunctionNamed(*module, name);
    }

    // Watcher를 handle에 만들어 Enable하고 Source를 Publisher로 둔다.
    Result<uint32> Spawn(uint64 handle) noexcept {
        VmCallResult init;
        auto created = session.CreateInstance(handle, linked, ClassNamed(*module, "Watcher"), init);
        if (!created) {
            return created;
        }

        auto enabled = session.RunHook(created.Value(), BytecodeHookKind::Enable,
                                       Span<const uint64>(), Span<const uint64>());
        if (!enabled) {
            return Result<uint32>::Failure(enabled.Error());
        }

        const uint64 publisher = Publisher;
        auto tracked =
            session.Call(created.Value(), linked, Function("Watcher.Track"), Span<const uint64>(),
                         Span<const uint64>(&publisher, 1), Span<VmBuffer* const>());
        if (!tracked) {
            return Result<uint32>::Failure(tracked.Error());
        }

        return created;
    }

    Result<VmCallResult> Start(uint32 instance, StringView name) noexcept {
        return session.Call(instance, linked, Function(name), Span<const uint64>(),
                            Span<const uint64>(), Span<VmBuffer* const>());
    }

    Result<void> Ping() noexcept {
        return session.PostNative(Publisher, PingedKey, Span<const uint64>(), Span<const uint64>(),
                                  Span<VmBuffer* const>());
    }
};

} // namespace

// 조각 쌍: 새 실행·재개가 조각 하나씩이고 시작에 그 instance·모듈·바닥 함수가, 끝에 결과가 온다.
// 정지한 handler에 다시 온 이벤트는 `@skipWhileBusy` 건너뜀(그 handler 함수)이고, 재개는 처음
// 조각과 같은 바닥 함수다.
TEST(ScriptSession_TraceSinkSegments) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        TraceLog log;
        scene.session.SetTraceSink(log.Sink());
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        // Track 호출은 마지막 조각이다(Enable·생성 조각은 그 앞).
        REQUIRE(log.beginCount >= 1);
        CHECK(log.beginCount == log.endCount && !log.unpaired && log.maxOpen == 1);
        const TraceLog::Begin track = log.begins[log.beginCount - 1];
        CHECK(track.instance == WatcherA);
        CHECK(track.module == &scene.linked);
        CHECK(track.function == scene.Function("Watcher.Track"));
        CHECK(log.ends[log.endCount - 1].hasResult);
        CHECK(log.ends[log.endCount - 1].outcome == VmOutcome::Returned);

        // handler가 NextTick에서 정지한다(조각 하나 — 끝은 Suspended).
        log.Clear();
        REQUIRE(scene.Ping());
        REQUIRE(scene.session.OpenPhase());
        REQUIRE(log.beginCount == 1 && log.endCount == 1);
        CHECK(log.begins[0].instance == WatcherA && log.begins[0].module == &scene.linked);
        CHECK(log.ends[0].hasResult && log.ends[0].outcome == VmOutcome::Suspended);
        const uint32 handler = log.begins[0].function;
        CHECK(handler != NoBytecodeIndex);
        CHECK(log.skipCount == 0);

        // 정지한 handler에 다시 온 이벤트는 건너뛴다(조각 없음 — 건너뜀 관찰 하나).
        log.Clear();
        REQUIRE(scene.Ping());
        REQUIRE(scene.session.OpenPhase());
        CHECK(log.beginCount == 0 && log.endCount == 0);
        REQUIRE(log.skipCount == 1);
        CHECK(log.skips[0].instance == WatcherA);
        CHECK(log.skips[0].reason == VmTraceSkip::BusyHandler);
        CHECK(log.skips[0].module == &scene.linked);
        CHECK(log.skips[0].function == handler);
        CHECK(scene.session.SkippedWhileBusy() == 1);

        // 재개는 같은 바닥 함수의 새 조각이다.
        log.Clear();
        REQUIRE(scene.session.Advance(FrameSeconds, FrameSeconds));
        REQUIRE(log.beginCount == 1 && log.endCount == 1);
        CHECK(log.begins[0].instance == WatcherA && log.begins[0].function == handler);
        CHECK(log.ends[0].hasResult && log.ends[0].outcome == VmOutcome::Returned);
        CHECK(log.overflow == 0);

        // sink를 끄면 더 부르지 않는다.
        scene.session.SetTraceSink(VmTraceSink{});
        log.Clear();
        REQUIRE(scene.Ping());
        REQUIRE(scene.session.OpenPhase());
        REQUIRE(scene.session.Advance(FrameSeconds, FrameSeconds));
        CHECK(log.beginCount == 0 && log.endCount == 0 && log.skipCount == 0);
    }
}

// fault 관찰은 기록마다 온다(조각 끝은 Faulted). 세 번째 fault의 격리는 건너뜀 관찰 한 번이다.
// 동시 실행 상한으로 건너뛴 새 실행은 조각 없이 건너뜀(그 함수)이다.
TEST(ScriptSession_TraceSinkFaultsAndSkips) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        auto b = scene.Spawn(WatcherB);
        REQUIRE(b);
        TraceLog log;
        scene.session.SetTraceSink(log.Sink());

        for (uint32 round = 0; round < VmSession::IsolationFaults; ++round) {
            auto boom = scene.Start(a.Value(), "Watcher.Boom");
            REQUIRE(boom);
            CHECK(boom.Value().outcome == VmOutcome::Faulted);
        }

        CHECK(log.beginCount == VmSession::IsolationFaults);
        CHECK(log.endCount == VmSession::IsolationFaults && !log.unpaired);
        for (uint32 at = 0; at < log.endCount; ++at) {
            CHECK(log.begins[at].function == scene.Function("Watcher.Boom"));
            CHECK(log.ends[at].hasResult && log.ends[at].outcome == VmOutcome::Faulted);
        }

        REQUIRE(log.faultCount == VmSession::IsolationFaults);
        for (uint32 at = 0; at < log.faultCount; ++at) {
            CHECK(log.faults[at].instance == WatcherA);
            CHECK(log.faults[at].kind == VmFaultKind::DivideByZero);
        }

        // 격리는 한 번 알린다(격리된 instance의 다음 fault가 다시 알리지 않는다).
        REQUIRE(log.skipCount == 1);
        CHECK(log.skips[0].instance == WatcherA);
        CHECK(log.skips[0].reason == VmTraceSkip::Isolated);
        CHECK(log.skips[0].module == nullptr && log.skips[0].function == NoBytecodeIndex);
        CHECK(scene.session.StateOf(a.Value()) == VmSession::InstanceState::Isolated);

        // 동시 실행 상한: 정지 실행 하나로 상한을 채우면 다음 새 실행은 조각 없이 건너뛴다.
        VmSessionBudgets budgets;
        budgets.executionsPerInstance = 1;
        REQUIRE(scene.session.SetBudgets(budgets));
        auto waiting = scene.Start(b.Value(), "Watcher.Wait");
        REQUIRE(waiting);
        CHECK(waiting.Value().outcome == VmOutcome::Suspended);
        log.Clear();
        auto skipped = scene.Start(b.Value(), "Watcher.Wait");
        REQUIRE(skipped);
        CHECK(skipped.Value().skipped);
        CHECK(log.beginCount == 0 && log.endCount == 0);
        REQUIRE(log.skipCount == 1);
        CHECK(log.skips[0].instance == WatcherB);
        CHECK(log.skips[0].reason == VmTraceSkip::ExecutionsFull);
        CHECK(log.skips[0].module == &scene.linked);
        CHECK(log.skips[0].function == scene.Function("Watcher.Wait"));

        // 이벤트 handler의 새 실행도 상한에서 건너뛴다(handler 함수).
        log.Clear();
        REQUIRE(scene.Ping());
        REQUIRE(scene.session.OpenPhase());
        bool handlerSkipped = false;
        for (uint32 at = 0; at < log.skipCount; ++at) {
            handlerSkipped =
                handlerSkipped || (log.skips[at].instance == WatcherB &&
                                   log.skips[at].reason == VmTraceSkip::ExecutionsFull &&
                                   log.skips[at].module == &scene.linked);
        }

        CHECK(handlerSkipped);
        CHECK(log.overflow == 0);
    }
}

} // namespace script_session_trace_tests_file
