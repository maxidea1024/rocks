#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>
#include <SparksVm/VmDebugger.h>
#include <SparksVm/VmSession.h>
#include <SparksVm/VmValueView.h>
#include <TestSupport/Test.h>

// 디버거 값 표기 시험이다(Docs/Design/SparksDebugger.ko.md 4.5절, DB4): 타입마다의 한 줄 표기,
// 펼치기, 다른 모듈이 선언한 타입, 글자로 값 바꾸기. 컴파일한 프로그램을 멈춰 진짜 레지스터를
// 읽는다.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_value_view_tests_file {

namespace {

constexpr StringView Shapes = R"(enum Element {
    Fire,
    Ice,
    Storm
}

// Main은 이 타입을 이름으로 쓰지 않는다.
struct Grade {
    var Level = 3;
}

struct Hit {
    var Amount = 2.5;
    var Kind = Element.Ice;
    var Note = "soft";
    var Where = vec3(1.0, 2.0, 3.0);
    var Ranks: Array<Grade> = [Grade()];
}
)";

constexpr StringView Main = R"(import Shapes;

struct Pair {
    var First = Hit();
    var Count: int32 = 7;
}

fn Show(count: int, name: string): int {
    let yes = true;
    let small: int8 = -5;
    let big: uint64 = 18446744073709551615;
    let half = 0.5;
    let whole = 3.0;
    let single: float32 = 0.1;
    let point = vec2(1.5, -2.0);
    let element = Element.Storm;
    let maybe: int? = 4;
    let nothing: int? = null;
    let quoted = "a\"b\n끝";
    let list = [10, 20, 30];
    let empty: Array<int> = [];
    let words = ["x", "y"];
    let table: Map<string, int> = ["one": 1, "two": 2];
    let seen: Set<int> = [5, 6];
    let hit = Hit(Amount: 9.0);
    let pair = Pair();
    let hits = [Hit(), hit];
    let done = true;
    Log.Info("${count} ${name} ${yes} ${small} ${big} ${half} ${whole} ${single} ${done}");
    Log.Info("${point.X} ${element} ${maybe ?? 0} ${nothing ?? 0} ${quoted} ${list.Count}");
    Log.Info("${empty.Count} ${words.Count} ${table.Count} ${seen.Count} ${pair.Count} ${hits.Count}");
    return count;
}
)";

class Fixture final : public VmDebugClient {
public:
    explicit Fixture(Allocator& allocator) noexcept
        : allocator_(allocator), sources_(allocator), diagnostics_(allocator),
          compilation_(allocator, sources_), shapes_(allocator), main_(allocator),
          session_(allocator, nullptr), debugger_(allocator, *this), reason_(allocator) {
    }

