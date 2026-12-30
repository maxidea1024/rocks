#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// VM 동기 호출 VmSession::CallSync의 시험이다(Docs/Design/ScriptRuntime/43-EI10c.ko.md 33.9절 —
// EI10c). 실행 밖은 새 진입(반환 bank별 값, Buf 반환 참조는 결과가 쥔다), 실행 중(host 함수 안)은
// 중첩 진입이다: 발행은 부른 조각 뒤에 그 자리 순서로 전달되고, 같은 instance의 필드는 다시 읽히며,
// 중첩 fault는 그 중첩만 끝내고, 격리는 맨 바깥 실행 뒤에 적용되며, 명령 예산과 호출 깊이를 바깥과
// 나눈다. async·인자 모양·붙지 않은 instance는 거부하고, 파괴 대기 instance는 받는다. VM 동작
// 시험이지만 Sparks 소스를 컴파일하므로 이 자리다(e10c-D8).
using namespace rocks;
using namespace rocks::sparks;
using namespace rocks::test::script_runtime;
namespace script_session_sync_call_tests_file {

namespace {

constexpr StringView Schema = R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": "53534343000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "Beacon", "id": "53534343000000000000000000000002", "kind": "object", "functions": [
  { "name": "Ring", "id": "53534343000000000000000000000201", "parameters": [ { "name": "amount", "type": "int32" } ] },
  { "name": "Hop", "id": "53534343000000000000000000000202" } ],
  "events": [
  { "name": "Scored", "id": "53534343000000000000000000000211", "parameters": [ { "name": "amount", "type": "int32" } ] } ] }
] })";

// Hop은 host가 시험이 고른 Watcher 함수를 CallSync로 부르는 자리다. Ring(9)는 host fault다.
constexpr StringView Program = R"(open class Watcher : Actor {
    var Source: Beacon?;
    var Order: int32 = 0;
    var Mark: int32 = 0;
    var Enables: int32 = 0;

    event Pulsed(amount: int32);

    on Source.Scored(amount: int32) { Order = Order * 10 + amount; }

    on Enable() {
        if (let s = Source) {
            s.Hop();
            s.Hop();
            s.Hop();
        }
    }

    fn Track(b: Beacon?) { Source = b; }

    fn Outer() {
        if (let s = Source) {
            s.Ring(1);
            s.Hop();
            s.Ring(3);
        }
    }

    fn Inner() {
        if (let s = Source) { s.Ring(2); }
    }

    fn Reread(): int32 {
        Mark = 1;
        if (let s = Source) { s.Hop(); }
        return Mark;
    }

    fn SetMark() { Mark = 5; }

    fn Boom() {
        if (let s = Source) { s.Ring(9); }
    }

    fn Survive(): int32 {
        if (let s = Source) { s.Hop(); }
        return 7;
    }

    fn Thrice() {
        if (let s = Source) {
            s.Hop();
            s.Hop();
            s.Hop();
        }
        Mark = 9;
    }

    fn Busy() {
        if (let s = Source) { s.Hop(); }
    }

    fn Spin() {
        var n: int32 = 0;
        for (_ in 0..<1000000) {
            n = n + 1;
        }
        Mark = n;
    }

    fn Deep() {
        if (let s = Source) { s.Hop(); }
    }

    fn Next(x: int32): int32 { return x + 1; }

    fn Me(): Watcher { return this; }

    fn Word(): string { return "hi"; }

    async fn Later() { await NextTick(); }

    fn Flood() {
        for (_ in 0..<1000) {
            emit Pulsed(1);
        }
    }

    fn Detach(): int32 {
        Launch(Later());
        return 3;
    }

    async fn Waits() {
        await NextTick();
        if (let s = Source) {
            s.Hop();
            s.Hop();
            s.Hop();
        }
        Mark = 9;
    }
}

class Keeper : Watcher {
    on Enable() { Enables = Enables + 1; }
}
)";

