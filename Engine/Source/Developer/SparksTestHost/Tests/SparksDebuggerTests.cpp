#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>
#include <SparksVm/VmBuffer.h>
#include <SparksVm/VmDebugger.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>

// VM 디버거 시험이다(Docs/Design/SparksDebugger.ko.md 4절, DB2): 줄 맞춤, breakpoint, step 셋,
// `await`를 넘는 step, 취소, 중첩 진입, fault 정지, pause, 지역 변수 읽기와 쓰기, 정지가 결과·명령
// 수를 바꾸지 않음. 정지는 "종류+줄"의 나열로 견준다(B breakpoint, S step, P pause, F fault).
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_debugger_tests_file {

#if !ROCKS_BUILD_RELEASE

namespace {

// 중첩 진입 시험의 schema다: `Thing.Reenter()`가 host를 거쳐 VM으로 되돌아온다.
constexpr StringView Schema = R"({
  "format": 1,
  "package": "Rocks",
  "module": "Engine",
  "types": [
    {
      "name": "Thing",
      "id": "5a7e00000000000000000000000d0001",
      "kind": "object",
      "scriptExtensible": true,
      "functions": [
        {
          "name": "Reenter",
          "id": "5a7e00000000000000000000000d0002",
          "static": true,
          "returns": "int"
        }
      ]
    }
  ]
}
)";

constexpr StringView Classes = R"(class Door : Thing {
    var Step = 3;

    fn Outer(): int {
        let mine = 1;
        let found = Thing.Reenter();
        return mine + found;
    }

    fn Inner(): int {
        let seven = 7;
        return seven + Step;
    }
}
)";

constexpr StringView Program = R"(fn Add(a: int, b: int): int {
    let sum = a + b;
    return sum;
}

fn Sum(count: int): int {
    var total = 0;
    for (i in 0..<count) {
        total = Add(total, i);
    }

    return total;
}

@test async fn Child() {
    let start = 5;
    await NextTick();
    Log.Info("${start}");
}

@test async fn Root() {
    let before = 1;
    await All(Child(), NextTick());
    let after = before + 1;
    Log.Info("${after}");
}

fn Boom(n: int): int {
    let big = 9223372036854775807;
    return big + n;
}

fn Greet(name: string): int {
    let greeting = "hi ${name}";
    let parts = [1, 2, 3];
    Log.Info(greeting);
    return parts.Count;
}
)";

// 받은 정지를 적고 정해 둔 순서로 이어 간다(다 쓰면 Continue).
class Recorder final : public VmDebugClient {
public:
    explicit Recorder(Allocator& allocator) noexcept : log(allocator) {
    }

    VmStopAction OnStopped(VmDebugger& debugger, const VmStop& stop) noexcept override {
        constexpr char Kinds[] = {'B', 'S', 'P', 'F'};
        const char kind[] = {Kinds[static_cast<uint32>(stop.reason)], '\0'};
        log.Append(kind).AppendFormat("{} ", stop.location.line);
        if (inspect != nullptr) {
            inspect(context, debugger, stop);
        }

        return next < script.Size() ? script[next++] : VmStopAction::Continue;
    }

    void OnModuleUnavailable(const VmLinkedModule&, ErrorCode) noexcept override {
        ++unavailable;
    }

    void Run(Span<const VmStopAction> actions) noexcept {
        script = actions;
        next = 0;
        log.Clear();
    }

    Span<const VmStopAction> script;
    usize next = 0;
    StringBuilder<1024> log;
    uint32 unavailable = 0;
    void (*inspect)(void* context, VmDebugger& debugger, const VmStop& stop) noexcept = nullptr;
    void* context = nullptr;
};

constexpr uint64 DoorHandle = 5;

// native 호출 안에서 session의 함수를 동기로 부르는 host다(중첩 진입).
class ReentrantHost final : public VmHost {
public:
    Result<VmHostBinding> Bind(const VmBindRequest&, StringBuilderBase&) noexcept override {
        VmHostBinding binding;
        binding.id = 1;
        return Result<VmHostBinding>::Success(binding);
    }

    bool IsAlive(uint64 handle) noexcept override {
        return handle == DoorHandle;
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
        auto inner = session->CallSync(instance, *module, function, {}, {}, {});
        if (!inner || inner.Value().call.outcome != VmOutcome::Returned) {
            return VmFaultKind::ContractViolation;
        }

        call.Scalars()[0] = inner.Value().values[0];
        return VmFaultKind::None;
    }

    VmFaultKind MakeLiteral(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmSession* session = nullptr;
    const VmLinkedModule* module = nullptr;
    uint32 instance = 0;
    uint32 function = 0;
};

// Program을 컴파일하고 링크한 session이다.
class Fixture final {
public:
    explicit Fixture(Allocator& allocator, VmHost* host = nullptr) noexcept
        : sources(allocator), diagnostics(allocator), compilation(allocator, sources),
          linked(allocator), session(allocator, host), host_(host), reason_(allocator) {
    }

