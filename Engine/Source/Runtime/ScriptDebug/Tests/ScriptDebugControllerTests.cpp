#include <Core/Encoding/Base64.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Atomics.h>
#include <Platform/Fatal.h>
#include <Platform/Process.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <ScriptDebug/ScriptDebugController.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Probe.h>
#include <SparksCompiler/Source.h>
#include <SparksVm/BytecodeFile.h>
#include <TestSupport/Test.h>

#include "ScriptDebugAdapter.h"

// 게임 쪽 디버거 제어기 시험이다(Docs/Design/SparksDebugger.ko.md 5.2·5.3절, DB4). 주 스레드가
// 게임이고 다른 스레드가 adapter다. 순서는 메시지가 만든다(시간에 기대지 않는다).

using namespace rocks;
using namespace rocks::sparks;
using namespace rocks::test::script_debug;
namespace script_debug_controller_tests_file {

namespace {

constexpr StringView Program = R"(struct Hit {
    var Amount = 2.5;
    var Marks: Array<int> = [1, 2];
}

fn Twice(value: int): int {
    let doubled = value * 2;
    return doubled;
}

fn Main(count: int): int {
    let hit = Hit();
    let name = "Ann";
    var total = count;
    total = total + Twice(total);
    Log.Info("${hit.Amount} ${name}");
    return total;
}

fn Broken(count: int): int {
    return Math.Div(1, count);
}
)";

class Host final : public ScriptDebugHost {
public:
    void DescribeWorld(JsonWriter& writer) noexcept override {
        static_cast<void>(writer.Key("name"));
        static_cast<void>(writer.String("Arena"));
    }
};

// 게임이다: 컴파일한 프로그램의 session과 제어기.
struct Game {
    explicit Game(StringView text = Program) noexcept
        : program(text), sources(allocator), diagnostics(allocator),
          compilation(allocator, sources), linked(allocator), session(allocator, nullptr),
          reason(allocator), controller(allocator, pump) {
    }

    ~Game() {
        controller.Close();
    }

    bool Build() noexcept {
        return Compile() && session.AddModule(linked) && controller.Open("Castle", "Test") &&
               controller.Bind(session, host);
    }

    // 컴파일하고 링크만 한다(reload할 새 코드는 다른 Game의 session에 들어간다).
    bool Compile() noexcept {
        auto manifest =
            sources.TryAdd("Game/SparksPackage.json5",
                           R"({ name: "Game", sparks: 1, profile: "full" })", diagnostics);
        auto source = sources.TryAdd("Game/Main.spark", program, diagnostics);
        if (!manifest || !source) {
            return false;
        }

        auto package = compilation.AddPackage(manifest.Value());
        if (!package) {
            return false;
        }

        auto module = compilation.AddModule(package.Value(), source.Value(), "Main.spark");
        if (!module || !compilation.SetKeepLocals(true) || !compilation.Check(diagnostics) ||
            diagnostics.Count() != 0) {
            StringBuilder<1024> text(allocator);
            static_cast<void>(AppendDiagnostics(text, sources, diagnostics));
            platform::WriteDiagnostic(text.View().Data(), text.View().ByteCount());
            return false;
        }

        code = compilation.ModuleBytecode(module.Value());
        VmLinkedModule* const links[] = {&linked};
        return code != nullptr && LinkModule(*code, nullptr, linked, reason) &&
               LinkImports(links, reason);
    }

    VmCallResult Call(StringView name, uint64 argument) noexcept {
        uint32 function = 0;
        while (code->String(code->functions[function].name) != name) {
            ++function;
        }

        const uint64 scalars[] = {argument};
        auto called = session.CallFunction(linked, function, scalars, {}, {});
        CHECK(static_cast<bool>(called));
        return called ? called.Value() : VmCallResult();
    }

    uint64 Returned() noexcept {
        const Span<const uint64> slots = session.Execution().ReturnedSlots();
        return slots.Size() == 1 ? slots[0] : ~uint64(0);
    }

    StringView program;
    SystemAllocator allocator;
    SourceSet sources;
    DiagnosticList diagnostics;
    Compilation compilation;
    VmLinkedModule linked;
    VmSession session;
    StringBuilder<256> reason;
    const BytecodeModule* code = nullptr;
    Host host;
    ScriptDebugEventPump pump;
    ScriptDebugController controller;
};

// program의 line번 줄 5번째 열에서 계산할 expression을 컴파일한 Base64 글자를 text에
// 붙인다(adapter가 하는 일).
void AppendCode(Adapter& at, uint32 line, StringView expression, ProbeKind kind,
                StringBuilderBase& text, StringView program = Program) noexcept {
    Allocator& allocator = at.allocator;
    ProbeSource probe(allocator);
    StringBuilder<128> reason(allocator);
    at.Expect(
        InsertProbe(allocator, program, SourceLocation{line, 5}, expression, probe, reason).IsOk(),
        __LINE__);
    SourceSet sources(allocator);
    DiagnosticList diagnostics(allocator);
    Compilation compilation(allocator, sources);
    auto manifest = sources.TryAdd("Game/SparksPackage.json5",
                                   R"({ name: "Game", sparks: 1, profile: "full" })", diagnostics);
    auto source = sources.TryAdd("Game/Main.spark", probe.text.View(), diagnostics);
    auto package = compilation.AddPackage(manifest.Value());
    auto module = compilation.AddModule(package.Value(), source.Value(), "Main.spark");
    at.Expect(module && compilation.SetProbe(module.Value(), probe.position, kind) &&
                  compilation.Check(diagnostics) && compilation.ProbeBytecode() != nullptr,
              __LINE__);
    if (at.failedLine != 0) {
        return;
    }

    Array<uint8> bytes(allocator);
    Array<char> encoded(allocator);
    at.Expect(WriteBytecodeFile(*compilation.ProbeBytecode(), bytes).IsOk() &&
                  encoded.TryResize(Base64EncodedSize(bytes.Size()).Value()).IsOk() &&
                  TryBase64Encode(bytes.View(), Span<char>(encoded.Data(), encoded.Size())).IsOk(),
              __LINE__);
    text.Append(StringView(encoded.Data(), encoded.Size()));
}

