#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Probe.h>
#include <SparksCompiler/Source.h>
#include <SparksVm/VmDebugger.h>
#include <SparksVm/VmSession.h>
#include <SparksVm/VmValueView.h>
#include <TestSupport/Test.h>

// 디버거 식 시험이다(Docs/Design/SparksDebugger.ko.md 6.3절, DB5): 멈춘 자리에서 보이는 이름과
// 좁힘, 다른 모듈의 타입, 막는 일(쓰기·대기·생성), 원문에 넣는 규칙, 게임 상태를 바꾸지 않음.
// 프로그램을 멈춰 진짜 레지스터로 계산한다.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_probe_tests_file {

#if !ROCKS_BUILD_RELEASE

namespace {

constexpr StringView Shapes = R"(enum Element {
    Fire,
    Ice
}

struct Grade {
    var Level = 3;
}

struct Hit {
    var Amount = 2.5;
    var Kind = Element.Ice;
    var Ranks: Array<Grade> = [Grade()];

    @pure fn Twice(): float {
        return Amount * 2.0;
    }
}

@pure fn Half(value: float): float {
    return value * 0.5;
}

fn Loud(value: int): int {
    Log.Info("loud");
    return value;
}
)";

// 멈추는 줄에는 이름을 붙여 둔다(LineOf가 찾는다).
constexpr StringView Main = R"(import Shapes;

struct Box {
    var Count = 4;

    fn Grow(by: int): int {
        let grown = Count + by;
        return grown; // inside
    }

    @pure fn Next(): int {
        return Count + 1;
    }
}

fn Inner(depth: int): int {
    let deep = depth * 10;
    return deep; // inner
}

fn Show(count: int, name: string): int {
    let hit = Hit(Amount: 9.0);
    let list = [10, 20, 30];
    let table: Map<string, int> = ["one": 1];
    let maybe: int? = count;
    let nothing: int? = null;
    let box = Box();
    var total = count;
    if (let inner = maybe) {
        total += inner; // narrowed
    }

    total += Inner(total); // outer
    total += box.Grow(2);
    Log.Info("${name} ${hit.Amount} ${list.Count} ${table.Count} ${nothing ?? 0}");
    return total; // last
}

fn Roll(): int {
    let first = Random.Int(0, 1000000);
    let second = Random.Int(0, 1000000); // roll
    return first + second;
}

@test async fn Waits() {
    let kept = 11;
    await NextTick();
    Log.Info("${kept}"); // resumed
}

fn Empty(count: int) {
    if (count > 100) {
        return;
    }
} // closing

@pure fn Spin(turns: int): int {
    var total = 0;
    for (_ in 0..<turns) {
        total += 1;
    }

    return total;
}
)";

uint32 LineOf(StringView source, StringView note) noexcept {
    const usize at = source.Find(note, StringComparison::CaseSensitive);
    CHECK(at != StringView::NotFound);
    uint32 line = 1;
    for (usize index = 0; index < at; ++index) {
        line += source.Data()[index] == '\n' ? 1 : 0;
    }

    return line;
}

// 두 모듈의 컴파일이다. main은 식을 넣은 원문일 수 있다.
struct Program {
    explicit Program(Allocator& allocator) noexcept
        : sources(allocator), diagnostics(allocator), compilation(allocator, sources) {
    }

    bool Add(StringView main) noexcept {
        auto manifest =
            sources.TryAdd("Game/SparksPackage.json5",
                           R"({ name: "Game", sparks: 1, profile: "full" })", diagnostics);
        auto shapes = sources.TryAdd("Game/Shapes.spark", Shapes, diagnostics);
        auto source = sources.TryAdd("Game/Main.spark", main, diagnostics);
        auto package = manifest ? compilation.AddPackage(manifest.Value())
                                : Result<uint32>::Failure(manifest.Error());
        if (!shapes || !source || !package) {
            return false;
        }

        auto first = compilation.AddModule(package.Value(), shapes.Value(), "Shapes.spark");
        auto second = compilation.AddModule(package.Value(), source.Value(), "Main.spark");
        if (!first || !second) {
            return false;
        }

        modules[0] = first.Value();
        modules[1] = second.Value();
        return true;
    }

