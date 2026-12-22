#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/LocCalls.h>
#include <SparksCompiler/Source.h>
#include <SparksCompiler/SyntaxTree.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 구문만으로 `Loc` 호출을 모으는 시험이다(Docs/Design/Localization 7.3절 "LZ6 구현 규칙", 10.3절
// "Sparks 문구 모으기(LZ6a)").
using namespace rocks;
using namespace rocks::sparks;

namespace sparks_loc_calls_tests_file {

namespace {

struct Collected {
    explicit Collected(Allocator& owner) noexcept
        : allocator(owner), sources(owner), diagnostics(owner), tree(owner), calls(owner) {
    }

    // 구문 진단 없이 분석하고 모은다.
    bool Run(StringView text) noexcept {
        auto added = sources.TryAdd("Test.spark", text, diagnostics);
        if (!added || !ParseFile(sources, added.Value(), diagnostics, tree) ||
            !diagnostics.IsEmpty()) {
            return false;
        }

        return static_cast<bool>(CollectLocCalls(allocator, sources, tree, diagnostics, calls));
    }

    // 범위의 원문이다.
    StringView Slice(SourceSpan span) const noexcept {
        return StringView(sources.Get(SourceId{0}).Text().Data() + span.begin,
                          span.end - span.begin);
    }