    bool Build(StringView program, StringView schema = StringView()) noexcept {
        auto manifest =
            sources.TryAdd("Game/SparksPackage.json5",
                           R"({ name: "Game", sparks: 1, profile: "full" })", diagnostics);
        auto source = sources.TryAdd("Game/Main.spark", program, diagnostics);
        if (!manifest || !source) {
            return false;
        }

        if (!schema.IsEmpty()) {
            auto added = sources.TryAdd("Schema/Engine.sparkbind.json", schema, diagnostics);
            if (!added || !compilation.AddBindingSchema(added.Value())) {
                return false;
            }
        }

        auto package = compilation.AddPackage(manifest.Value());
        if (!package) {
            return false;
        }

        auto module = compilation.AddModule(package.Value(), source.Value(), "Main.spark");
        if (!module || !compilation.SetKeepLocals(true) || !compilation.Check(diagnostics) ||
            diagnostics.Count() != 0) {
            SystemAllocator memory;
            StringBuilder<1024> text(memory);
            static_cast<void>(AppendDiagnostics(text, sources, diagnostics));
            platform::WriteDiagnostic(text.View().Data(), text.View().ByteCount());
            return false;
        }

        code = compilation.ModuleBytecode(module.Value());
        VmLinkedModule* const links[] = {&linked};
        return code != nullptr && LinkModule(*code, host_, linked, reason_) &&
               LinkImports(links, reason_) && session.AddModule(linked);
    }

    uint32 Function(StringView name) const noexcept {
        for (uint32 at = 0; at < code->functions.Size(); ++at) {
            if (code->String(code->functions[at].name) == name) {
                return at;
            }
        }

        CHECK(false);
        return 0;
    }

    VmCallResult Call(StringView name, Span<const uint64> scalars = Span<const uint64>(),
                      Span<VmBuffer* const> buffers = Span<VmBuffer* const>()) noexcept {
        auto called = session.CallFunction(linked, Function(name), scalars, {}, buffers);
        CHECK(static_cast<bool>(called));
        return called ? called.Value() : VmCallResult();
    }

    uint64 Returned() noexcept {
        const Span<const uint64> slots = session.Execution().ReturnedSlots();
        return slots.Size() == 1 ? slots[0] : ~uint64(0);
    }

    StringView Path() const noexcept {
        return code->String(code->path);
    }

    bool Tick() noexcept {
        return static_cast<bool>(session.Advance(1.0 / 60.0, 1.0 / 60.0));
    }

    SourceSet sources;
    DiagnosticList diagnostics;
    Compilation compilation;
    VmLinkedModule linked;
    VmSession session;
    const BytecodeModule* code = nullptr;

private:
    VmHost* host_;
    StringBuilder<256> reason_;
};

// 줄 하나에 breakpoint를 두고 맞춘 줄을 돌려준다.
uint32 Break(VmDebugger& debugger, const Fixture& fixture, uint32 line) noexcept {
    const uint32 lines[] = {line};
    uint32 matched[1] = {};
    CHECK(debugger.SetBreakpoints(fixture.Path(), lines, matched));
    return matched[0];
}

// 이름이 name인 지역의 Scalar 값 하나다(보이지 않거나 값이 없으면 ~0).
uint64 Value(const VmDebugger& debugger, uint32 stack, uint32 frame, StringView name) noexcept {
    SystemAllocator allocator;
    Array<VmDebugLocal> locals(allocator);
    if (!debugger.Locals(stack, frame, locals)) {
        return ~uint64(0);
    }

    for (const VmDebugLocal& local : locals) {
        if (local.name == name && local.available && local.values.Size() == 1) {
            return local.values[0];
        }
    }

    return ~uint64(0);
}

} // namespace

TEST(SparksDebugger_BreakpointLinesMatchTheNextStatement) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    struct Case {
        uint32 line;
        uint32 matched;
    };
    // 함수 머리·빈 줄은 그 함수의 다음 문장, 뒤에 문장이 없는 줄과 함수 밖은 맞추지 않는다.
    const Case cases[] = {{1, 2},  {2, 2},   {3, 3},   {4, 0},   {5, 0},
                          {6, 7},  {9, 9},   {10, 12}, {11, 12}, {13, 0},
                          {14, 0}, {15, 16}, {19, 19}, {100, 0}, {0, 0}};
    for (const Case& entry : cases) {
        CHECK(VmBreakpointLine(*fixture.code, entry.line) == entry.matched);
    }
}