    SourceSet sources;
    DiagnosticList diagnostics;
    Compilation compilation;
    uint32 modules[2] = {};
};

class Quiet final : public VmValueHost {};

// 식 하나를 계산한 결과다.
struct Answer {
    explicit Answer(Allocator& allocator) noexcept : value(allocator), reason(allocator) {
    }

    StringBuilder<128> value;  // 값의 표기(성공)
    StringBuilder<256> reason; // 까닭(컴파일 진단이면 비어 있고 code가 있다)
    DiagnosticCode code = DiagnosticCode::InvalidUtf8;
    bool diagnosed = false;
};

class Fixture final : public VmDebugClient {
public:
    explicit Fixture(Allocator& allocator) noexcept
        : allocator_(allocator), program_(allocator), shapes_(allocator), main_(allocator),
          session(allocator, nullptr), debugger(allocator, *this), reason_(allocator) {
    }

    bool Build() noexcept {
        if (!program_.Add(Main) || !program_.compilation.SetKeepLocals(true) ||
            !program_.compilation.Check(program_.diagnostics) || !program_.diagnostics.IsEmpty()) {
            StringBuilder<1024> text(allocator_);
            static_cast<void>(AppendDiagnostics(text, program_.sources, program_.diagnostics));
            platform::WriteDiagnostic(text.View().Data(), text.View().ByteCount());
            return false;
        }

        const BytecodeModule* const shapes =
            program_.compilation.ModuleBytecode(program_.modules[0]);
        code = program_.compilation.ModuleBytecode(program_.modules[1]);
        VmLinkedModule* const links[] = {&shapes_, &main_};
        return shapes != nullptr && code != nullptr &&
               LinkModule(*shapes, nullptr, shapes_, reason_) &&
               LinkModule(*code, nullptr, main_, reason_) && LinkImports(links, reason_) &&
               session.AddModule(shapes_) && session.AddModule(main_) && debugger.Attach(session);
    }

    // name을 부르고 note가 있는 줄에서 멈출 때마다 inspect를 부른다. 돌려준 값이다.
    uint64 Run(StringView name, Span<const uint64> scalars, StringView text, StringView note,
               void (*inspect)(Fixture& fixture)) noexcept {
        Stop(note, inspect);
        uint32 function = 0;
        while (code->String(code->functions[function].name) != name) {
            ++function;
        }

        VmBuffer* buffers[1] = {};
        if (!text.IsEmpty()) {
            auto made = session.Execution().NewString(text);
            buffers[0] = made ? made.Value() : nullptr;
        }

        auto called = session.CallFunction(main_, function, scalars, {},
                                           Span<VmBuffer* const>(buffers, text.IsEmpty() ? 0 : 1));
        session.Execution().Release(buffers[0]);
        CHECK(called && called.Value().outcome == VmOutcome::Returned);
        const Span<const uint64> slots = session.Execution().ReturnedSlots();
        return slots.Size() == 1 ? slots[0] : ~uint64(0);
    }

    void Stop(StringView note, void (*inspect)(Fixture& fixture)) noexcept {
        inspect_ = inspect;
        stops = 0;
        const uint32 lines[] = {LineOf(Main, note)};
        uint32 matched[1] = {};
        CHECK(debugger.SetBreakpoints(code->String(code->path), lines, matched));
        CHECK(matched[0] == lines[0]);
    }

    VmStopAction OnStopped(VmDebugger&, const VmStop&) noexcept override {
        ++stops;
        inspect_(*this);
        return VmStopAction::Continue;
    }

    void OnModuleUnavailable(const VmLinkedModule&, ErrorCode) noexcept override {
        CHECK(false);
    }

    Allocator& Memory() noexcept {
        return allocator_;
    }