    Allocator& allocator;
    SourceSet sources;
    DiagnosticList diagnostics;
    SyntaxTree tree;
    Array<LocCall> calls;
};

} // namespace

// 호출은 원문 순이고(다른 Loc의 인자 안은 바깥 다음) 멤버 호출과 다른 이름은 아니다. 값은 escape를
// 푼 것이고 범위는 따옴표를 포함한 원문이다.
TEST(SparksLocCalls_CollectsInSourceOrder) {
    SystemAllocator allocator;
    {
        Collected collected(allocator);
        REQUIRE(
            collected.Run("fn Show(who: Text, table: Table) {\n"
                          "    Label(Loc(\"Hud.Outer\", \"<{Inner}>\", Inner: Loc(\"Hud.Inner\", "
                          "\"In \\u{41}\\n\"), Note: \"Outer \\\"note\\\".\", MaxChars: 1_2));\n"
                          "    table.Loc(\"Not.Me\", \"no\");\n"
                          "    Other(\"Not.Me\", \"no\");\n"
                          "    Label((Loc)(\"Hud.Last\", @\"say \"\"hi\"\"\"));\n"
                          "}\n"));
        CHECK(collected.diagnostics.IsEmpty());
        REQUIRE(collected.calls.Size() == 3);
        const LocCall& outer = collected.calls[0];
        CHECK(outer.key.View() == "Hud.Outer");
        CHECK(outer.source.View() == "<{Inner}>");
        CHECK(outer.hasNote);
        CHECK(outer.note.View() == "Outer \"note\".");
        CHECK(outer.maxChars == 12);
        CHECK(collected.Slice(outer.keySpan) == "\"Hud.Outer\"");
        CHECK(collected.Slice(outer.sourceSpan) == "\"<{Inner}>\"");
        CHECK(collected.Slice(outer.noteSpan) == "\"Outer \\\"note\\\".\"");
        CHECK(collected.Slice(outer.maxCharsSpan) == "1_2");
        const sparks::SourceLocation at =
            collected.sources.Get(SourceId{0}).Locate(outer.span.begin);
        CHECK(at.line == 2);
        CHECK(at.column == 11);
        const LocCall& inner = collected.calls[1];
        CHECK(inner.key.View() == "Hud.Inner");
        CHECK(inner.source.View() == "In A\n");
        CHECK(!inner.hasNote);
        CHECK(inner.maxChars == 0);
        const LocCall& last = collected.calls[2];
        CHECK(last.key.View() == "Hud.Last");
        CHECK(last.source.View() == "say \"hi\"");
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 읽을 수 없는 꼴은 호출마다 처음 하나만 컴파일과 같은 코드로 알리고, 그 호출만 빠진다.
TEST(SparksLocCalls_ReportsFormErrors) {
    struct Case {
        StringView call;
        DiagnosticCode code;
        StringView at; // 진단 범위의 원문
    };
    const Case cases[] = {
        {"Loc(\"A.Only\")", DiagnosticCode::ArgumentCount, "Loc(\"A.Only\")"},
        {"Loc(name, \"Text\")", DiagnosticCode::ValidatedLiteralForm, "name"},
        {"Loc(\"A.Dyn\", name)", DiagnosticCode::ValidatedLiteralForm, "name"},
        {"Loc(\"A.Mix\", \"a ${name}\")", DiagnosticCode::ValidatedLiteralForm, "\"a ${name}\""},
        {"Loc(\"A.Old\", Current: count)", DiagnosticCode::ValidatedLiteralForm, "count"},
        {"Loc(\"A.Note\", \"x\", Note: name)", DiagnosticCode::LocSource, "name"},
        {"Loc(\"A.Note\", \"x\", Note: \"a\", Note: \"b\")", DiagnosticCode::ArgumentForm, "Note"},
        {"Loc(\"A.Max\", \"x\", MaxChars: 0)", DiagnosticCode::LocSource, "0"},
        {"Loc(\"A.Max\", \"x\", MaxChars: 4097)", DiagnosticCode::LocSource, "4097"},
        {"Loc(\"A.Max\", \"x\", MaxChars: Limit)", DiagnosticCode::LocSource, "Limit"},
        {"Loc(\"A.Max\", \"x\", MaxChars: 1, MaxChars: 2)", DiagnosticCode::ArgumentForm,
         "MaxChars"},
        {"Loc(name, other, MaxChars: 0)", DiagnosticCode::ValidatedLiteralForm, "name"},
    };
    SystemAllocator allocator;
    for (const Case& item : cases) {
        Collected collected(allocator);
        StringBuilder<256> text(allocator);
        text.Append("fn Show(name: string, count: int) {\n    Label(")
            .Append(item.call)
            .Append(");\n    Label(Loc(\"A.Good\", \"Good\"));\n}\n");
        REQUIRE(text.Status());
        REQUIRE(collected.Run(text.View()));
        REQUIRE(collected.diagnostics.Count() == 1);
        CHECK(collected.diagnostics[0].Code() == item.code);
        CHECK(collected.Slice(collected.diagnostics[0].Span()) == item.at);
        REQUIRE(collected.calls.Size() == 1);
        CHECK(collected.calls[0].key.View() == "A.Good");
    }
}

// MaxChars의 상한 값은 받는다(위 시험의 4097은 거부).
TEST(SparksLocCalls_AcceptsTheLargestMaxChars) {
    SystemAllocator allocator;
    Collected collected(allocator);
    REQUIRE(collected.Run("fn A(): Text { return Loc(\"A.Max\", \"x\", MaxChars: 4096); }\n"));
    CHECK(collected.diagnostics.IsEmpty());
    REQUIRE(collected.calls.Size() == 1);
    CHECK(collected.calls[0].maxChars == 4096);
}

// 같은 원문을 전체 컴파일한 목록(Compilation::LocTextAt)과 값·위치가 같다.
TEST(SparksLocCalls_MatchesTheCompilation) {
    constexpr StringView text =
        "fn Title(): Text {\n"
        "    return Loc(\"Hud.Title\", \"Title\", MaxChars: 12);\n"
        "}\n"
        "\n"
        "fn Show(count: int): Text {\n"
        "    return Loc(\"Hud.Count\", \"{Count} \\u{41}\", Count: count, Note: \"Line.\");\n"
        "}\n";
    SystemAllocator allocator;
    Collected collected(allocator);
    REQUIRE(collected.Run(text));
    CHECK(collected.diagnostics.IsEmpty());

    SourceSet sources(allocator);
    DiagnosticList diagnostics(allocator);
    Compilation compilation(allocator, sources);
    auto manifest = sources.TryAdd("Game/SparksPackage.json5",
                                   "{ name: \"Game\", sparks: 1, profile: \"full\" }", diagnostics);
    REQUIRE(manifest);
    auto package = compilation.AddPackage(manifest.Value());
    REQUIRE(package);
    auto source = sources.TryAdd("Game/A.spark", text, diagnostics);
    REQUIRE(source);
    REQUIRE(compilation.AddModule(package.Value(), source.Value(), "A.spark"));
    REQUIRE(compilation.Check(diagnostics));
    REQUIRE(diagnostics.IsEmpty());
    REQUIRE(compilation.LocTextCount() == 2);
    REQUIRE(collected.calls.Size() == 2);
    for (uint32 index = 0; index < 2; ++index) {
        const LocText expected = compilation.LocTextAt(index);
        const LocCall& actual = collected.calls[index];
        CHECK(actual.key.View() == expected.key);
        CHECK(actual.source.View() == expected.source);
        CHECK(actual.note.View() == expected.note);
        CHECK(actual.maxChars == expected.maxChars);
        const sparks::SourceLocation at =
            collected.sources.Get(SourceId{0}).Locate(actual.span.begin);
        CHECK(at.line == expected.location.line);
        CHECK(at.column == expected.location.column);
    }
}

// 분석하지 않은 트리는 거부하고, 할당이 어디서 실패해도 그 오류만 돌려주고 새지 않는다.
TEST(SparksLocCalls_RejectsUnparsedTreesAndSurvivesFailures) {
    SystemAllocator backing;
    {
        Collected empty(backing);
        CHECK(CollectLocCalls(backing, empty.sources, empty.tree, empty.diagnostics, empty.calls)
                  .Error() == ErrorCode::InvalidArgument);

        Collected parsed(backing);
        REQUIRE(parsed.Run("fn A(): Text { return Loc(\"Some.Long.Key.For.Heap.Storage.Aaaa\", "
                           "\"A source text longer than any inline storage\", Note: "
                           "\"A note longer than any inline storage\"); }\n"
                           "fn B(): Text { return Loc(\"B.Bad\"); }\n"));
        test::NFailAllocator allocator(backing);
        bool succeeded = false;
        uint64 failures = 0;
        constexpr uint64 maxAttempts = 200;
        for (uint64 failAt = 1; !succeeded && failAt < maxAttempts; ++failAt) {
            DiagnosticList diagnostics(allocator);
            Array<LocCall> calls(allocator);
            allocator.FailOnAttempt(failAt);
            auto collected =
                CollectLocCalls(allocator, parsed.sources, parsed.tree, diagnostics, calls);
            allocator.DisableFailure();
            if (collected) {
                succeeded = true;
                CHECK(calls.Size() == 1);
                CHECK(diagnostics.Count() == 1);
            } else {
                ++failures;
                CHECK(collected.Error() == ErrorCode::OutOfMemory);
            }
        }

        CHECK(succeeded);
        CHECK(failures > 3);
    }
    CHECK(backing.Stats().liveAllocations == 0);
}

} // namespace sparks_loc_calls_tests_file