// 15번 줄의 breakpoint 하나를 조건·메시지(비면 없음)와 rest(다른 칸)로 건다.
void BreakAt15(Adapter& at, StringView condition, StringView message, StringView rest,
               int line) noexcept {
    StringBuilder<> request(at.allocator);
    request.Append(R"("command":"setBreakpoints","path":"Main","breakpoints":[{"line":15)");
    request.Append(rest);
    if (!condition.IsEmpty() || !message.IsEmpty()) {
        // 식의 글자는 견주기만 하므로 종류를 적는다.
        request.AppendFormat(R"(,"condition":"{}","message":"{}")",
                             condition.IsEmpty() ? StringView() : StringView("condition"),
                             message.IsEmpty() ? StringView() : StringView("message"));
        request.Append(R"(,"places":[{"line":15,"column":5,"condition":")");
        if (!condition.IsEmpty()) {
            AppendCode(at, 15, condition, ProbeKind::Condition, request);
        }

        request.Append(R"(","message":")");
        if (!message.IsEmpty()) {
            AppendCode(at, 15, message, ProbeKind::Text, request);
        }

        request.Append(R"("}])");
    }

    request.Append("}]");
    const JsonValue lines = at.Must(request.View(), line).Find("lines");
    at.Expect(lines.IsValid() && lines.Size() == 1 && lines.At(0).TryGetUInt64().Value() == 15,
              line);
}

// 멈춘 자리에서 count의 값이다.
void ExpectCount(Adapter& at, StringView value, int line) noexcept {
    const JsonValue locals = at.Must(R"("command":"locals","stack":0,"frame":0)", line);
    at.Expect(Adapter::Field(Adapter::Variable(locals, "count"), "value") == value, line);
}

} // namespace