    // 멈춘 frame에서 expression을 컴파일하고 계산한다. 성공하면 참이다.
    bool Evaluate(uint32 stack, uint32 frame, StringView expression, ProbeKind kind,
                  Answer& answer) noexcept {
        Array<VmDebugFrame> frames(allocator_);
        CHECK(debugger.Frames(stack, frames) && frame < frames.Size());
        const BytecodeLocation place = frames[frame].location;
        ProbeSource probe(allocator_);
        if (!InsertProbe(allocator_, Main, sparks::SourceLocation{place.line, place.column},
                         expression, probe, answer.reason)) {
            return false;
        }

        Program program(allocator_);
        CHECK(program.Add(probe.text.View()));
        CHECK(program.compilation.SetProbe(program.modules[1], probe.position, kind));
        CHECK(program.compilation.Check(program.diagnostics));
        CHECK(program.compilation.ModuleBytecode(program.modules[1]) == nullptr);
        const BytecodeModule* const compiled = program.compilation.ProbeBytecode();
        CHECK((compiled == nullptr) == !program.diagnostics.IsEmpty());
        if (compiled == nullptr) {
            answer.diagnosed = true;
            answer.code = program.diagnostics[0].Code();
            return false;
        }

        VmLinkedModule linked(allocator_);
        VmDebugResult result;
        if (!debugger.LinkProbe(stack, frame, *compiled, linked, answer.reason) ||
            !debugger.Evaluate(stack, frame, linked, result, answer.reason)) {
            return false;
        }

        VmDebugLocal local;
        local.type = result.type;
        local.bank = result.bank;
        local.available = true;
        local.values = result.values;
        local.buffers = result.buffers;
        VmValueView view;
        Quiet host;
        CHECK(VmViewLocal(*compiled, local, view));
        CHECK(VmAppendValue(view, host, answer.value));
        return true;
    }

    // expression의 값이 expected다.
    void Expect(StringView expression, StringView expected, uint32 frame = 0,
                uint32 stack = 0) noexcept {
        Answer answer(allocator_);
        const bool evaluated = Evaluate(stack, frame, expression, ProbeKind::Value, answer);
        CHECK(evaluated && answer.value.View() == expected);
        if (!evaluated || answer.value.View() != expected) {
            StringBuilder<512> note(allocator_);
            note.AppendFormat("'{}' gave '{}' ({}, {})\n", expression, answer.value.View(),
                              answer.reason.View(),
                              answer.diagnosed ? static_cast<uint32>(answer.code) : 0);
            platform::WriteDiagnostic(note.View().Data(), note.View().ByteCount());
        }
    }

    // expression을 컴파일러가 expected로 거절한다.
    void Refuse(StringView expression, DiagnosticCode expected,
                ProbeKind kind = ProbeKind::Value) noexcept {
        Answer answer(allocator_);
        const bool evaluated = Evaluate(0, 0, expression, kind, answer);
        CHECK(!evaluated && answer.diagnosed && answer.code == expected);
        if (evaluated || !answer.diagnosed || answer.code != expected) {
            StringBuilder<512> note(allocator_);
            note.AppendFormat("'{}' gave '{}' ({}, {})\n", expression, answer.value.View(),
                              answer.reason.View(),
                              answer.diagnosed ? static_cast<uint32>(answer.code) : 0);
            platform::WriteDiagnostic(note.View().Data(), note.View().ByteCount());
        }
    }