TEST(SparksDebugger_BreakpointsDoNotChangeTheRun) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Program));
        const uint64 three[] = {3};
        const VmCallResult plain = fixture.Call("Sum", three);
        CHECK(fixture.Returned() == 3);

        Recorder recorder(allocator);
        VmDebugger debugger(allocator, recorder);
        REQUIRE(debugger.Attach(fixture.session));
        // 붙은 session에 또 붙이지 않는다.
        VmDebugger second(allocator, recorder);
        CHECK(second.Attach(fixture.session).Error() == ErrorCode::WrongContext);
        CHECK(debugger.Attach(fixture.session).Error() == ErrorCode::WrongContext);

        CHECK(Break(debugger, fixture, 9) == 9);
        const VmCallResult stopped = fixture.Call("Sum", three);
        CHECK(recorder.log.View() == "B9 B9 B9 ");
        CHECK(fixture.Returned() == 3);
        CHECK(stopped.steps == plain.steps);

        // 거짓 조건(Ignore)은 멈추지 않은 것이다.
        const VmStopAction ignore[] = {VmStopAction::Ignore, VmStopAction::Ignore,
                                       VmStopAction::Ignore};
        recorder.Run(ignore);
        fixture.Call("Sum", three);
        CHECK(recorder.log.View() == "B9 B9 B9 ");

        // 지우면 멈추지 않는다. 뗀 뒤에도 요청은 남아 다시 붙이면 되살아난다.
        recorder.Run({});
        debugger.ClearBreakpoints();
        fixture.Call("Sum", three);
        CHECK(recorder.log.View().IsEmpty());
        CHECK(Break(debugger, fixture, 2) == 2);
        CHECK(debugger.Detach());
        fixture.Call("Sum", three);
        CHECK(recorder.log.View().IsEmpty());
        REQUIRE(debugger.Attach(fixture.session));
        fixture.Call("Sum", three);
        CHECK(recorder.log.View() == "B2 B2 B2 ");
        CHECK(recorder.unavailable == 0);

        // 틀린 요청: matched가 짧다. 모르는 경로는 요청만 기억한다.
        const uint32 lines[] = {2, 3};
        uint32 matched[2] = {7, 7};
        CHECK(debugger.SetBreakpoints(fixture.Path(), lines, Span<uint32>(matched, 1)).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(debugger.SetBreakpoints("Game/None", lines, matched));
        CHECK(matched[0] == 0 && matched[1] == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksDebugger_StepsOverIntoAndOut) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    Recorder recorder(allocator);
    VmDebugger debugger(allocator, recorder);
    REQUIRE(debugger.Attach(fixture.session));
    const uint64 two[] = {2};
    using Action = VmStopAction;

    // over: 부른 함수(2·3번 줄)를 건넌다.
    CHECK(Break(debugger, fixture, 7) == 7);
    const Action over[] = {Action::StepOver, Action::StepOver, Action::StepOver, Action::StepOver,
                           Action::StepOver, Action::StepOver, Action::StepOver, Action::StepOver};
    recorder.Run(over);
    fixture.Call("Sum", two);
    CHECK(recorder.log.View() == "B7 S8 S9 S9 S12 ");

    // into: 부른 함수 안에 멈춘다. out: 부른 쪽의 다음 문장에 멈춘다.
    CHECK(Break(debugger, fixture, 9) == 9);
    const Action into[] = {Action::StepInto, Action::StepOver, Action::StepOut, Action::StepInto,
                           Action::StepOut};
    recorder.Run(into);
    fixture.Call("Sum", two);
    CHECK(recorder.log.View() == "B9 S2 S3 B9 S2 S12 ");

    // 맨 아래 함수에서 나가면 실행이 끝나고, 그 step은 다음 실행으로 새지 않는다.
    const Action leave[] = {Action::Continue, Action::StepOut};
    recorder.Run(leave);
    fixture.Call("Sum", two);
    CHECK(recorder.log.View() == "B9 B9 ");
    debugger.ClearBreakpoints();
    recorder.Run({});
    fixture.Call("Sum", two);
    CHECK(recorder.log.View().IsEmpty());
}

// 인자로 부른 함수에서 나온 뒤 같은 줄의 다음 호출은 건넌다(`Add(Add(...), ...)`).
TEST(SparksDebugger_StepOverLeavesArgumentCalls) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(R"(fn First(a: int): int {
    return a + 1;
}

fn Second(a: int): int {
    return a * 2;
}