constexpr uint64 TypeBinding = 50;
constexpr uint64 RingBinding = 60;
constexpr uint64 HopBinding = 61;
constexpr uint64 ScoredBinding = 1;
constexpr uint64 Publisher = 7000;
constexpr uint64 WatcherA = 1001;
constexpr uint64 FaultAmount = 9;   // Ring이 fault로 끝나는 값
constexpr uint32 MaxHops = 16;      // host가 적는 Hop 결과 수
constexpr uint32 IsolatingHops = 3; // 격리 창(VmSession::IsolationFaults)
constexpr uint64 ShortBudget = 2000;
constexpr uint32 ShortDepth = 4;
constexpr uint32 HopGuard = 64; // host가 더 들어가지 않는 Hop 수(검사가 빠져도 스택이 넘치지 않게)
constexpr uint64 KeeperA = 1002;
constexpr double FrameDelta = 1.0 / 60.0;
constexpr uint32 FloodEvents = 1000; // Watcher.Flood 한 번이 내는 이벤트 수
// 단계 하나의 전달 예산을 넘기는 Flood 호출 수다.
constexpr uint32 FloodCalls = VmSession::MaxDeliveriesPerPhase / FloodEvents + 2;
const VmEventKey ScoredKey{StringView(), "engine/scored"};

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// Ring은 Scored를 실행 중 발행하고(FaultAmount면 ContractViolation), Hop은 hopInstance의
// hopFunction을 CallSync로 부르고 결과를 Hop 순서(들어간 차례)대로 적는다.
class SyncHost final : public VmHost {
public:
    VmSession* session = nullptr;
    const VmLinkedModule* linked = nullptr;
    uint32 hopInstance = NoBytecodeIndex;
    uint32 hopFunction = NoBytecodeIndex;
    uint32 orderSlot = NoBytecodeIndex; // Hop이 돌아올 때 읽을 Order 자리(Scalar)
    uint32 repeatAt = 0;                // 이 번째 Hop(1부터)은 CallSync를 한 번 더 한다
    uint32 hops = 0;
    int64 orderAtHop = -1;
    ErrorCode hopError = ErrorCode::None;          // CallSync 실패(있으면 마지막 것)
    VmSyncResult results[MaxHops];                 // Hop 차례별 CallSync 결과
    VmSession::InstanceState states[MaxHops] = {}; // Hop 차례별 CallSync 뒤 hopInstance 상태
    VmSyncResult deepest; // 가장 깊은(차례가 가장 늦은) Hop의 CallSync 결과
    uint32 deepestHop = 0;
    int32 liveConnections = 0; // OnEventConnected − OnEventDisconnected
    bool repeatedRan = false;
    VmSyncResult repeated;

    Result<VmHostBinding> Bind(const VmBindRequest& request,
                               StringBuilderBase& reason) noexcept override {
        VmHostBinding binding;
        if (request.kind == BytecodeRefKind::Type) {
            binding.id = TypeBinding;
            return Result<VmHostBinding>::Success(binding);
        }

        if (request.kind == BytecodeRefKind::NativeFunction) {
            binding.id =
                request.name.Find("Hop", StringComparison::CaseSensitive) != StringView::NotFound
                    ? HopBinding
                    : RingBinding;
            return Result<VmHostBinding>::Success(binding);
        }

        if (request.kind == BytecodeRefKind::Event &&
            request.name.Find("Scored", StringComparison::CaseSensitive) != StringView::NotFound) {
            binding.id = ScoredBinding;
            binding.eventKey = ScoredKey;
            return Result<VmHostBinding>::Success(binding);
        }

        reason.AppendFormat("'{}' is not bound by the sync host", request.name);
        return Result<VmHostBinding>::Failure(ErrorCode::Unsupported);
    }

    Result<void> OnEventConnected(uint64, uint64, uint64, const VmEventKey&) noexcept override {
        ++liveConnections;
        return Result<void>::Success();
    }