    // Show의 return 앞에서 멈춰 inspect를 부른다.
    bool Run(void (*inspect)(Fixture& fixture)) noexcept {
        inspect_ = inspect;
        auto manifest =
            sources_.TryAdd("Game/SparksPackage.json5",
                            R"({ name: "Game", sparks: 1, profile: "full" })", diagnostics_);
        auto shapes = sources_.TryAdd("Game/Shapes.spark", Shapes, diagnostics_);
        auto main = sources_.TryAdd("Game/Main.spark", Main, diagnostics_);
        if (!manifest || !shapes || !main) {
            return false;
        }

        auto package = compilation_.AddPackage(manifest.Value());
        if (!package) {
            return false;
        }

        auto first = compilation_.AddModule(package.Value(), shapes.Value(), "Shapes.spark");
        auto second = compilation_.AddModule(package.Value(), main.Value(), "Main.spark");
        if (!first || !second || !compilation_.SetKeepLocals(true) ||
            !compilation_.Check(diagnostics_) || diagnostics_.Count() != 0) {
            StringBuilder<1024> text(allocator_);
            static_cast<void>(AppendDiagnostics(text, sources_, diagnostics_));
            platform::WriteDiagnostic(text.View().Data(), text.View().ByteCount());
            return false;
        }

        modules_[0] = compilation_.ModuleBytecode(first.Value());
        modules_[1] = compilation_.ModuleBytecode(second.Value());
        VmLinkedModule* const links[] = {&shapes_, &main_};
        if (modules_[0] == nullptr || modules_[1] == nullptr ||
            !LinkModule(*modules_[0], nullptr, shapes_, reason_) ||
            !LinkModule(*modules_[1], nullptr, main_, reason_) || !LinkImports(links, reason_) ||
            !session_.AddModule(shapes_) || !session_.AddModule(main_) ||
            !debugger_.Attach(session_)) {
            return false;
        }

        const uint32 lines[] = {32};
        uint32 matched[1] = {};
        const BytecodeModule& code = *modules_[1];
        if (!debugger_.SetBreakpoints(code.String(code.path), lines, matched) || matched[0] != 32) {
            return false;
        }

        uint32 function = 0;
        while (code.String(code.functions[function].name) != "Show") {
            ++function;
        }

        auto text = session_.Execution().NewString("Ann");
        const uint64 scalars[] = {12};
        VmBuffer* const buffers[] = {text ? text.Value() : nullptr};
        auto called = session_.CallFunction(main_, function, scalars, {}, buffers);
        if (text) {
            session_.Execution().Release(text.Value());
        }

        returned = called && called.Value().outcome == VmOutcome::Returned
                       ? session_.Execution().ReturnedSlots()[0]
                       : 0;
        return stops_ == 1;
    }

    VmStopAction OnStopped(VmDebugger&, const VmStop&) noexcept override {
        ++stops_;
        inspect_(*this);
        return VmStopAction::Continue;
    }

    void OnModuleUnavailable(const VmLinkedModule&, ErrorCode) noexcept override {
        CHECK(false);
    }

    VmValueView View(StringView name) noexcept {
        Array<VmDebugLocal> locals(allocator_);
        VmValueView value;
        CHECK(debugger_.Locals(0, 0, locals));
        for (const VmDebugLocal& local : locals) {
            if (local.name == name) {
                CHECK(VmViewLocal(*modules_[1], local, value));
                return value;
            }
        }

        CHECK(false);
        return value;
    }

    bool Shows(const VmValueView& value, StringView expected) noexcept {
        StringBuilder<512> text(allocator_);
        CHECK(VmAppendValue(value, host, text));
        if (text.View() == expected) {
            return true;
        }

        text.Append("\n");
        platform::WriteDiagnostic(text.View().Data(), text.View().ByteCount());
        return false;
    }

    bool Shows(StringView name, StringView expected) noexcept {
        return Shows(View(name), expected);
    }

    // 자식을 `이름=값; ` 나열로 견준다.
    bool Expands(const VmValueView& value, uint32 first, uint32 count,
                 StringView expected) noexcept {
        Array<VmValueChild> children(allocator_);
        StringBuilder<512> text(allocator_);
        CHECK(VmValueChildren(value, host, first, count, children));
        for (const VmValueChild& child : children) {
            text.Append(child.name.View()).Append("=");
            CHECK(VmAppendValue(child.value, host, text));
            text.Append("; ");
        }

        if (text.View() == expected) {
            return true;
        }

        text.Append("\n");
        platform::WriteDiagnostic(text.View().Data(), text.View().ByteCount());
        return false;
    }

    VmValueView Child(const VmValueView& value, uint32 index) noexcept {
        Array<VmValueChild> children(allocator_);
        CHECK(VmValueChildren(value, host, index, 1, children));
        return children.IsEmpty() ? VmValueView() : children[0].value;
    }

    VmDebugger& Debugger() noexcept {
        return debugger_;
    }

    VmSession& Session() noexcept {
        return session_;
    }

    VmValueHost host;
    uint64 returned = 0;

private:
    Allocator& allocator_;
    const BytecodeModule* modules_[2] = {};
    SourceSet sources_;
    DiagnosticList diagnostics_;
    Compilation compilation_;
    VmLinkedModule shapes_;
    VmLinkedModule main_;
    VmSession session_;
    VmDebugger debugger_;
    StringBuilder<256> reason_;
    void (*inspect_)(Fixture& fixture) = nullptr;
    uint32 stops_ = 0;
};

} // namespace