fn Both(a: int): int {
    let both = Second(First(a));
    return both;
}
)"));
    Recorder recorder(allocator);
    VmDebugger debugger(allocator, recorder);
    REQUIRE(debugger.Attach(fixture.session));
    using Action = VmStopAction;
    CHECK(Break(debugger, fixture, 2) == 2);
    const uint64 one[] = {1};
    const Action over[] = {Action::StepOver};
    recorder.Run(over);
    fixture.Call("Both", one);
    CHECK(recorder.log.View() == "B2 S11 ");
    const Action into[] = {Action::StepInto};
    recorder.Run(into);
    fixture.Call("Both", one);
    CHECK(recorder.log.View() == "B2 S6 ");
    const Action out[] = {Action::StepOut};
    recorder.Run(out);
    fixture.Call("Both", one);
    CHECK(recorder.log.View() == "B2 S11 ");
    CHECK(fixture.Returned() == 4);
}

// 명령 상한에 걸린 fault도 그 자리의 frame과 지역을 보인다.
TEST(SparksDebugger_BudgetFaultsKeepTheirFrame) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    struct Seen {
        uint32 stops = 0;
        uint32 mismatches = 0;
    } seen;
    Recorder recorder(allocator);
    recorder.context = &seen;
    recorder.inspect = [](void* context, VmDebugger& debugger, const VmStop& stop) noexcept {
        Seen& out = *static_cast<Seen*>(context);
        SystemAllocator memory;
        Array<VmDebugFrame> frames(memory);
        CHECK(debugger.Frames(0, frames));
        CHECK(stop.reason == VmStopReason::Fault && stop.fault == VmFaultKind::BudgetExceeded);
        ++out.stops;
        out.mismatches += frames.IsEmpty() || frames[0].address != stop.address ||
                                  frames[0].function != stop.function
                              ? 1
                              : 0;
    };
    VmDebugger debugger(allocator, recorder);
    REQUIRE(debugger.Attach(fixture.session));
    const uint64 many[] = {100};
    for (uint32 budget = 1; budget <= 24; ++budget) {
        VmLimits limits;
        limits.instructions = budget;
        auto called = fixture.session.Execution().Call(fixture.linked, fixture.Function("Sum"),
                                                       many, {}, {}, limits);
        REQUIRE(called);
        CHECK(called.Value().fault.kind == VmFaultKind::BudgetExceeded);
    }

    CHECK(seen.stops == 24);
    CHECK(seen.mismatches == 0);
}

// 놓은 모듈을 가리키지 않는다: 모듈을 뺀 뒤 요청을 바꾸고, 같은 자리에 다른 모듈을 링크해도 새
// 모듈의 표를 쓴다.
TEST(SparksDebugger_ForgetsReplacedModules) {
    SystemAllocator allocator;
    Fixture first(allocator);
    Fixture second(allocator);
    REQUIRE(first.Build(Program));
    REQUIRE(second.Build(R"(fn Sum(count: int): int {
    let twice = count * 2;
    let more = twice + 1;
    return more;
}
)"));
    Recorder recorder(allocator);
    VmDebugger debugger(allocator, recorder);
    REQUIRE(debugger.Attach(first.session));
    CHECK(Break(debugger, first, 7) == 7);
    const uint64 one[] = {1};
    first.Call("Sum", one);
    CHECK(recorder.log.View() == "B7 ");

    // 실행 밖에서 바꾸고 모듈 객체를 다른 코드로 다시 링크한다(주소가 같다).
    recorder.Run({});
    VmReloadPlan plan(allocator);
    StringBuilder<256> reason(allocator);
    VmLinkedModule fresh(allocator);
    REQUIRE(LinkModule(*second.code, nullptr, fresh, reason));
    VmLinkedModule* const links[] = {&fresh};
    REQUIRE(LinkImports(links, reason));
    REQUIRE(
        first.session.PlanReload(first.linked, fresh, VmReloadExecutions::Cancel, plan, reason));
    REQUIRE(first.session.ApplyReload(plan));
    REQUIRE(!first.session.References(first.linked));
    const uint32 lines[] = {3};
    uint32 matched[1] = {};
    CHECK(debugger.SetBreakpoints(first.Path(), lines, matched));
    CHECK(matched[0] == 3);
    REQUIRE(LinkModule(*second.code, nullptr, first.linked, reason)); // 옛 표가 가리키던 자리다
    auto called = first.session.CallFunction(fresh, 0, one, {}, {});
    CHECK(called && called.Value().outcome == VmOutcome::Returned);
    CHECK(recorder.log.View() == "B3 ");
    CHECK(debugger.Detach());
}