    void OnEventDisconnected(uint64, uint64, uint64) noexcept override {
        --liveConnections;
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

    VmFaultKind CallNative(VmHostCall& call) noexcept override {
        if (call.Binding() == HopBinding) {
            return Hop();
        }

        if (call.Binding() != RingBinding || call.Scalars().Size() < 1 || call.Refs().Size() < 1) {
            return VmFaultKind::ContractViolation;
        }

        const uint64 amount = call.Scalars()[0];
        if (amount == FaultAmount) {
            return VmFaultKind::ContractViolation;
        }

        auto posted = session->PostNative(call.Refs()[0], ScoredKey, Span<const uint64>(&amount, 1),
                                          Span<const uint64>(), Span<VmBuffer* const>());
        return posted ? VmFaultKind::None : VmFaultKind::ContractViolation;
    }

    VmFaultKind MakeLiteral(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

private:
    VmFaultKind Hop() noexcept {
        if (hops >= HopGuard) {
            return VmFaultKind::None;
        }

        const uint32 index = hops++;
        auto synced = session->CallSync(hopInstance, *linked, hopFunction, Span<const uint64>(),
                                        Span<const uint64>(), Span<VmBuffer* const>());
        if (!synced) {
            hopError = synced.Error();
        } else {
            if (index >= deepestHop) {
                deepest = synced.Value();
                deepestHop = index;
            }

            if (index < MaxHops) {
                results[index] = synced.Value();
                states[index] = session->StateOf(hopInstance);
            }
        }

        if (index + 1 == repeatAt) {
            auto again = session->CallSync(hopInstance, *linked, hopFunction, Span<const uint64>(),
                                           Span<const uint64>(), Span<VmBuffer* const>());
            if (!again) {
                hopError = again.Error();
            } else {
                repeatedRan = true;
                repeated = again.Value();
            }
        }

        if (orderSlot != NoBytecodeIndex) {
            orderAtHop =
                static_cast<int64>(session->InstanceStorage(hopInstance).scalars[orderSlot]);
        }

        return VmFaultKind::None;
    }
};

// 컴파일한 Watcher 프로그램과 session 하나다.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : alloc(&allocator), compiled(allocator), linked(allocator), session(allocator, &host) {
        host.session = &session;
        host.linked = &linked;
    }

    ~Scene() {
        session.DetachAll();
    }

    Allocator* alloc;
    Compiled compiled;
    SyncHost host;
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

    // className(Watcher 또는 그 파생)을 handle에 만들어 Enable하고 Source를 Publisher로 둔다.
    Result<uint32> Spawn(uint64 handle, StringView className = "Watcher") noexcept {
        VmCallResult init;
        auto created = session.CreateInstance(handle, linked, ClassNamed(*module, className), init);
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
            session.Call(created.Value(), linked, Function("Track"), Span<const uint64>(),
                         Span<const uint64>(&publisher, 1), Span<VmBuffer* const>());
        if (!tracked) {
            return Result<uint32>::Failure(tracked.Error());
        }

        return created;
    }

    uint32 Function(StringView method) const noexcept {
        StringBuilder<64> name(*alloc);
        name.Append("Watcher.").Append(method);
        return FunctionNamed(*module, name.View());
    }

    // Watcher Scalar 필드 name의 저장소 자리다(없으면 NoBytecodeIndex).
    uint32 Slot(StringView name) const noexcept {
        const uint32 classIndex = ClassNamed(*module, "Watcher");
        const BytecodeClass& entry = module->classes[classIndex];
        for (uint32 at = entry.firstField; at < entry.firstField + entry.fieldCount; ++at) {
            VmFieldLocation location;
            if (module->String(module->classFields[at].name) == name &&
                session.FieldLocation(linked, classIndex, at, location) && location.bank == 0) {
                return location.at;
            }
        }

        return NoBytecodeIndex;
    }