// 조건이 참일 때만 멈춘다. 식이 fault면 멈추고 까닭을 알린다.
TEST(ScriptDebugController_ConditionsDecideTheStop) {
    Game game;
    REQUIRE(game.Build());
    Adapter adapter([](Adapter& at) noexcept {
        at.Event("started", __LINE__);
        BreakAt15(at, "total == 3 || Math.Div(6, count - 5) == 6", "", "", __LINE__);
        at.Must(R"("command":"start")", __LINE__);
        at.Stopped("breakpoint", 15, __LINE__);
        ExpectCount(at, "3", __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
        const JsonValue why = at.Event("output", __LINE__);
        at.Expect(Adapter::Field(why, "level") == "Error" &&
                      Adapter::Field(why, "path") == "Main" && Adapter::Whole(why, "line") == 15 &&
                      Adapter::Field(why, "text") ==
                          "The condition of this breakpoint could not be evaluated: The "
                          "expression stopped with DivideByZero",
                  __LINE__);
        at.Stopped("breakpoint", 15, __LINE__);
        ExpectCount(at, "5", __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
        at.Stopped("breakpoint", 15, __LINE__);
        ExpectCount(at, "6", __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
    });
    REQUIRE(adapter.Start());
    game.controller.WaitForStart();
    for (uint64 count = 1; count <= 7; ++count) {
        CHECK(game.Call("Main", count).outcome == VmOutcome::Returned);
        CHECK(game.Returned() == count * 3);
    }

    adapter.Finish();
}

// 횟수는 조건이 참인 때만 센다. 같은 breakpoint를 다시 보내도 이어 센다.
TEST(ScriptDebugController_CountsHits) {
    Game game;
    REQUIRE(game.Build());
    Adapter adapter([](Adapter& at) noexcept {
        at.Event("started", __LINE__);
        constexpr StringView Third = R"(,"hit":{"test":"%","count":3})";
        BreakAt15(at, "count > 2", "", Third, __LINE__);
        at.Must(R"("command":"start")", __LINE__);
        at.Stopped("breakpoint", 15, __LINE__);
        ExpectCount(at, "5", __LINE__);
        BreakAt15(at, "count > 2", "", Third, __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
        at.Stopped("breakpoint", 15, __LINE__);
        ExpectCount(at, "8", __LINE__);
        // 다른 횟수는 처음부터 센다.
        BreakAt15(at, "", "", R"(,"hit":{"test":">=","count":2})", __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
        at.Stopped("breakpoint", 15, __LINE__);
        ExpectCount(at, "10", __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
    });
    REQUIRE(adapter.Start());
    game.controller.WaitForStart();
    for (uint64 count = 1; count <= 10; ++count) {
        CHECK(game.Call("Main", count).outcome == VmOutcome::Returned);
    }

    adapter.Finish();
}

// 로그 breakpoint는 글자를 남기고 멈추지 않는다. 그 줄에서 끝난 step은 멈춘다.
TEST(ScriptDebugController_LogsWithoutStopping) {
    Game game;
    REQUIRE(game.Build());
    Adapter adapter([](Adapter& at) noexcept {
        at.Event("started", __LINE__);
        BreakAt15(at, "count != 2", "\"total is ${total}\"", "", __LINE__);
        at.Must(R"("command":"start")", __LINE__);
        const JsonValue first = at.Event("output", __LINE__);
        at.Expect(Adapter::Field(first, "text") == "total is 1" &&
                      Adapter::Field(first, "category") == "Breakpoint" &&
                      Adapter::Whole(first, "line") == 15,
                  __LINE__);
        at.Expect(Adapter::Field(at.Event("output", __LINE__), "text") == "total is 3", __LINE__);
        at.Must(R"("command":"setBreakpoints","path":"Main","breakpoints":[{"line":14}])",
                __LINE__);
    });
    REQUIRE(adapter.Start());
    game.controller.WaitForStart();
    for (uint64 count = 1; count <= 3; ++count) {
        CHECK(game.Call("Main", count).outcome == VmOutcome::Returned);
    }

    // adapter의 마지막 요청은 다음 프레임이 답한다.
    while (adapter.thread.WaitForCompletion(0) != platform::WaitResult::Signaled) {
        game.controller.Poll();
    }

    adapter.Finish();
}

// step이 로그 breakpoint의 줄에서 끝나면 글자를 남기고 멈춘다.
TEST(ScriptDebugController_StepsEndOnALogBreakpoint) {
    Game game;
    REQUIRE(game.Build());
    Adapter adapter([](Adapter& at) noexcept {
        at.Event("started", __LINE__);
        StringBuilder<> request(at.allocator);
        request.Append(R"("command":"setBreakpoints","path":"Main","breakpoints":[{"line":14},)");
        request.Append(R"({"line":15,"condition":"","message":"m","places":[{"line":15,)");
        request.Append(R"("column":5,"condition":"","message":")");
        AppendCode(at, 15, "\"at ${count}\"", ProbeKind::Text, request);
        request.Append(R"("}]}])");
        at.Must(request.View(), __LINE__);
        at.Must(R"("command":"start")", __LINE__);
        at.Stopped("breakpoint", 14, __LINE__);
        at.Must(R"("command":"stepOver")", __LINE__);
        at.Expect(Adapter::Field(at.Event("output", __LINE__), "text") == "at 5", __LINE__);
        at.Stopped("step", 15, __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
    });
    REQUIRE(adapter.Start());
    game.controller.WaitForStart();
    CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
    adapter.Finish();
}

// 로그 breakpoint의 한 줄은 16 KiB까지다. 글자 가운데에서 자르지 않는다.
TEST(ScriptDebugController_ShortensLongMessages) {
    Game game;
    REQUIRE(game.Build());
    Adapter adapter([](Adapter& at) noexcept {
        at.Event("started", __LINE__);
        // 세 byte 글자라 16,384가 글자의 가운데다.
        StringBuilder<> message(at.allocator);
        message.Append("\"");
        for (uint32 count = 0; count < 6'000; ++count) {
            message.Append("가");
        }

        message.Append("\"");
        BreakAt15(at, "", message.View(), "", __LINE__);
        at.Must(R"("command":"start")", __LINE__);
        const StringView text = Adapter::Field(at.Event("output", __LINE__), "text");
        at.Expect(text.ByteCount() == 16'383 && text.IsValidUtf8(), __LINE__);
    });
    REQUIRE(adapter.Start());
    game.controller.WaitForStart();
    CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
    adapter.Finish();
}

constexpr StringView BeforeReload = R"(@test async fn Waits() {
    let kept = 11;
    await NextTick();
    Log.Info("${kept}");
}
)";
constexpr StringView AfterReload = R"(// changed
@test async fn Waits() {
    let kept = 11;
    await NextTick();
    Log.Info("${kept}");
}
)";

// line번 줄에 `kept == 11` 조건을 건다. 식은 program으로 컴파일한 것이다.
void BreakWhenKept(Adapter& at, uint32 line, StringView program, int from) noexcept {
    StringBuilder<> request(at.allocator);
    request.AppendFormat(R"("command":"setBreakpoints","path":"Main","breakpoints":[{{"line":{},)",
                         line);
    request.AppendFormat(R"("condition":"c","message":"","places":[{{"line":{},"column":5,)", line);
    request.Append(R"("condition":")");
    AppendCode(at, line, "kept == 11", ProbeKind::Condition, request, program);
    request.Append(R"("}]}])");
    at.Must(request.View(), from);
}