// reload가 새 필드의 초기값을 얻으려고 돌리는 임시 실행에서는 멈추지 않는다(session을 고치는
// 도중이다). 그 뒤에 만드는 instance의 초기값에는 멈춘다.
TEST(SparksDebugger_ReloadInitializersDoNotStop) {
    SystemAllocator allocator;
    {
        ReentrantHost host;
        Fixture fixture(allocator, &host);
        Fixture next(allocator, &host);
        REQUIRE(fixture.Build(R"(class Door : Thing {
    var Step = 3;
}
)",
                              Schema));
        REQUIRE(next.Build(R"(class Door : Thing {
    var Step = 3;
    var Extra = 4;
    var Label = "door";
}
)",
                           Schema));
        Recorder recorder(allocator);
        VmDebugger debugger(allocator, recorder);
        REQUIRE(debugger.Attach(fixture.session));
        VmCallResult init;
        REQUIRE(fixture.session.CreateInstance(DoorHandle, fixture.linked, 0, init));
        CHECK(Break(debugger, fixture, 2) == 2);
        VmReloadPlan plan(allocator);
        StringBuilder<256> reason(allocator);
        VmLinkedModule fresh(allocator);
        REQUIRE(LinkModule(*next.code, &host, fresh, reason));
        VmLinkedModule* const links[] = {&fresh};
        REQUIRE(LinkImports(links, reason));
        REQUIRE(fixture.session.PlanReload(fixture.linked, fresh, VmReloadExecutions::Cancel, plan,
                                           reason));
        debugger.RequestPause();
        auto applied = fixture.session.ApplyReload(plan);
        REQUIRE(applied);
        CHECK(applied.Value().instances == 1);
        CHECK(recorder.log.View().IsEmpty());
        fixture.session.DetachAll();
        REQUIRE(fixture.session.CreateInstance(DoorHandle, fresh, 0, init));
        CHECK(recorder.log.View() == "B2 ");
        fixture.session.DetachAll();
        CHECK(debugger.Detach());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksDebugger_StepsCrossAwaits) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Program));
        Recorder recorder(allocator);
        VmDebugger debugger(allocator, recorder);
        REQUIRE(debugger.Attach(fixture.session));
        using Action = VmStopAction;

        // over: 하위 실행(Child)과 기다림을 건너 부모의 다음 문장에 멈춘다. 사이에 돈 다른 실행은
        // 멈추지 않는다.
        CHECK(Break(debugger, fixture, 23) == 23);
        const Action over[] = {Action::StepOver, Action::StepOver};
        recorder.Run(over);
        CHECK(fixture.Call("Root").outcome == VmOutcome::Suspended);
        CHECK(recorder.log.View() == "B23 ");
        const uint64 one[] = {1};
        fixture.Call("Sum", one);
        CHECK(recorder.log.View() == "B23 ");
        CHECK(fixture.Tick() && fixture.Tick());
        CHECK(recorder.log.View() == "B23 S24 S25 ");
        CHECK(fixture.session.SuspendedCount() == 0);

        // into: 하위 실행 안에서 `await`를 건너고, 하위 실행이 끝나면 부모로 돌아온다.
        const Action into[] = {Action::StepInto, Action::StepOver, Action::StepOver,
                               Action::StepOver, Action::StepOver, Action::StepOver};
        recorder.Run(into);
        fixture.Call("Root");
        CHECK(recorder.log.View() == "B23 S16 S17 ");
        CHECK(fixture.Tick() && fixture.Tick());
        CHECK(recorder.log.View() == "B23 S16 S17 S18 S19 S24 S25 ");

        // 기다리던 step은 그 실행이 취소되면 끝난다.
        const Action one_step[] = {Action::StepOver};
        recorder.Run(one_step);
        fixture.Call("Root");
        Array<VmDebugExecution> waiting(allocator);
        REQUIRE(debugger.Suspended(waiting));
        CHECK(waiting.Size() == 2); // Child와 Root
        REQUIRE(fixture.session.CloseSession());
        CHECK(debugger.Suspended(waiting) && waiting.IsEmpty());
        CHECK(recorder.log.View() == "B23 ");
        CHECK(debugger.Detach());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksDebugger_ReadsStacksAndLocals) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    struct Seen {
        const Fixture* fixture;
        uint32 frames = 0;
        uint32 lines[4] = {};
        uint64 a = 0;
        uint64 b = 0;
        uint64 sum = 0;
        uint64 total = 0;
        uint64 i = 0;
        uint64 count = 0;
        uint64 instance = 1;
    };
    Seen seen;
    seen.fixture = &fixture;
    Recorder recorder(allocator);
    recorder.context = &seen;
    recorder.inspect = [](void* context, VmDebugger& debugger, const VmStop& stop) noexcept {
        Seen& out = *static_cast<Seen*>(context);
        SystemAllocator memory;
        Array<VmDebugFrame> frames(memory);
        CHECK(debugger.Frames(0, frames));
        out.frames = static_cast<uint32>(frames.Size());
        for (usize at = 0; at < frames.Size() && at < 4; ++at) {
            out.lines[at] = frames[at].location.line;
            CHECK(!frames[at].nativeCaller);
        }

        CHECK(!frames.IsEmpty() && frames[0].function == stop.function &&
              frames[0].address == stop.address);
        out.a = Value(debugger, 0, 0, "a");
        out.b = Value(debugger, 0, 0, "b");
        out.sum = Value(debugger, 0, 0, "sum");
        out.total = Value(debugger, 0, 1, "total");
        out.i = Value(debugger, 0, 1, "i");
        out.count = Value(debugger, 0, 1, "count");
        Array<VmDebugLocal> locals(memory);
        CHECK(debugger.Locals(0, 2, locals).Error() == ErrorCode::NotFound);
        CHECK(debugger.Frames(1, frames).Error() == ErrorCode::NotFound);
    };
    VmDebugger debugger(allocator, recorder);
    REQUIRE(debugger.Attach(fixture.session));

    // 마지막 정지(Add(1, 2)의 return 앞 — total 0+0, 0+1, 1+2)의 값이 남는다.
    CHECK(Break(debugger, fixture, 3) == 3);
    const uint64 three[] = {3};
    fixture.Call("Sum", three);
    CHECK(recorder.log.View() == "B3 B3 B3 ");
    CHECK(seen.frames == 2);
    CHECK(seen.lines[0] == 3 && seen.lines[1] == 9);
    CHECK(seen.a == 1 && seen.b == 2 && seen.sum == 3);
    CHECK(seen.total == 1 && seen.i == 2 && seen.count == 3);

    // 선언 앞 문장에서는 그 변수가 없다(다른 값으로 보이지 않는다).
    CHECK(Break(debugger, fixture, 2) == 2);
    recorder.Run({});
    fixture.Call("Sum", three);
    CHECK(seen.sum == ~uint64(0) && seen.a == 1);
}