    int64 Scalar(uint32 instance, StringView name) noexcept {
        const uint32 slot = Slot(name);
        return slot == NoBytecodeIndex
                   ? -1
                   : static_cast<int64>(session.InstanceStorage(instance).scalars[slot]);
    }

    // instance에서 인자 없는 method를 Hop 함수 hop과 함께 부른다(Call — 새 진입).
    Result<VmCallResult> Run(uint32 instance, StringView method, StringView hop) noexcept {
        host.hopInstance = instance;
        host.hopFunction = Function(hop);
        return session.Call(instance, linked, Function(method), Span<const uint64>(),
                            Span<const uint64>(), Span<VmBuffer* const>());
    }

    Result<VmSyncResult> Sync(uint32 instance, StringView method,
                              Span<const uint64> scalars = Span<const uint64>()) noexcept {
        return session.CallSync(instance, linked, Function(method), scalars, Span<const uint64>(),
                                Span<VmBuffer* const>());
    }
};

bool Outcome(const VmSyncResult& result, VmOutcome outcome) noexcept {
    return !result.call.skipped && result.call.outcome == outcome;
}

bool Outcome(const Result<VmSyncResult>& result, VmOutcome outcome) noexcept {
    return result && Outcome(result.Value(), outcome);
}

bool FaultedWith(const VmSyncResult& result, VmFaultKind kind) noexcept {
    return Outcome(result, VmOutcome::Faulted) && result.call.fault.kind == kind;
}

bool Skipped(const VmSyncResult& result) noexcept {
    return result.call.skipped && result.slots == 0;
}

bool Skipped(const Result<VmSyncResult>& result) noexcept {
    return result && Skipped(result.Value());
}

} // namespace

// 실행 밖 CallSync는 새 진입이다: 반환 값을 bank별로 결과에 담고, Buf 반환은 결과가 참조를 쥐어
// ReleaseSyncResult 뒤 ledger가 처음 값으로 돌아온다. 실행 문맥의 반환 자리에는 남기지 않는다.
TEST(ScriptSessionSync_NewEntryReturnsByBank) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);

        const uint64 four = 4;
        auto next = scene.Sync(a.Value(), "Next", Span<const uint64>(&four, 1));
        REQUIRE(Outcome(next, VmOutcome::Returned));
        CHECK(next.Value().bank == static_cast<uint32>(BytecodeBank::Scalar));
        CHECK(next.Value().slots == 1);
        CHECK(next.Value().values[0] == 5);

        auto me = scene.Sync(a.Value(), "Me");
        REQUIRE(Outcome(me, VmOutcome::Returned));
        CHECK(me.Value().bank == static_cast<uint32>(BytecodeBank::Ref));
        CHECK(me.Value().slots == 1);
        CHECK(me.Value().values[0] == WatcherA);

        const uint64 before = scene.session.Execution().LiveBuffers();
        auto word = scene.Sync(a.Value(), "Word");
        REQUIRE(Outcome(word, VmOutcome::Returned));
        VmSyncResult text = word.Value();
        CHECK(text.bank == static_cast<uint32>(BytecodeBank::Buf));
        REQUIRE(text.slots == 1);
        REQUIRE(text.buffers[0] != nullptr);
        CHECK(scene.session.Execution().ReturnedBuffers().IsEmpty());
        CHECK(scene.session.Execution().LiveBuffers() == before + 1);
        scene.session.ReleaseSyncResult(text);
        CHECK(text.slots == 0);
        CHECK(text.buffers[0] == nullptr);
        CHECK(scene.session.Execution().LiveBuffers() == before);

        auto set = scene.Sync(a.Value(), "SetMark");
        REQUIRE(Outcome(set, VmOutcome::Returned));
        CHECK(set.Value().slots == 0);
        CHECK(scene.Scalar(a.Value(), "Mark") == 5);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 중첩 진입의 발행은 부른 조각 뒤에 그 자리 순서로 전달된다: Ring(1) → Hop(Inner — Ring(2)) →