// 조건은 컴파일한 코드를 도는 실행에서만 계산한다. 새 코드는 adapter가 다시 보낼 때까지 쉬고, 다시
// 보낸 뒤에 옛 코드를 도는 실행은 까닭과 함께 멈춘다.
TEST(ScriptDebugController_ConditionsFollowTheReload) {
    Game fresh(AfterReload); // session이 끝까지 쥐므로 game보다 오래 산다
    Game game(BeforeReload);
    REQUIRE(game.Build() && fresh.Compile());
    Adapter adapter([](Adapter& at) noexcept {
        at.Event("started", __LINE__);
        BreakWhenKept(at, 4, BeforeReload, __LINE__);
        at.Must(R"("command":"start")", __LINE__);
        at.Event("modules", __LINE__);
        // 새 코드의 4번 줄(await)은 쉬었다. 옛 실행의 4번 줄은 옛 식으로 계산한다.
        at.Stopped("breakpoint", 4, __LINE__);
        BreakWhenKept(at, 5, AfterReload, __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
        const JsonValue why = at.Event("output", __LINE__);
        at.Expect(Adapter::Field(why, "text") ==
                      "The expression of this breakpoint could not be evaluated: this execution "
                      "still runs the code from before the last reload",
                  __LINE__);
        at.Stopped("breakpoint", 5, __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
        at.Stopped("breakpoint", 5, __LINE__); // 새 실행이다. 까닭 없이 멈춘다
        at.Must(R"("command":"continue")", __LINE__);
    });
    REQUIRE(adapter.Start());
    game.controller.WaitForStart();
    const auto run = [&game](const VmLinkedModule& module) noexcept {
        auto called = game.session.CallFunction(module, 0, {}, {}, {});
        CHECK(called && called.Value().outcome == VmOutcome::Suspended);
    };
    run(game.linked);
    VmReloadPlan plan(game.allocator);
    REQUIRE(game.session.PlanReload(game.linked, fresh.linked, VmReloadExecutions::Keep, plan,
                                    game.reason));
    REQUIRE(game.session.ApplyReload(plan));
    game.controller.Poll();
    run(fresh.linked);
    REQUIRE(game.session.Advance(1.0 / 60.0, 1.0 / 60.0));
    adapter.Finish();
    game.controller.Close();
}

// 멈춘 자리에서 식을 계산하고 결과를 펼친다. 펼친 값은 이어 가면 끝난다.
TEST(ScriptDebugController_EvaluatesExpressions) {
    Game game;
    REQUIRE(game.Build());
    Adapter adapter([](Adapter& at) noexcept {
        String hash(at.allocator);
        at.Expect(hash.TryAssign(Adapter::Field(at.Event("started", __LINE__).Find("modules").At(0),
                                                "hash"))
                      .IsOk(),
                  __LINE__);
        const JsonValue lines =
            at.Must(R"("command":"matchLines","path":"Main","lines":[14,15,99])", __LINE__);
        at.Expect(Adapter::Field(lines, "hash") == hash.View() && lines.Find("lines").Size() == 3 &&
                      lines.Find("lines").At(1).Size() == 1 &&
                      Adapter::Whole(lines.Find("lines").At(1).At(0), "line") == 15 &&
                      Adapter::Whole(lines.Find("lines").At(1).At(0), "column") == 5 &&
                      lines.Find("lines").At(2).Size() == 0,
                  __LINE__);
        const JsonValue none =
            at.Must(R"("command":"matchLines","path":"None","lines":[1])", __LINE__);
        at.Expect(Adapter::Field(none, "hash").IsEmpty() && none.Find("lines").At(0).Size() == 0,
                  __LINE__);
        BreakAt15(at, "", "", "", __LINE__);
        at.Must(R"("command":"start")", __LINE__);
        at.Stopped("breakpoint", 15, __LINE__);
        const auto evaluate = [&](StringView expression) noexcept {
            StringBuilder<> request(at.allocator);
            request.AppendFormat(R"("command":"evaluate","stack":0,"frame":0,"hash":"{}","code":")",
                                 hash.View());
            AppendCode(at, 15, expression, ProbeKind::Value, request);
            request.Append("\"");
            return at.Ask(request.View());
        };
        at.Expect(Adapter::Field(evaluate("total * 2 + (hit.Marks[1] ?? 0)").Find("variable"),
                                 "value") == "12",
                  __LINE__);
        at.Expect(Adapter::Field(evaluate("Math.Div(total, total - 5)"), "error") ==
                      "The expression stopped with DivideByZero",
                  __LINE__);
        const JsonValue hit = evaluate("(hit)").Find("variable");
        at.Expect(Adapter::Whole(hit, "children") == 2 && Adapter::Whole(hit, "ref") == 1,
                  __LINE__);
        const JsonValue members =
            at.Must(R"("command":"children","ref":1,"first":0,"count":9)", __LINE__);
        at.Expect(Adapter::Field(Adapter::Variable(members, "Marks"), "value") == "2 items",
                  __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
    });
    REQUIRE(adapter.Start());
    game.controller.WaitForStart();
    CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
    CHECK(game.Returned() == 15);
    adapter.Finish();
}

TEST(ScriptDebugController_StopsStepsAndReadsValues) {
    Game game;
    REQUIRE(game.Build());
    Adapter adapter([](Adapter& at) noexcept {
        const JsonValue started = at.Event("started", __LINE__);
        const JsonValue modules = started.Find("modules");
        at.Expect(modules.Size() == 1 && Adapter::Field(modules.At(0), "path") == "Main" &&
                      Adapter::Field(modules.At(0), "hash").ByteCount() == BytecodeHashBytes * 2,
                  __LINE__);
        at.Expect(at.peer.project.View() == "Castle", __LINE__);
        // 15번은 문장, 10번은 함수 밖, 99번은 파일 밖이다.
        const JsonValue lines =
            at.Must(
                  R"("command":"setBreakpoints","path":"Main","breakpoints":[{"line":15},{"line":10},{"line":99}])",
                  __LINE__)
                .Find("lines");
        at.Expect(lines.Size() == 3 && lines.At(0).TryGetUInt64().Value() == 15 &&
                      lines.At(1).TryGetUInt64().Value() == 0 &&
                      lines.At(2).TryGetUInt64().Value() == 0,
                  __LINE__);
        // 도는 동안에는 값을 볼 수 없다.
        at.Expect(Adapter::Field(at.Ask(R"("command":"locals","stack":0,"frame":0)"), "error") ==
                      "The game is running",
                  __LINE__);
        at.Must(R"("command":"start")", __LINE__);

        at.Stopped("breakpoint", 15, __LINE__);
        const JsonValue frames =
            at.Must(R"("command":"frames","stack":0,"first":0,"count":20)", __LINE__);
        at.Expect(Adapter::Whole(frames, "total") == 1 &&
                      Adapter::Field(frames.Find("frames").At(0), "function") == "Main",
                  __LINE__);
        const JsonValue locals = at.Must(R"("command":"locals","stack":0,"frame":0)", __LINE__);
        at.Expect(Adapter::Field(Adapter::Variable(locals, "total"), "value") == "5" &&
                      Adapter::Field(Adapter::Variable(locals, "total"), "type") == "int" &&
                      Adapter::Field(Adapter::Variable(locals, "name"), "value") == "\"Ann\"",
                  __LINE__);
        const uint64 hit = Adapter::Whole(Adapter::Variable(locals, "hit"), "ref");
        at.Expect(Adapter::Whole(Adapter::Variable(locals, "hit"), "children") == 2, __LINE__);
        at.Expect(hit == 1, __LINE__);
        const JsonValue members =
            at.Must(R"("command":"children","ref":1,"first":0,"count":100)", __LINE__);
        at.Expect(Adapter::Field(Adapter::Variable(members, "Amount"), "value") == "2.5" &&
                      Adapter::Field(Adapter::Variable(members, "Marks"), "value") == "2 items" &&
                      Adapter::Whole(Adapter::Variable(members, "Marks"), "ref") == 2,
                  __LINE__);
        const JsonValue marks =
            at.Must(R"("command":"children","ref":2,"first":1,"count":100)", __LINE__);
        at.Expect(marks.Find("variables").Size() == 1 &&
                      Adapter::Field(Adapter::Variable(marks, "[1]"), "value") == "2",
                  __LINE__);
        at.Expect(Adapter::Field(at.Must(R"("command":"world")", __LINE__).Find("world"), "name") ==
                      "Arena",
                  __LINE__);
        at.Expect(at.Must(R"("command":"executions")", __LINE__).Find("executions").Size() == 0,
                  __LINE__);

        // 값을 바꾼다.
        at.Must(R"("command":"setLocal","stack":0,"frame":0,"name":"total","value":"7")", __LINE__);
        const JsonValue renamed =
            at.Must(R"("command":"setLocal","stack":0,"frame":0,"name":"name","value":"\"B\\n\"")",
                    __LINE__);
        at.Expect(Adapter::Field(renamed.Find("variable"), "value") == R"("B\n")", __LINE__);
        at.Must(R"("command":"stepInto")", __LINE__);
        at.Stopped("step", 7, __LINE__);
        at.Expect(Adapter::Field(at.Ask(R"("command":"children","ref":1,"first":0,"count":1)"),
                                 "error") == "This value belongs to an earlier stop",
                  __LINE__);
        at.Must(R"("command":"stepOver")", __LINE__);
        at.Stopped("step", 8, __LINE__);
        at.Must(R"("command":"stepOut")", __LINE__);
        at.Stopped("step", 16, __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
    });
    REQUIRE(adapter.Start());
    game.controller.WaitForStart();
    CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
    CHECK(game.Returned() == 21);
    CHECK(!game.controller.IsStopped());
    adapter.Finish();
    CHECK(game.session.Execution().LogMessage(0) == "2.5 B\n");
}

// 잘못된 요청은 까닭과 함께 거절하고 연결은 그대로다.
TEST(ScriptDebugController_RefusesWrongRequests) {
    Game game;
    REQUIRE(game.Build());
    Adapter adapter([](Adapter& at) noexcept {
        at.Event("started", __LINE__);
        struct Case {
            StringView request;
            StringView error;
        };
        const Case cases[] = {
            {R"("command":"dance")", "The game does not know this request"},
            {R"("command":"setBreakpoints","lines":[1])", "'path' must be text"},
            {R"("command":"setBreakpoints","path":"a")", "'breakpoints' must be an array"},
            {R"("command":"setBreakpoints","path":"a","breakpoints":[7])",
             "Every breakpoint must be an object"},
            {R"("command":"setBreakpoints","path":"a","breakpoints":[{"line":0}])",
             "Every line must be a positive integer"},
            {R"("command":"setBreakpoints","path":"a","breakpoints":[{"line":"x"}])",
             "Every line must be a positive integer"},
            {R"("command":"setBreakpoints","path":"a","breakpoints":[{"line":1,"hit":{"test":"!","count":1}}])",
             "The hit condition of a breakpoint is wrong"},
            {R"("command":"setBreakpoints","path":"a","breakpoints":[{"line":1,"hit":{"test":">","count":0}}])",
             "The hit condition of a breakpoint is wrong"},
            {R"("command":"setBreakpoints","path":"a","breakpoints":[{"line":1,"condition":"true"}])",
             "A breakpoint with an expression needs its places"},
            {R"("command":"setBreakpoints","path":"a","breakpoints":[{"line":1,"condition":"x","places":[{"line":1}]}])",
             "Every place needs a line and a column"},
            {R"("command":"setBreakpoints","path":"a","breakpoints":[{"line":1,"condition":"x","places":[{"line":1,"column":1,"condition":"!"}]}])",
             "The compiled expression is not Base64"},
            {R"("command":"setBreakpoints","path":"a","breakpoints":[{"line":1,"condition":"x","places":[{"line":1,"column":1,"condition":"QUJDRA=="}]}])",
             "The compiled expression was rejected (bad-magic)"},
            {R"("command":"setBreakpoints","path":"Main","hash":"old","breakpoints":[])",
             "The game has loaded other code for this module"},
            {R"("command":"matchLines","path":"Main")", "'lines' must be an array"},
            {R"("command":"matchLines","path":"Main","lines":[0])",
             "Every line must be a positive integer"},
            {R"("command":"setStopOnFault")", "'enabled' must be true or false"},
            {R"("command":"continue")", "The game is running"}};
        for (const Case& entry : cases) {
            const JsonValue answer = at.Ask(entry.request);
            at.Expect(!Adapter::IsOk(answer) && Adapter::Field(answer, "error") == entry.error,
                      __LINE__);
        }

        // 요청이 아닌 메시지에는 답이 없다. 다음 요청은 그대로 답한다.
        at.Expect(static_cast<bool>(at.link.Write("not json")), __LINE__);
        at.Expect(static_cast<bool>(at.link.Write("[1]")), __LINE__);
        at.Expect(static_cast<bool>(at.link.Write(R"({"command":"start"})")), __LINE__);
        at.Must(R"("command":"setBreakpoints","path":"Main","breakpoints":[{"line":15}])",
                __LINE__);
        at.Must(R"("command":"start")", __LINE__);
        at.Stopped("breakpoint", 15, __LINE__);
        const Case stopped[] = {
            {R"("command":"frames","stack":0)", "'first' must be a non-negative integer"},
            {R"("command":"frames","stack":9,"first":0,"count":1)", "This execution has ended"},
            {R"("command":"locals","stack":0,"frame":9)", "This frame has ended"},
            {R"("command":"locals","stack":0,"frame":-1)",
             "'frame' must be a non-negative integer"},
            {R"("command":"evaluate","stack":0,"frame":0,"code":"")", "'hash' must be text"},
            {R"("command":"evaluate","stack":0,"frame":0,"hash":"")", "'code' must be text"},
            {R"("command":"evaluate","stack":0,"frame":9,"hash":"","code":"")",
             "This frame has ended"},
            {R"("command":"evaluate","stack":0,"frame":0,"hash":"old","code":"")",
             "This frame runs other code than the source"},
            {R"("command":"children","ref":0,"first":0,"count":1)",
             "This value belongs to an earlier stop"},
            {R"("command":"setLocal","stack":0,"frame":0,"name":"nobody","value":"1")",
             "This variable has no value here"},
            {R"("command":"setLocal","stack":0,"frame":0,"name":"total","value":"many")",
             "The text is not a value of the variable's type"},
            {R"("command":"setLocal","stack":0,"frame":0,"name":"name","value":"\"open")",
             "The text has a wrong escape or an open quote"},
            {R"("command":"setLocal","stack":0,"frame":0,"name":"hit","value":"1")",
             "Only bool, number, enum and string variables can be changed"}};
        for (const Case& entry : stopped) {
            const JsonValue answer = at.Ask(entry.request);
            at.Expect(!Adapter::IsOk(answer) && Adapter::Field(answer, "error") == entry.error,
                      __LINE__);
        }

        at.Must(R"("command":"continue")", __LINE__);
    });
    REQUIRE(adapter.Start());
    game.controller.WaitForStart();
    CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
    CHECK(game.Returned() == 15);
    adapter.Finish();
}

TEST(ScriptDebugController_StopsOnFaultOnlyWhenAsked) {
    Game game;
    REQUIRE(game.Build());
    Adapter adapter([](Adapter& at) noexcept {
        at.Event("started", __LINE__);
        at.Must(R"("command":"start")", __LINE__);
        const JsonValue fault = at.Event("stopped", __LINE__);
        at.Expect(Adapter::Field(fault, "reason") == "fault" &&
                      Adapter::Field(fault, "fault") == "DivideByZero" &&
                      Adapter::Whole(fault, "line") == 21,
                  __LINE__);
        at.Must(R"("command":"setStopOnFault","enabled":false)", __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
    });
    REQUIRE(adapter.Start());
    game.controller.WaitForStart();
    CHECK(game.Call("Broken", 0).outcome == VmOutcome::Faulted);
    CHECK(game.Call("Broken", 0).outcome == VmOutcome::Faulted); // 멈추지 않는다
    adapter.Finish();
}

// 멈춘 채로 디버거가 사라지면 게임은 이어 가고 다시 멈추지 않는다. 다음 디버거는 새로 붙는다.
TEST(ScriptDebugController_ContinuesWhenTheDebuggerDisappears) {
    Game game;
    REQUIRE(game.Build());
    for (uint32 round = 0; round < 2; ++round) {
        Adapter adapter([](Adapter& at) noexcept {
            at.Event("started", __LINE__);
            at.Must(
                R"("command":"setBreakpoints","path":"Main","breakpoints":[{"line":15},{"line":7}])",
                __LINE__);
            at.Must(R"("command":"start")", __LINE__);
            at.Stopped("breakpoint", 15, __LINE__);
        });
        REQUIRE(adapter.Start());
        game.controller.WaitForStart();
        CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
        CHECK(game.Returned() == 15);
        adapter.Finish();
        CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
        game.controller.Poll();
    }
}

// 게임을 끝내려는 프로그램은 멈춘 실행을 이어 가게 한다.
TEST(ScriptDebugController_AbandonEndsTheStop) {
    Game game;
    class QuittingPump final : public ScriptDebugPump {
    public:
        void Stopped(const ScriptDebugStop& stop) noexcept override {
            ++stops;
            waited = stop.waiting;
            line = stop.line;
            atMain = stop.path == "Main";
            faulted = !stop.fault.IsEmpty();
        }

        bool Wait() noexcept override {
            static_cast<void>(inner.Wait());
            return !quitting;
        }

        void Wake() noexcept override {
            inner.Wake();
        }

        void Resumed(uint64) noexcept override {
            ++resumes;
        }

        ScriptDebugEventPump inner;
        bool quitting = false;
        uint32 stops = 0;
        uint32 resumes = 0;
        uint32 line = 0;
        bool waited = false;
        bool atMain = false;
        bool faulted = false;
    };
    QuittingPump pump;
    REQUIRE(game.Build());
    game.controller.Close();
    ScriptDebugController controller(game.allocator, pump);
    REQUIRE(controller.Open("Castle", "Test") && controller.Bind(game.session, game.host));
    CHECK(controller.Bind(game.session, game.host).Error() == ErrorCode::WrongContext);
    Adapter adapter([](Adapter& at) noexcept {
        at.Event("started", __LINE__);
        at.Must(
            R"("command":"setBreakpoints","path":"Main","breakpoints":[{"line":15},{"line":7}])",
            __LINE__);
        at.Must(R"("command":"start")", __LINE__);
        at.Stopped("breakpoint", 15, __LINE__);
        // 이 요청이 게임을 깨운다. 게임은 답하기 전에 이어 간다.
        at.Expect(static_cast<bool>(at.link.Write(R"({"id":9,"command":"world"})")), __LINE__);
        at.Event("continued", __LINE__);
        at.Event("ended", __LINE__);
    });
    REQUIRE(adapter.Start());
    controller.WaitForStart();
    CHECK(pump.stops == 1 && pump.resumes == 1 && pump.waited);
    pump.quitting = true;
    CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
    CHECK(!pump.waited && pump.atMain && pump.line == 15 && !pump.faulted);
    CHECK(pump.stops == 2 && pump.resumes == 2);
    CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned); // 다시 멈추지 않는다
    CHECK(pump.stops == 2);
    controller.Unbind();
    adapter.Finish();

    // 디버거가 붙기를 기다리는 동안 끝내도 같다.
    REQUIRE(controller.Bind(game.session, game.host));
    pump.Wake();
    controller.WaitForStart(true);
    CHECK(pump.stops == 3 && pump.resumes == 3);
}

// 시작하라고 하고 바로 떠난 디버거도 기다림을 끝낸다: 요청과 끊김이 Poll 한 번에 함께 온다.
// 시작하라고 하지 않고 떠났으면 다음 디버거를 기다린다.
TEST(ScriptDebugController_StartThenLeaveEndsTheWait) {
    // 읽는 스레드가 붙음·요청·끊김을 모두 큐에 넣은 뒤에만 게임이 큐를 본다.
    class GatedPump final : public ScriptDebugPump {
    public:
        void Stopped(const ScriptDebugStop&) noexcept override {
            ++stops;
        }

        bool Wait() noexcept override {
            if (++waits == 1 && adapter != nullptr) {
                Fill();
                return true;
            }

            return false; // 더 기다리면 그만둔다
        }

        void Wake() noexcept override {
            if (queued.FetchAdd<platform::MemoryOrder::AcquireRelease>(1) + 1 == expected) {
                full.Signal();
            }
        }

        void Fill() noexcept {
            CHECK(adapter->Start());
            CHECK(full.Wait(PatienceMs) == platform::WaitResult::Signaled);
        }

        Adapter* adapter = nullptr;
        platform::ManualResetEvent full;
        platform::Atomic<uint32> queued{0};
        uint32 expected = 0;
        uint32 stops = 0;
        uint32 waits = 0;
    };

    const auto wait = [](GatedPump& pump, bool starts, bool before) noexcept {
        Game game;
        REQUIRE(game.Build());
        game.controller.Close();
        ScriptDebugController controller(game.allocator, pump);
        REQUIRE(controller.Open("Castle", "Test") && controller.Bind(game.session, game.host));
        Adapter starting([](Adapter& at) noexcept {
            at.Expect(static_cast<bool>(at.link.Write(R"({"id":1,"command":"start"})")), __LINE__);
        });
        Adapter leaving([](Adapter&) noexcept {});
        Adapter& adapter = starts ? starting : leaving;
        pump.expected = starts ? 3 : 2;
        pump.adapter = &adapter;
        if (before) {
            pump.Fill();
            pump.adapter = nullptr;
        }

        controller.WaitForStart(true);
        CHECK(!controller.IsAttached());
        controller.Close();
        adapter.Finish();
    };

    GatedPump during;
    wait(during, true, false);
    CHECK(during.stops == 1 && during.waits == 1);

    GatedPump before;
    wait(before, true, true);
    CHECK(before.stops == 0 && before.waits == 0);

    GatedPump unasked;
    wait(unasked, false, false);
    CHECK(unasked.stops == 1 && unasked.waits == 2);
}

// 프로그램의 Resume은 breakpoint를 둔 채 이어 가고 디버거에 알린다. 기다리는 중이면 그만 기다린다.
TEST(ScriptDebugController_ContinuesWithoutTheDebugger) {
    Game game;
    class ResumingPump final : public ScriptDebugPump {
    public:
        void Stopped(const ScriptDebugStop&) noexcept override {
            ++stops;
        }

        bool Wait() noexcept override {
            if (resume) {
                controller->Continue();
                controller->Continue(); // 두 번 눌러도 한 번이다
                return true;
            }

            static_cast<void>(inner.Wait());
            return true;
        }

        void Wake() noexcept override {
            inner.Wake();
        }

        ScriptDebugEventPump inner;
        ScriptDebugController* controller = nullptr;
        bool resume = false;
        uint32 stops = 0;
    };
    ResumingPump pump;
    REQUIRE(game.Build());
    game.controller.Close();
    ScriptDebugController controller(game.allocator, pump);
    pump.controller = &controller;
    controller.Continue(); // 묶이기 전에는 할 일이 없다
    REQUIRE(controller.Open("Castle", "Test") && controller.Bind(game.session, game.host));

    // 디버거가 붙지 않았다.
    pump.resume = true;
    controller.WaitForStart(true);
    CHECK(pump.stops == 1);
    pump.resume = false;

    Adapter adapter([](Adapter& at) noexcept {
        at.Event("started", __LINE__);
        at.Must(R"("command":"setBreakpoints","path":"Main","breakpoints":[{"line":15}])",
                __LINE__);
        at.Must(R"("command":"start")", __LINE__);
        for (uint32 call = 0; call < 2; ++call) {
            at.Stopped("breakpoint", 15, __LINE__);
            at.Event("continued", __LINE__);
        }

        at.Event("ended", __LINE__);
    });
    REQUIRE(adapter.Start());
    controller.WaitForStart(true);
    const uint32 before = pump.stops;
    pump.resume = true;
    CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
    CHECK(game.Returned() == 15);
    CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned); // breakpoint가 남아 다시 멈춘다
    CHECK(pump.stops == before + 2 && !controller.IsStopped());
    controller.Unbind();
    adapter.Finish();
}