TEST(SparksDebugger_ReadsSuspendedExecutions) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    Recorder recorder(allocator);
    VmDebugger debugger(allocator, recorder);
    REQUIRE(debugger.Attach(fixture.session));
    fixture.Call("Root");
    Array<VmDebugExecution> waiting(allocator);
    Array<VmDebugFrame> frames(allocator);
    REQUIRE(debugger.Suspended(waiting));
    REQUIRE(waiting.Size() == 2);
    uint32 child = 0;
    uint32 root = 0;
    for (const VmDebugExecution& execution : waiting) {
        REQUIRE(debugger.Frames(execution.stack, frames));
        REQUIRE(frames.Size() == 1);
        CHECK(execution.instance == 0);
        const bool isChild = frames[0].function == fixture.Function("Child");
        CHECK(frames[0].location.line == (isChild ? 17u : 23u));
        (isChild ? child : root) = execution.stack;
    }

    CHECK(Value(debugger, child, 0, "start") == 5);
    CHECK(Value(debugger, root, 0, "before") == 1);
    // 정지한 실행의 지역도 바꿀 수 있다: 재개한 뒤 그 값을 쓴다.
    const uint64 nine[] = {9};
    CHECK(debugger.SetLocal(root, 0, "before", nine));
    CHECK(Break(debugger, fixture, 25) == 25);
    uint64 after = 0;
    recorder.context = &after;
    recorder.inspect = [](void* context, VmDebugger& self, const VmStop&) noexcept {
        *static_cast<uint64*>(context) = Value(self, 0, 0, "after");
    };
    CHECK(fixture.Tick() && fixture.Tick());
    CHECK(recorder.log.View() == "B25 ");
    CHECK(after == 10);
    // 실행 밖에서는 지금 실행의 frame이 없다.
    CHECK(debugger.Frames(0, frames) && frames.IsEmpty());
}