// Ring(3)이 Order 123이고, Hop이 돌아올 때는 아직 전달 전(Order 0)이다.
TEST(ScriptSessionSync_NestedDeliversAfterFragment) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        scene.host.orderSlot = scene.Slot("Order");
        REQUIRE(scene.host.orderSlot != NoBytecodeIndex);

        auto outer = scene.Run(a.Value(), "Outer", "Inner");
        REQUIRE(outer);
        CHECK(outer.Value().outcome == VmOutcome::Returned);
        CHECK(scene.host.hops == 1);
        CHECK(Outcome(scene.host.results[0], VmOutcome::Returned));
        CHECK(scene.host.orderAtHop == 0);
        CHECK(scene.Scalar(a.Value(), "Order") == 123);
        CHECK(scene.session.Faults().IsEmpty());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 같은 instance 재진입: 바깥이 쓴 뒤 중첩이 쓴 필드를 바깥이 다시 읽는다(e10-D8 (a)). 바깥도
// CallSync(새 진입)다.
TEST(ScriptSessionSync_NestedRereadsFields) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        scene.host.hopInstance = a.Value();
        scene.host.hopFunction = scene.Function("SetMark");

        auto reread = scene.Sync(a.Value(), "Reread");
        REQUIRE(Outcome(reread, VmOutcome::Returned));
        CHECK(Outcome(scene.host.results[0], VmOutcome::Returned));
        CHECK(reread.Value().values[0] == 5);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 중첩 fault는 그 중첩 실행만 끝내고 바깥은 이어서 돈다(e10-D8 (b)). fault는 위치별로 하나다.