TEST(SparksValueView_ShowsEveryKindOnOneLine) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Run([](Fixture& at) {
        CHECK(at.Shows("count", "12"));
        CHECK(at.Shows("name", "\"Ann\""));
        CHECK(at.Shows("yes", "true"));
        CHECK(at.Shows("small", "-5"));
        CHECK(at.Shows("big", "18446744073709551615"));
        CHECK(at.Shows("half", "0.5"));
        CHECK(at.Shows("whole", "3.0"));
        CHECK(at.Shows("single", "0.1"));
        CHECK(at.Shows("point", "(1.5, -2.0)"));
        CHECK(at.Shows("element", "Storm"));
        CHECK(at.Shows("maybe", "4"));
        CHECK(at.Shows("nothing", "null"));
        CHECK(at.Shows("quoted", "\"a\\\"b\\n끝\""));
        CHECK(at.Shows("list", "3 items"));
        CHECK(at.Shows("empty", "0 items"));
        CHECK(at.Shows("table", "2 items"));
        CHECK(at.Shows("hit", "Hit {Amount: 9.0, Kind: Ice, Note: \"soft\", "
                              "Where: (1.0, 2.0, 3.0), Ranks: 1 item}"));
        CHECK(at.Shows("pair", "Pair {First: Hit {…}, Count: 7}"));
    }));
}

TEST(SparksValueView_ExpandsContainersAndStructs) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Run([](Fixture& at) {
        CHECK(VmValueChildCount(at.View("count")) == 0);
        CHECK(VmValueChildCount(at.View("quoted")) == 0);
        CHECK(VmValueChildCount(at.View("empty")) == 0);
        CHECK(VmValueChildCount(at.View("list")) == 3);
        CHECK(at.Expands(at.View("list"), 0, 100, "[0]=10; [1]=20; [2]=30; "));
        CHECK(at.Expands(at.View("list"), 1, 1, "[1]=20; "));
        CHECK(at.Expands(at.View("list"), 3, 5, ""));
        CHECK(at.Expands(at.View("words"), 0, 100, "[0]=\"x\"; [1]=\"y\"; "));
        CHECK(at.Expands(at.View("table"), 0, 100, "[\"one\"]=1; [\"two\"]=2; "));
        CHECK(at.Expands(at.View("seen"), 0, 100, "[0]=5; [1]=6; "));
        const VmValueView pair = at.View("pair");
        CHECK(at.Expands(pair, 0, 100,
                         "First=Hit {Amount: 2.5, Kind: Ice, Note: \"soft\", "
                         "Where: (1.0, 2.0, 3.0), Ranks: 1 item}; Count=7; "));
        // 다른 모듈의 struct 안으로도 내려간다(Pair.First.Kind).
        CHECK(at.Shows(at.Child(at.Child(pair, 0), 1), "Ice"));
        CHECK(at.Shows(at.Child(at.Child(at.View("hits"), 1), 0), "9.0"));
        // Main이 이름으로 쓰지 않는 타입도 Main의 TYPE 표에 배치가 있다.
        const VmValueView ranks = at.Child(at.Child(pair, 0), 4);
        CHECK(at.Expands(ranks, 0, 100, "[0]=Grade {Level: 3}; "));
        CHECK(at.Shows(at.Child(at.Child(ranks, 0), 0), "3"));
    }));
}