    // expression을 컴파일 앞이나 계산에서 거절한다. 까닭은 비어 있지 않다.
    void Fail(StringView expression, StringView reason = StringView()) noexcept {
        Answer answer(allocator_);
        const bool evaluated = Evaluate(0, 0, expression, ProbeKind::Value, answer);
        CHECK(!evaluated && !answer.diagnosed && !answer.reason.View().IsEmpty());
        CHECK(reason.IsEmpty() || answer.reason.View() == reason);
        if (evaluated || answer.diagnosed) {
            StringBuilder<256> note(allocator_);
            note.AppendFormat("'{}' was not refused\n", expression);
            platform::WriteDiagnostic(note.View().Data(), note.View().ByteCount());
        }
    }

private:
    Allocator& allocator_;
    Program program_;
    VmLinkedModule shapes_;
    VmLinkedModule main_;

public:
    VmSession session;
    VmDebugger debugger;
    const BytecodeModule* code = nullptr;
    uint32 stops = 0;

private:
    StringBuilder<256> reason_;
    void (*inspect_)(Fixture& fixture) = nullptr;
};

constexpr uint64 Five[] = {5};

} // namespace

TEST(SparksProbe_ReadsWhatTheStoppedPlaceSees) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build());
        const uint64 returned =
            fixture.Run("Show", Five, "Ann", "// last", [](Fixture& at) noexcept {
                at.Expect("count + 1", "6");
                at.Expect("total", "116"); // (5 + 5) + 100 + 6
                at.Expect("total > 100 && name == \"Ann\"", "true");
                at.Expect("\"${name}!\"", "\"Ann!\"");
                at.Expect("hit.Amount * 2.0", "18.0");
                at.Expect("hit.Twice()", "18.0");
                at.Expect("Half(hit.Amount)", "4.5");
                at.Expect("hit.Kind == Element.Ice", "true");
                at.Expect("hit.Ranks[0]?.Level", "3");
                at.Expect("(list[1] ?? 0) + list.Count", "23");
                at.Expect("list", "3 items");
                at.Expect("table[\"one\"]", "1");
                at.Expect("nothing ?? 7", "7");
                at.Expect("box.Next()", "5");
                at.Expect("Math.Max(count, 9)", "9");
                // 줄 주석과 여러 줄
                at.Expect("count // note", "5");
                at.Expect("count\n    + 1", "6");
            });
        CHECK(fixture.stops == 1);
        CHECK(returned == 116);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// `if (let)`이 만든 이름은 그 안에서 null이 아닌 값이다. 밖에서는 보이지 않는다.
TEST(SparksProbe_FollowsNarrowing) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    fixture.Run("Show", Five, "Ann", "// narrowed",
                [](Fixture& at) noexcept { at.Expect("inner + 1", "6"); });
    fixture.Run("Show", Five, "Ann", "// last", [](Fixture& at) noexcept {
        at.Refuse("inner", DiagnosticCode::UnknownName);
        at.Refuse("maybe + 1", DiagnosticCode::InvalidOperator);
        at.Expect("maybe ?? 0", "5");
    });
}

// 부른 쪽 frame, struct 메서드의 `this`, 정지 실행에서도 계산한다.
TEST(SparksProbe_ReadsOtherFrames) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    fixture.Run("Show", Five, "Ann", "// inner", [](Fixture& at) noexcept {
        at.Expect("deep + depth", "110");
        at.Expect("total + list.Count", "13", 1);
        at.Refuse("total", DiagnosticCode::UnknownName);
    });
    fixture.Run("Show", Five, "Ann", "// inside", [](Fixture& at) noexcept {
        at.Expect("Count + by + grown", "12");
        at.Expect("Next()", "5");
        at.Expect("Next()", "5");
        at.Expect("name", "\"Ann\"", 1);
    });
    // 문장이 없는 블록 끝에서도 식을 넣을 자리가 있다.
    fixture.Run("Empty", Five, "", "// closing",
                [](Fixture& at) noexcept { at.Expect("count * 2", "10"); });
}