TEST(ScriptSessionSync_NestedFaultContinuesOuter) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        scene.host.hopInstance = a.Value();
        scene.host.hopFunction = scene.Function("Boom");

        auto survive = scene.Sync(a.Value(), "Survive");
        REQUIRE(Outcome(survive, VmOutcome::Returned));
        CHECK(survive.Value().values[0] == 7);
        CHECK(FaultedWith(scene.host.results[0], VmFaultKind::ContractViolation));
        REQUIRE(scene.session.Faults().Size() == 1);
        CHECK(scene.session.Faults()[0].function == scene.Function("Boom"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 중첩 fault 셋이 격리를 정해도 바깥은 끝까지 돌고(Mark 9), 그 실행 안의 같은 instance CallSync는
// skipped이며, 격리는 진입 뒤에 적용된다(e10c-D6).
TEST(ScriptSessionSync_NestedFaultsIsolateAfterEntry) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        scene.host.repeatAt = IsolatingHops;

        auto thrice = scene.Run(a.Value(), "Thrice", "Boom");
        REQUIRE(thrice);
        CHECK(thrice.Value().outcome == VmOutcome::Returned);
        CHECK(scene.host.hops == IsolatingHops);
        for (uint32 hop = 0; hop < IsolatingHops; ++hop) {
            CHECK(FaultedWith(scene.host.results[hop], VmFaultKind::ContractViolation));
            // 셋째 fault가 격리를 정해도 바깥 실행 동안은 적용하지 않는다(미루기).
            CHECK(scene.host.states[hop] == VmSession::InstanceState::Normal);
        }

        CHECK(scene.host.repeatedRan);
        CHECK(Skipped(scene.host.repeated));
        CHECK(scene.host.hopError == ErrorCode::None);
        CHECK(scene.Scalar(a.Value(), "Mark") == 9);

        // 진입 뒤에는 격리됐다: CallSync·Call 모두 skipped다.
        CHECK(scene.session.StateOf(a.Value()) == VmSession::InstanceState::Isolated);
        CHECK(Skipped(scene.Sync(a.Value(), "SetMark")));
        auto called =
            scene.session.Call(a.Value(), scene.linked, scene.Function("SetMark"),
                               Span<const uint64>(), Span<const uint64>(), Span<VmBuffer* const>());
        REQUIRE(called);
        CHECK(called.Value().skipped);
        CHECK(scene.Scalar(a.Value(), "Mark") == 9);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 중첩은 바깥 조각의 남은 명령 예산을 쓴다: 중첩이 예산을 다 쓰면 BudgetExceeded이고 바깥도 같은
// 예산이라 BudgetExceeded다(e10-D8 (c)).
TEST(ScriptSessionSync_NestedSharesBudget) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        VmSessionBudgets budgets = scene.session.Budgets();
        budgets.fragmentInstructions = ShortBudget;
        REQUIRE(scene.session.SetBudgets(budgets));

        auto busy = scene.Run(a.Value(), "Busy", "Spin");
        REQUIRE(busy);
        CHECK(busy.Value().outcome == VmOutcome::Faulted);
        CHECK(busy.Value().fault.kind == VmFaultKind::BudgetExceeded);
        REQUIRE(FaultedWith(scene.host.results[0], VmFaultKind::BudgetExceeded));
        const uint64 nestedSteps = scene.host.results[0].call.steps;
        CHECK(nestedSteps > 0);
        CHECK(busy.Value().steps >= nestedSteps); // 바깥 steps는 중첩 것을 포함한다
        CHECK(busy.Value().steps <= ShortBudget);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 중첩은 바깥 frame 수를 호출 깊이에 넣는다: host ↔ VM 되부름이 callDepth번째 들어가기에서
// BudgetExceeded(실행 없음)이고 나머지는 반환한다(e10c-D7).
TEST(ScriptSessionSync_NestedSharesDepth) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        VmSessionBudgets budgets = scene.session.Budgets();
        budgets.callDepth = ShortDepth;
        REQUIRE(scene.session.SetBudgets(budgets));

        auto deep = scene.Run(a.Value(), "Deep", "Deep");
        REQUIRE(deep);
        CHECK(deep.Value().outcome == VmOutcome::Returned);
        REQUIRE(scene.host.hops == ShortDepth);
        for (uint32 hop = 0; hop + 1 < ShortDepth; ++hop) {
            CHECK(Outcome(scene.host.results[hop], VmOutcome::Returned));
        }

        REQUIRE(FaultedWith(scene.host.results[ShortDepth - 1], VmFaultKind::BudgetExceeded));
        CHECK(scene.host.results[ShortDepth - 1].call.steps == 0);
        CHECK(scene.host.hopError == ErrorCode::None);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// async 함수·인자 모양 다름·붙지 않은 instance·닫힌 session은 InvalidArgument이고 VM을 돌리지
// 않는다(진입 기록이 그대로다).
TEST(ScriptSessionSync_RejectsAsyncAndShape) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        auto outer = scene.Run(a.Value(), "Outer", "Inner");
        REQUIRE(outer);
        const usize deliveries = scene.session.Deliveries().Size();
        REQUIRE(deliveries > 0);

        CHECK(ErrorOf(scene.Sync(a.Value(), "Later")) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(scene.Sync(a.Value(), "Next")) == ErrorCode::InvalidArgument); // 인자 없음
        CHECK(ErrorOf(scene.Sync(a.Value() + 1, "SetMark")) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(scene.session.CallSync(
                  a.Value(), scene.linked, static_cast<uint32>(scene.module->functions.Size()),
                  Span<const uint64>(), Span<const uint64>(), Span<VmBuffer* const>())) ==
              ErrorCode::InvalidArgument);
        CHECK(scene.session.Deliveries().Size() == deliveries);
        CHECK(scene.Scalar(a.Value(), "Mark") == 0);

        // 실행 중 거부(인자 없이 Next)도 InvalidArgument이고 바깥 진입은 그대로 끝난다(Ring 1·3).
        const int64 orderBefore = scene.Scalar(a.Value(), "Order");
        auto rejected = scene.Run(a.Value(), "Outer", "Next");
        REQUIRE(rejected);
        CHECK(rejected.Value().outcome == VmOutcome::Returned);
        CHECK(scene.host.hopError == ErrorCode::InvalidArgument);
        CHECK(scene.Scalar(a.Value(), "Order") == orderBefore * 100 + 13);

        REQUIRE(scene.session.CloseSession());
        CHECK(ErrorOf(scene.Sync(a.Value(), "SetMark")) == ErrorCode::InvalidArgument);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 파괴 대기 instance도 받는다(C++ 객체는 정리 끝까지 살아 있다 — e10c-D2). Call은 거부한다.
TEST(ScriptSessionSync_PendingDestroyAccepted) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        REQUIRE(scene.session.RequestDestroy(a.Value()));
        REQUIRE(scene.session.ApplyRequests());
        auto called =
            scene.session.Call(a.Value(), scene.linked, scene.Function("SetMark"),
                               Span<const uint64>(), Span<const uint64>(), Span<VmBuffer* const>());
        CHECK(ErrorOf(called) == ErrorCode::InvalidArgument);

        auto set = scene.Sync(a.Value(), "SetMark");
        REQUIRE(Outcome(set, VmOutcome::Returned));
        CHECK(scene.Scalar(a.Value(), "Mark") == 5);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 재개(Advance의 Continue) 안의 중첩 fault가 정한 격리도 실행 동안은 미루고, Advance가 조각 끝 정리
// 뒤에 적용한다(e10c-D6).
TEST(ScriptSessionSync_ResumedFaultsIsolateAfterFragment) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);

        auto waits = scene.Run(a.Value(), "Waits", "Boom");
        REQUIRE(waits);
        CHECK(waits.Value().outcome == VmOutcome::Suspended);
        CHECK(scene.host.hops == 0);

        REQUIRE(scene.session.Advance(FrameDelta, FrameDelta));
        CHECK(scene.host.hops == IsolatingHops);
        for (uint32 hop = 0; hop < IsolatingHops; ++hop) {
            CHECK(FaultedWith(scene.host.results[hop], VmFaultKind::ContractViolation));
            CHECK(scene.host.states[hop] == VmSession::InstanceState::Normal);
        }

        CHECK(scene.Scalar(a.Value(), "Mark") == 9);
        CHECK(scene.session.StateOf(a.Value()) == VmSession::InstanceState::Isolated);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 재활성화 Enable 사슬(기반 먼저)에서 기반 hook의 중첩 fault가 격리를 정하면 파생 hook은 돌지 않고
// Enable 후처리(활성·연결 다시 맺기)도 하지 않는다(e10c-D6).
TEST(ScriptSessionSync_EnableChainStopsOnIsolation) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto k = scene.Spawn(KeeperA, "Keeper");
        REQUIRE(k);
        CHECK(scene.Scalar(k.Value(), "Enables") == 1); // spawn Enable(Source 없음 — Hop 없음)
        CHECK(scene.host.liveConnections == 1);         // Source.Scored

        REQUIRE(scene.session.RequestEnabled(k.Value(), false));
        REQUIRE(scene.session.ApplyRequests());
        const int32 disabledConnections = scene.host.liveConnections;

        scene.host.hopInstance = k.Value();
        scene.host.hopFunction = scene.Function("Boom");
        REQUIRE(scene.session.RequestEnabled(k.Value(), true));
        REQUIRE(scene.session.ApplyRequests());
        CHECK(scene.host.hops == IsolatingHops);
        CHECK(scene.session.StateOf(k.Value()) == VmSession::InstanceState::Isolated);
        CHECK(scene.Scalar(k.Value(), "Enables") == 1); // 파생 hook은 돌지 않았다
        CHECK(scene.host.liveConnections <= disabledConnections);
        CHECK(scene.host.liveConnections == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 시계가 멈춘 session(ScriptRuntime 55장): `await`와 `Launch`는 그 자리에서 ClockStopped fault이고
// 정지한 실행이 남지 않는다. fault는 격리에 세지 않는다. 시계를 다시 켜면 둘 다 받는다.
TEST(ScriptSessionSync_ClockStoppedRefusesWaits) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        scene.session.SetClockStopped(true);
        for (uint32 round = 0; round < VmSession::IsolationFaults + 1; ++round) {
            auto detached = scene.Sync(a.Value(), "Detach");
            REQUIRE(detached);
            CHECK(FaultedWith(detached.Value(), VmFaultKind::ClockStopped));
        }

        auto waits = scene.Run(a.Value(), "Later", "Next");
        REQUIRE(waits);
        CHECK(waits.Value().outcome == VmOutcome::Faulted);
        CHECK(waits.Value().fault.kind == VmFaultKind::ClockStopped);
        CHECK(scene.session.SuspendedCount() == 0);
        CHECK(scene.session.StateOf(a.Value()) == VmSession::InstanceState::Normal);
        CHECK(scene.session.Faults().Size() == 2);

        scene.session.SetClockStopped(false);
        auto detached = scene.Sync(a.Value(), "Detach");
        REQUIRE(Outcome(detached, VmOutcome::Returned));
        CHECK(detached.Value().values[0] == 3);
        auto resumed = scene.Run(a.Value(), "Later", "Next");
        REQUIRE(resumed);
        CHECK(resumed.Value().outcome == VmOutcome::Suspended);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 단계를 여는 host가 없는 멈춘 session은 바깥 진입마다 전달 예산을 새로 센다: 한 단계 예산을 넘게
// 내도 큐가 쌓이지 않는다. 시계가 도는 session은 다음 단계까지 이월하고, World를 놓으면 다음
// World가 앞 World의 전달 수로 시작하지 않는다.
TEST(ScriptSessionSync_ClockStoppedDeliversPerEntry) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);
        scene.session.SetClockStopped(true);
        uint32 returned = 0;
        for (uint32 call = 0; call < FloodCalls; ++call) {
            returned += Outcome(scene.Sync(a.Value(), "Flood"), VmOutcome::Returned) ? 1 : 0;
        }

        CHECK(returned == FloodCalls);
        CHECK(scene.session.QueuedCount() == 0);

        scene.session.SetClockStopped(false);
        for (uint32 call = 0; call < FloodCalls; ++call) {
            static_cast<void>(scene.Sync(a.Value(), "Flood"));
        }

        CHECK(scene.session.QueuedCount() > 0);

        REQUIRE(scene.session.ReleaseWorldState());
        CHECK(scene.session.QueuedCount() == 0);
        auto next = scene.Spawn(KeeperA);
        REQUIRE(next);
        CHECK(Outcome(scene.Sync(next.Value(), "Flood"), VmOutcome::Returned));
        CHECK(scene.session.QueuedCount() == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 중첩 진입 수는 VmMaxNestedEntries까지다: 기본 예산에서 되부름은 그 수 + 1번째에 실행 없이
// BudgetExceeded이고 나머지는 Returned다(e10c-D7 — native 스택 보호).
TEST(ScriptSessionSync_NestedEntriesCapped) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.Build(allocator));
        auto a = scene.Spawn(WatcherA);
        REQUIRE(a);

        auto deep = scene.Run(a.Value(), "Deep", "Deep");
        REQUIRE(deep);
        CHECK(deep.Value().outcome == VmOutcome::Returned);
        REQUIRE(scene.host.hops == VmMaxNestedEntries + 1);
        for (uint32 hop = 0; hop < MaxHops; ++hop) {
            CHECK(Outcome(scene.host.results[hop], VmOutcome::Returned));
        }

        CHECK(scene.host.deepestHop == VmMaxNestedEntries);
        REQUIRE(FaultedWith(scene.host.deepest, VmFaultKind::BudgetExceeded));
        CHECK(scene.host.deepest.call.steps == 0);
        CHECK(scene.host.hopError == ErrorCode::None);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace script_session_sync_call_tests_file