TEST(SparksDebugger_WritesLocals) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build(Program));
        Recorder recorder(allocator);
        recorder.context = &fixture;
        recorder.inspect = [](void* context, VmDebugger& debugger, const VmStop&) noexcept {
            Fixture& self = *static_cast<Fixture*>(context);
            const uint64 hundred[] = {100};
            const uint64 pair[] = {1, 2};
            CHECK(debugger.SetLocal(0, 0, "total", hundred));
            CHECK(debugger.SetLocal(0, 0, "total", pair).Error() == ErrorCode::InvalidArgument);
            CHECK(debugger.SetLocal(0, 0, "none", hundred).Error() == ErrorCode::NotFound);
            CHECK(debugger.SetLocal(0, 5, "total", hundred).Error() == ErrorCode::NotFound);
            // 멈춘 동안 session은 새 실행을 받지 않고, 디버거는 떨어지지 않는다.
            CHECK(self.session.Advance(0.1, 0.1).Error() == ErrorCode::InvalidArgument);
            CHECK(!debugger.Detach());
        };
        VmDebugger debugger(allocator, recorder);
        REQUIRE(debugger.Attach(fixture.session));
        CHECK(Break(debugger, fixture, 12) == 12);
        const uint64 three[] = {3};
        fixture.Call("Sum", three);
        CHECK(fixture.Returned() == 100);

        // 버퍼 지역: 이전 값의 참조를 놓고 새 값을 쥔다. 넘겨준 참조는 실패해도 넘어간다.
        recorder.inspect = [](void* context, VmDebugger& self, const VmStop&) noexcept {
            Fixture& owner = *static_cast<Fixture*>(context);
            SystemAllocator memory;
            Array<VmDebugLocal> locals(memory);
            REQUIRE(self.Locals(0, 0, locals));
            bool greeting = false;
            bool parameter = false;
            for (const VmDebugLocal& local : locals) {
                parameter = parameter || (local.name == "name" && local.parameter);
                if (local.name != "greeting") {
                    continue;
                }

                REQUIRE(local.available && local.buffers.Size() == 1);
                const VmBuffer* buffer = local.buffers[0];
                greeting = StringView(reinterpret_cast<const char*>(buffer->Bytes()),
                                      buffer->count) == "hi you";
                CHECK(local.type == "string");
            }

            CHECK(greeting && parameter);
            auto text = owner.session.Execution().NewString("bye");
            auto lost = owner.session.Execution().NewString("lost");
            REQUIRE(text && lost);
            CHECK(self.SetLocalBuffer(0, 0, "greeting", text.Value()));
            CHECK(self.SetLocalBuffer(0, 0, "none", lost.Value()).Error() == ErrorCode::NotFound);
        };
        CHECK(Break(debugger, fixture, 36) == 36);
        auto you = fixture.session.Execution().NewString("you");
        REQUIRE(you);
        VmBuffer* const arguments[] = {you.Value()};
        fixture.Call("Greet", {}, arguments);
        fixture.session.Execution().Release(you.Value());
        CHECK(fixture.Returned() == 3);
        REQUIRE(fixture.session.Execution().LogCount() == 1);
        CHECK(fixture.session.Execution().LogMessage(0) == "bye");
        fixture.session.Execution().ReleaseReturned();
        CHECK(fixture.session.Execution().LiveBuffers() == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksDebugger_StopsOnFaultsAndPauses) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build(Program));
    Recorder recorder(allocator);
    uint64 big = 0;
    recorder.context = &big;
    recorder.inspect = [](void* context, VmDebugger& debugger, const VmStop& stop) noexcept {
        if (stop.reason == VmStopReason::Fault) {
            CHECK(stop.fault == VmFaultKind::IntegerOverflow);
            *static_cast<uint64*>(context) = Value(debugger, 0, 0, "big");
        }
    };
    VmDebugger debugger(allocator, recorder);
    REQUIRE(debugger.Attach(fixture.session));
    const uint64 one[] = {1};
    // fault에서 멈추고, 이어 가면 fault는 그대로다. step은 끝난 실행과 함께 사라진다.
    const VmStopAction over[] = {VmStopAction::StepOver};
    recorder.Run(over);
    CHECK(fixture.Call("Boom", one).fault.kind == VmFaultKind::IntegerOverflow);
    CHECK(recorder.log.View() == "F30 ");
    CHECK(big == 9223372036854775807u);
    recorder.Run({});
    fixture.Call("Sum", one);
    CHECK(recorder.log.View().IsEmpty());

    debugger.SetStopOnFault(false);
    CHECK(fixture.Call("Boom", one).fault.kind == VmFaultKind::IntegerOverflow);
    CHECK(recorder.log.View().IsEmpty());

    // pause는 다음 문장에서 한 번 멈춘다. breakpoint가 먼저 멈추면 요청은 이루어진 것이고, 거짓
    // 조건이면 남는다.
    debugger.RequestPause();
    fixture.Call("Sum", one);
    CHECK(recorder.log.View() == "P7 ");
    CHECK(Break(debugger, fixture, 7) == 7);
    recorder.Run({});
    debugger.RequestPause();
    fixture.Call("Sum", one);
    CHECK(recorder.log.View() == "B7 ");
    const VmStopAction ignore[] = {VmStopAction::Ignore};
    recorder.Run(ignore);
    debugger.RequestPause();
    fixture.Call("Sum", one);
    CHECK(recorder.log.View() == "B7 P7 ");

    // pause 정지를 받지 않으면(Ignore) 요청은 남아 다음 문장에서 다시 묻는다.
    debugger.ClearBreakpoints();
    const VmStopAction twice[] = {VmStopAction::Ignore, VmStopAction::Ignore};
    recorder.Run(twice);
    debugger.RequestPause();
    fixture.Call("Sum", one);
    CHECK(recorder.log.View() == "P7 P8 P9 ");
}