// 편집기에 한 번 붙은 디버거는 게임을 다시 시작해도 그대로다. 요청 없는 동안 로그는 이어서 간다.
TEST(ScriptDebugController_StaysAttachedAcrossGames) {
    Game game;
    REQUIRE(game.Build());
    Adapter adapter([](Adapter& at) noexcept {
        at.Event("started", __LINE__);
        at.Must(R"("command":"start")", __LINE__);
        const JsonValue line = at.Event("output", __LINE__);
        at.Expect(Adapter::Field(line, "level") == "Warning" &&
                      Adapter::Field(line, "category") == "Game" &&
                      Adapter::Field(line, "text") == "문이 \"열렸다\"",
                  __LINE__);
        at.Event("ended", __LINE__);
        at.Event("started", __LINE__);
        at.Must(R"("command":"setBreakpoints","path":"Main","breakpoints":[{"line":17}])",
                __LINE__);
        at.Must(R"("command":"start")", __LINE__);
        at.Stopped("breakpoint", 17, __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
    });
    game.controller.WriteLog("Warning", "Game", "아무도 없다"); // 버린다
    REQUIRE(adapter.Start());
    game.controller.WaitForStart();
    game.controller.WriteLog("Warning", "Game", "문이 \"열렸다\"");
    game.controller.Unbind();
    CHECK(!game.controller.IsBound());
    game.controller.Unbind();
    REQUIRE(game.controller.Bind(game.session, game.host));
    game.controller.WaitForStart();
    CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
    adapter.Finish();
}

// pause는 도는 실행에 바로 닿는다: 답을 기다리는 동안 게임 스레드는 요청을 꺼내지 않는다.
TEST(ScriptDebugController_PauseReachesARunningScript) {
    Game game;
    REQUIRE(game.Build());
    Adapter adapter([](Adapter& at) noexcept {
        at.Event("started", __LINE__);
        at.Must(R"("command":"start")", __LINE__);
        // 답과 정지 알림의 순서는 정해져 있지 않다(게임 스레드가 아직 Poll 안일 수 있다).
        const auto pause = [&at](StringView request, uint64 id) noexcept {
            at.Expect(static_cast<bool>(at.link.Write(request)), __LINE__);
            bool answered = false;
            bool stopped = false;
            for (uint32 index = 0; index < 2; ++index) {
                const JsonValue message = at.Next();
                answered = answered || Adapter::Whole(message, "id") == id;
                stopped = stopped || (Adapter::Field(message, "event") == "stopped" &&
                                      Adapter::Field(message, "reason") == "pause");
            }

            at.Expect(answered && stopped, __LINE__);
        };
        pause(R"({"id":1001,"command":"pause"})", 1001);
        // 멈춘 동안의 pause는 다시 멈추게 하지 않는다.
        at.Must(R"("command":"pause")", __LINE__);
        at.Must(R"("command":"continue")", __LINE__);
        // 이어 가라는 답 바로 뒤에 보낸 pause도 잃지 않는다. 되풀이해도 요청 하나에 한 번 멈춘다.
        for (uint32 round = 0; round < 50; ++round) {
            StringBuilder<64> request(at.allocator);
            request.AppendFormat("{{\"id\":{},\"command\":\"pause\"}}", 2000 + round);
            pause(request.View(), 2000 + round);
            at.Must(R"("command":"continue")", __LINE__);
        }
    });
    REQUIRE(adapter.Start());
    game.controller.WaitForStart();
    // 디버거가 끝날 때까지 프레임(Poll과 실행)을 되풀이한다.
    uint32 runs = 0;
    while (adapter.thread.WaitForCompletion(0) != platform::WaitResult::Signaled) {
        game.controller.Poll();
        CHECK(game.Call("Main", 5).outcome == VmOutcome::Returned);
        ++runs;
    }

    CHECK(runs != 0);
    adapter.Finish();
}

} // namespace script_debug_controller_tests_file