TEST(SparksProbe_RefusesWhatChangesTheGame) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    fixture.Run("Show", Five, "Ann", "// last", [](Fixture& at) noexcept {
        at.Refuse("NextTick()", DiagnosticCode::Unawaited);
        at.Refuse("nobody", DiagnosticCode::UnknownName);
        at.Refuse("hit.Speed", DiagnosticCode::UnknownMember);
        at.Refuse("count + name", DiagnosticCode::InvalidOperator);
        // 조건은 bool, 메시지는 string이다.
        at.Refuse("count", DiagnosticCode::TypeMismatch, ProbeKind::Condition);
        at.Refuse("count", DiagnosticCode::TypeMismatch, ProbeKind::Text);
        // 식 하나가 아닌 것은 넣지 않는다.
        for (const char* wrong : {"", "total = 1", "let x = 1", "1); Loud(1); (2", "1; 2", "1 +",
                                  "}", ") (", "/* open"}) {
            at.Fail(wrong);
        }
    });
}

// 식이 fault나 상한에 걸려도 게임은 그대로 돈다. Random과 로그도 그대로다.
TEST(SparksProbe_LeavesTheGameAlone) {
    SystemAllocator allocator;
    uint64 plain = 0;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Build());
        plain = fixture.Run("Roll", {}, "", "// roll", [](Fixture&) noexcept {});
    }

    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    const uint64 probed = fixture.Run("Roll", {}, "", "// roll", [](Fixture& at) noexcept {
        Answer answer(at.Memory());
        CHECK(at.Evaluate(0, 0, "Random.Int(0, 1000000)", ProbeKind::Value, answer));
        at.Fail("Math.Div(1, first - first)", "The expression stopped with DivideByZero");
    });
    CHECK(probed == plain);
    const uint32 logs = fixture.session.Execution().LogCount();
    fixture.Run("Show", Five, "Ann", "// last", [](Fixture& at) noexcept {
        at.Expect("list[count]", "null");
        // 끝나지 않는 식은 식의 예산에서 끊고, 게임은 이어 간다.
        at.Fail("Spin(1000000000)", "The expression stopped with BudgetExceeded");
        at.Expect("Spin(10)", "10");
        at.Expect("list[0]", "10");
        at.Expect("Loud(4) + box.Grow(1)", "9"); // 로그는 남지 않는다
    });
    CHECK(fixture.session.Execution().LogCount() == logs + 1);
}

// 객체의 필드를 읽을 수 있고 바꿀 수는 없다. 기다리는 식과 값이 없는 식도 막는다.
TEST(SparksProbe_ReadsObjectsAndRefusesWrites) {
    constexpr StringView Schema = R"({
  "format": 1,
  "package": "Rocks",
  "module": "Engine",
  "types": [
    {
      "name": "Thing",
      "id": "5a7e00000000000000000000000d0001",
      "kind": "object",
      "scriptExtensible": true
    }
  ]
}
)";
    constexpr StringView Doors = R"(class Door : Thing {
    var Step = 3;
    event Opened(by: int);

    fn Push(): int {
        Step += 1;
        return Step;
    }

    fn Ring() {
        emit Opened(Step);
    }

    fn Name(): int {
        return Step * 2;
    }

    async fn Look() {
        let seen = Step;
        await NextTick();
        Log.Info("${seen}"); // here
    }
}
)";
    struct Case {
        StringView expression;
        bool works;
        DiagnosticCode code;
    };
    const Case cases[] = {
        {"Step + seen", true, DiagnosticCode::InvalidUtf8},
        {"this.Step", false, DiagnosticCode::ThisMisuse},
        {"Name()", true, DiagnosticCode::InvalidUtf8},
        {"this", true, DiagnosticCode::InvalidUtf8},
        {"Push()", false, DiagnosticCode::ContextEffect},
        {"Ring()", false, DiagnosticCode::NotAValue},
    };
    {
        // 괄호 안의 식에는 `await`가 올 수 없다.
        SystemAllocator allocator;
        StringBuilder<256> reason(allocator);
        ProbeSource probe(allocator);
        CHECK(!InsertProbe(allocator, Doors, sparks::SourceLocation{LineOf(Doors, "// here"), 9},
                           "await NextTick()", probe, reason) &&
              !reason.View().IsEmpty());
    }

    for (const Case& entry : cases) {
        SystemAllocator allocator;
        StringBuilder<256> reason(allocator);
        ProbeSource probe(allocator);
        REQUIRE(InsertProbe(allocator, Doors, sparks::SourceLocation{LineOf(Doors, "// here"), 9},
                            entry.expression, probe, reason));
        SourceSet sources(allocator);
        DiagnosticList diagnostics(allocator);
        Compilation compilation(allocator, sources);
        auto manifest =
            sources.TryAdd("Game/SparksPackage.json5",
                           R"({ name: "Game", sparks: 1, profile: "full" })", diagnostics);
        auto schema = sources.TryAdd("Schema/Engine.sparkbind.json", Schema, diagnostics);
        auto source = sources.TryAdd("Game/Main.spark", probe.text.View(), diagnostics);
        REQUIRE(manifest && schema && source);
        REQUIRE(compilation.AddBindingSchema(schema.Value()));
        auto package = compilation.AddPackage(manifest.Value());
        REQUIRE(package);
        auto module = compilation.AddModule(package.Value(), source.Value(), "Main.spark");
        REQUIRE(module);
        CHECK(!compilation.SetProbe(7, probe.position, ProbeKind::Value));
        REQUIRE(compilation.SetProbe(module.Value(), probe.position, ProbeKind::Value));
        REQUIRE(compilation.Check(diagnostics));
        const bool works = compilation.ProbeBytecode() != nullptr;
        const bool expected = works == entry.works && works == diagnostics.IsEmpty() &&
                              (works || diagnostics[0].Code() == entry.code);
        CHECK(expected);
        if (!expected) {
            StringBuilder<1024> text(allocator);
            text.AppendFormat("'{}'\n", entry.expression);
            static_cast<void>(AppendDiagnostics(text, sources, diagnostics));
            platform::WriteDiagnostic(text.View().Data(), text.View().ByteCount());
        }
    }
}