// 표준 복제 컨테이너는 보통 배열처럼 보인다. key 자리의 원소 ID는 보이지 않는다(ScriptRuntime 56장
// 7b-D12).
TEST(SparksValueView_HidesElementIds) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Run([](Fixture& at) {
        VmExecution& execution = at.Session().Execution();
        const uint64 values[] = {40, 50};
        auto made = execution.NewContainer(VmBufferKind::NetArray,
                                           EncodeContainerMarker(0, 1, 0, 0), values);
        REQUIRE(made);
        VmValueView view = at.View("list");
        view.slots[0] = static_cast<uint64>(reinterpret_cast<usize>(made.Value()));
        const StringView types[] = {"NetArray<int>", "NetList<int>"};
        for (const StringView type : types) {
            view.type = type;
            CHECK(at.Shows(view, "2 items"));
            CHECK(VmValueChildCount(view) == 2);
            CHECK(at.Expands(view, 0, 100, "[0]=40; [1]=50; "));
        }

        VmValueView table = at.View("table");
        table.type = "NetMap<string, int>";
        CHECK(at.Expands(table, 0, 100, "[\"one\"]=1; [\"two\"]=2; "));
        VmValueView seen = at.View("seen");
        seen.type = "NetSet<int>";
        CHECK(at.Expands(seen, 0, 100, "[0]=5; [1]=6; "));
        execution.Release(made.Value());
    }));
}

TEST(SparksValueView_WrittenTextBecomesTheValue) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Run([](Fixture& at) {
        struct Case {
            StringView name;
            StringView text;
            StringView shown; // 빈 글자면 거부한다
        };
        const Case cases[] = {{"count", "-3", "-3"},
                              {"count", "1.5", ""},
                              {"count", "", ""},
                              {"count", "9223372036854775808", ""},
                              {"yes", "false", "false"},
                              {"yes", "0", ""},
                              {"small", "-128", "-128"},
                              {"small", "-129", ""},
                              {"small", "128", ""},
                              {"big", "0", "0"},
                              {"big", "-1", ""},
                              {"half", "2", "2.0"},
                              {"single", "0.25", "0.25"},
                              {"element", "Fire", "Fire"},
                              {"element", "Element.Ice", ""},
                              {"element", "Water", ""},
                              {"maybe", "null", "null"},
                              {"nothing", "8", "8"},
                              {"count", "null", ""}};
        for (const Case& entry : cases) {
            VmValueView value = at.View(entry.name);
            const auto parsed = VmParseValue(entry.text, at.host, value);
            if (entry.shown.IsEmpty()) {
                CHECK(!parsed && parsed.Error() == ErrorCode::InvalidArgument);
            } else {
                CHECK(parsed);
                CHECK(at.Shows(value, entry.shown));
            }
        }

        VmValueView list = at.View("list");
        CHECK(VmParseValue("1", at.host, list).Error() == ErrorCode::Unsupported);
        VmValueView point = at.View("point");
        CHECK(VmParseValue("1", at.host, point).Error() == ErrorCode::Unsupported);

        // 바꾼 값을 레지스터에 쓰면 실행이 그 값을 쓴다.
        VmValueView count = at.View("count");
        CHECK(VmParseValue("99", at.host, count));
        CHECK(at.Debugger().SetLocal(0, 0, "count", Span<const uint64>(count.slots, count.count)));
    }));
    CHECK(fixture.returned == 99);
}

TEST(SparksValueView_ReadsQuotedText) {
    SystemAllocator allocator;
    struct Case {
        StringView text;
        bool valid;
        StringView value;
    };
    const Case cases[] = {{"plain 글", true, "plain 글"},
                          {"", true, ""},
                          {"\"\"", true, ""},
                          {"\"a\\n\\t\\\"\\\\끝\\u{AC00}\"", true, "a\n\t\"\\끝가"},
                          {"\"", false, ""},
                          {"\"open", false, ""},
                          {"\"a\"b\"", false, ""},
                          {"\"\\q\"", false, ""},
                          {"\"\\\"", false, ""},
                          {"\"\\u{}\"", false, ""},
                          {"\"\\u{110000}\"", false, ""},
                          {"\"\\u{D800}\"", false, ""},
                          {"\"\\u41\"", false, ""},
                          {StringView("\xFF", 1), false, ""}};
    for (const Case& entry : cases) {
        StringBuilder<64> text(allocator);
        CHECK(static_cast<bool>(VmParseText(entry.text, text)) == entry.valid);
        CHECK(!entry.valid || text.View() == entry.value);
    }
}

} // namespace sparks_value_view_tests_file