TEST(SparksDebugger_NestedEntriesAreDeeperFrames) {
    SystemAllocator allocator;
    {
        ReentrantHost host;
        Fixture fixture(allocator, &host);
        REQUIRE(fixture.Build(Classes, Schema));
        Recorder recorder(allocator);
        VmDebugger debugger(allocator, recorder);
        REQUIRE(debugger.Attach(fixture.session));
        using Action = VmStopAction;

        // 필드 초기값에도 멈춘다. 초기값 캡처(this 없는 임시 실행)에서는 멈추지 않는다.
        CHECK(Break(debugger, fixture, 1) == 2);
        VmInitialValues initial(allocator);
        CHECK(fixture.session.CaptureInitialValues(fixture.linked, 0, initial));
        fixture.session.ReleaseInitialValues(initial);
        CHECK(recorder.log.View().IsEmpty());
        VmCallResult init;
        auto door = fixture.session.CreateInstance(DoorHandle, fixture.linked, 0, init);
        REQUIRE(door && init.outcome == VmOutcome::Returned);
        CHECK(recorder.log.View() == "B2 ");

        host.session = &fixture.session;
        host.module = &fixture.linked;
        host.instance = door.Value();
        host.function = fixture.Function("Door.Inner");
        const uint32 outer = fixture.Function("Door.Outer");
        const auto call = [&]() noexcept {
            auto called = fixture.session.Call(door.Value(), fixture.linked, outer, {}, {}, {});
            CHECK(called && called.Value().outcome == VmOutcome::Returned);
        };

        // over는 native 호출 안의 VM 실행도 건너고, into는 들어가고, out은 native를 지나 나온다.
        CHECK(Break(debugger, fixture, 6) == 6);
        const Action over[] = {Action::StepOver};
        recorder.Run(over);
        call();
        CHECK(recorder.log.View() == "B6 S7 ");
        const Action into[] = {Action::StepInto, Action::StepOut};
        recorder.Run(into);
        call();
        CHECK(recorder.log.View() == "B6 S11 S7 ");

        // 안쪽에서 멈추면 바깥 frame까지 보이고 사이가 native 경계다.
        struct Seen {
            uint32 frames = 0;
            bool native[2] = {};
            uint32 lines[2] = {};
            uint64 seven = 0;
            uint64 mine = 0;
        } seen;
        recorder.context = &seen;
        recorder.inspect = [](void* context, VmDebugger& self, const VmStop&) noexcept {
            Seen& out = *static_cast<Seen*>(context);
            SystemAllocator memory;
            Array<VmDebugFrame> frames(memory);
            CHECK(self.Frames(0, frames));
            out.frames = static_cast<uint32>(frames.Size());
            for (usize at = 0; at < frames.Size() && at < 2; ++at) {
                out.native[at] = frames[at].nativeCaller;
                out.lines[at] = frames[at].location.line;
            }

            out.seven = Value(self, 0, 0, "seven");
            out.mine = Value(self, 0, 1, "mine");
        };
        CHECK(Break(debugger, fixture, 12) == 12);
        recorder.Run({});
        call();
        CHECK(recorder.log.View() == "B12 ");
        CHECK(seen.frames == 2);
        CHECK(seen.native[0] && !seen.native[1]);
        CHECK(seen.lines[0] == 12 && seen.lines[1] == 6);
        CHECK(seen.seven == 7 && seen.mine == 1);
        fixture.session.DetachAll();
        CHECK(debugger.Detach());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksDebugger_DetachesWhenTheSessionEnds) {
    SystemAllocator allocator;
    {
        Recorder recorder(allocator);
        VmDebugger debugger(allocator, recorder);
        {
            Fixture fixture(allocator);
            REQUIRE(fixture.Build(Program));
            REQUIRE(debugger.Attach(fixture.session));
            fixture.Call("Root");
            CHECK(debugger.Attached());
        }

        CHECK(!debugger.Attached());
        CHECK(debugger.Detach());
        Array<VmDebugFrame> frames(allocator);
        CHECK(debugger.Frames(0, frames).Error() == ErrorCode::NotFound);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

#else

// Release에는 디버거가 없다: 붙이기를 거부한다.
TEST(SparksDebugger_ReleaseRefusesToAttach) {
    class Silent final : public VmDebugClient {
    public:
        VmStopAction OnStopped(VmDebugger&, const VmStop&) noexcept override {
            return VmStopAction::Continue;
        }

        void OnModuleUnavailable(const VmLinkedModule&, ErrorCode) noexcept override {
        }
    } client;
    SystemAllocator allocator;
    VmSession session(allocator, nullptr);
    VmDebugger debugger(allocator, client);
    CHECK(debugger.Attach(session).Error() == ErrorCode::Unsupported);
    CHECK(!debugger.Attached());
}

#endif

} // namespace sparks_debugger_tests_file