// 문장이 없는 자리에는 넣을 수 없고, 넣은 자리와 식의 범위를 알려 준다.
TEST(SparksProbe_InsertsBeforeTheStatement) {
    SystemAllocator allocator;
    constexpr StringView Source = "struct Box {\n    var Count = 4;\n}\n\nfn Main(): int {\n"
                                  "    let one = 1;\n    return one;\n}\n";
    StringBuilder<256> reason(allocator);
    ProbeSource probe(allocator);
    REQUIRE(InsertProbe(allocator, Source, sparks::SourceLocation{7, 5}, "one + 2", probe, reason));
    CHECK(probe.text.View().SliceBytes(probe.begin, probe.end - probe.begin) == "one + 2");
    CHECK(probe.text.View().SliceBytes(probe.position, 1) == "(");
    CHECK(probe.text.View().Contains("(one + 2\n);return one;"));
    CHECK(
        InsertProbe(allocator, Source, sparks::SourceLocation{2, 17}, "1", probe, reason).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(reason.View() == "Expressions are evaluated only where the game stops inside a function");
}

// 결과는 멈춰 있는 동안만 계산한다.
TEST(SparksProbe_NeedsAStop) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    VmLinkedModule linked(allocator);
    VmDebugResult result;
    StringBuilder<64> reason(allocator);
    CHECK(fixture.debugger.Evaluate(0, 0, linked, result, reason).Error() ==
          ErrorCode::WrongContext);
}

// 한 줄에 함수가 여럿이면 자리도 여럿이다.
TEST(SparksProbe_BreakpointPlacesAreTheStoppingStatements) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Build());
    Array<BytecodeLocation> places(allocator);
    REQUIRE(VmBreakpointPlaces(*fixture.code, LineOf(Main, "// inner"), places));
    REQUIRE(places.Size() == 1);
    CHECK(places[0].line == LineOf(Main, "// inner") && places[0].column == 5);
    REQUIRE(VmBreakpointPlaces(*fixture.code, 1'000, places));
    CHECK(places.IsEmpty());
}

#endif

} // namespace sparks_probe_tests_file
