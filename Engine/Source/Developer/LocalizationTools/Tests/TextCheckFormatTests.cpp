#include "TextCheckTestSupport.h"

// text-check의 인자 대조(Docs/Design/Localization 7.7절 text-check (3a), 10.3절 "인자
// 대조(LZ21a)"): `Format` 호출이 넘긴 인자 이름을 패턴의 인자 이름과 견준다. 따라가는 꼴마다 틀린
// 후보의 오류가, 따라가지 못하는 꼴마다 까닭이 나오는지 본다.
using namespace rocks;

namespace text_check_format_tests_file {

using namespace rocks::texttooltest;
using namespace rocks::textchecktest;

namespace {

// 시험 소스가 쓰는 문구다: 인자가 하나, 둘, 없음.
constexpr StringView Texts = "namespace {\n"
                             "constexpr TextLiteral NameText = Loc(\"Alpha.Name\", \"{Name}\");\n"
                             "constexpr TextLiteral BothText =\n"
                             "    Loc(\"Alpha.Both\", \"{Name} {Count, number}\");\n"
                             "constexpr TextLiteral PlainText = Loc(\"Alpha.Plain\", \"Plain\");\n"
                             "}\n";

constexpr StringView MissingCount =
    "error: the format arguments do not match text 'Alpha.Both': missing 'Count'\n";

// 모듈 하나(Alpha)에 소스와 헤더를 두고 text-check --formats를 돌린다. header가 비면 헤더가 없다.
int32 RunFormats(StringView source, StringView header, CapturedOutput& captured) {
    CommandScratch scratch;
    scratch.MakeFolder("Engine/Content/Localization");
    scratch.Write("Core/Source/Runtime/Alpha/Alpha.Build.cs", "// rules\n");
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp", source);
    if (!header.IsEmpty()) {
        scratch.Write("Core/Source/Runtime/Alpha/Public/Alpha/Alpha.h", header);
    }

    const String root = RootArgument(scratch);
    Sync(root);
    const StringView args[] = {root.View(), "--formats"};
    return RunCheck(Span<const StringView>(args), captured);
}

String Joined(StringView first, StringView second) {
    String text(TextAllocator());
    CHECK(text.TryAssign(first));
    CHECK(text.TryAppend(second));
    return text;
}

usize CountOf(StringView text, StringView part) {
    usize count = 0;
    usize at = text.Find(part, StringComparison::CaseSensitive);
    while (at != IndexNone) {
        ++count;
        const usize next = at + part.ByteCount();
        text = text.SliceBytes(next, text.ByteCount() - next);
        at = text.Find(part, StringComparison::CaseSensitive);
    }

    return count;
}

// 호출 하나인 소스다. errors는 나와야 하는 오류 메시지의 끝(빈 줄이면 오류 없음), gap은 대조하지
// 못한 까닭(비면 모두 대조)이다.
struct FormatCase {
    StringView source;
    StringView error;
    StringView gap;
};

void CheckCase(const FormatCase& expected, StringView header = {}) {
    const String source = Joined(Texts, expected.source);
    CapturedOutput captured;
    const int32 code = RunFormats(source.View(), header, captured);
    const StringView out = captured.out.View();
    const StringView err = captured.err.View();
    bool passed =
        code == (expected.error.IsEmpty() ? TextCheckCommandSuccess : TextCheckCommandFailed);
    passed =
        passed && (expected.error.IsEmpty() ? err == "text-check: 0 errors, 0 warnings\n"
                                            : err.Contains(expected.error) &&
                                                  err.EndsWith("text-check: 1 errors, 0 warnings\n",
                                                               StringComparison::CaseSensitive));
    if (expected.gap.IsEmpty()) {
        passed = passed && out == "text-check: 1 format calls, 0 not compared\n";
    } else {
        passed = passed && out.Contains(expected.gap) &&
                 out.EndsWith("text-check: 1 format calls, 1 not compared\n",
                              StringComparison::CaseSensitive);
    }

    CHECK(passed);
    if (!passed) {
        printf("--- source\n%.*s\n", static_cast<int>(expected.source.ByteCount()),
               expected.source.Data());
        Show(captured);
    }
}

} // namespace

// 모자람·남음·둘 다·두 번 넘김을 호출의 `Format` 자리에 오류로 낸다.
TEST(TextCheckFormats_ReportsEachKindOfMismatch) {
    CheckCase({"auto a = NameText.Format({{\"Name\", x}});\n", "", ""});
    CheckCase({"auto a = BothText.Format({{\"Count\", 1}, {\"Name\", x}});\n", "", ""});
    CheckCase({"auto a = PlainText.Format({});\n", "", ""});
    CheckCase({"auto a = BothText.Format({{\"Name\", x}});\n", MissingCount, ""});
    CheckCase({"auto a = BothText.Format({});\n",
               "match text 'Alpha.Both': missing 'Name', 'Count'\n", ""});
    CheckCase({"auto a = NameText.Format({{\"Name\", x}, {\"Other\", y}, {\"More\", z}});\n",
               "match text 'Alpha.Name': unused 'Other', 'More'\n", ""});
    CheckCase({"auto a = NameText.Format({{\"name\", x}});\n",
               "match text 'Alpha.Name': missing 'Name', unused 'name'\n", ""});
    CheckCase({"auto a = NameText.Format({{\"Name\", x}, {\"Name\", y}});\n",
               "match text 'Alpha.Name': repeated 'Name'\n", ""});

    // 자리는 `Format` 식별자다(문구 여섯 줄 다음).
    const String source =
        Joined(Texts, "auto a = Text::Format(\n    BothText, {{\"Name\", x}});\n");
    CapturedOutput captured;
    CHECK(RunFormats(source.View(), {}, captured) == TextCheckCommandFailed);
    CHECK(captured.err.View().StartsWith(
        "Core/Source/Runtime/Alpha/Private/Alpha.cpp:7:16: error: the format arguments",
        StringComparison::CaseSensitive));
}

// 값 안의 쉼표·괄호·문자열은 인자를 나누지 않는다. 서식 문법이 요구하는 이름만 센다.
TEST(TextCheckFormats_ReadsValuesAndPatternsAsWhole) {
    CheckCase({"auto a = BothText.Format({{\"Name\", Pick(a, {b, c}, \"}, {\")}, "
               "{\"Count\", static_cast<Map<int, int>>(n)},});\n",
               "", ""});
    CheckCase({"auto a = Loc(\"Alpha.Plural\", \"{Count, plural, one {# of {Total}} other "
               "{'{Quoted' ''}}\").Format({{\"Count\", n}, {\"Total\", t}});\n",
               "", ""});
    CheckCase({"// BothText.Format({{\"Name\", x}})\n"
               "/* BothText.Format({}) */ const char* s = \"BothText.Format({})\";\n"
               "auto a = NameText.Format({{\"Name\", x}});\n",
               "", ""});
}

// 패턴을 따라가는 꼴이다. 모두 BothText에 닿으므로 Count가 모자라다.
TEST(TextCheckFormats_FollowsPatternForms) {
    const StringView forms[] = {
        "auto a = Text::Format(BothText, {{\"Name\", x}});\n",
        "auto a = rocks::Text::Format(Text(BothText), {{\"Name\", x}});\n",
        "auto a = Text::Format((Text{BothText}.Clone()), {{\"Name\", x}});\n",
        "auto a = Text::Format(Move(BothText), {{\"Name\", x}});\n",
        "auto a = (BothText).Format({{\"Name\", x}});\n",
        "Text F() { return (BothText).Format({{\"Name\", x}}); }\n",
        "void F() { const TextLiteral& text = BothText; Use(text.Format({{\"Name\", x}})); }\n",
        "void F() { const auto text{BothText}; Use(text.Format({{\"Name\", x}})); }\n",
        "void F() { Text text = Text(BothText); Use(Text::Format(text, {{\"Name\", x}})); }\n",
        "void F() { for (const TextLiteral& text : Table) { Use(text); }\n"
        "  const TextLiteral local[] = {BothText}; Use(local[i].Format({{\"Name\", x}})); }\n",
        "constexpr TextLiteral Table[] = {NameText, BothText};\n"
        "void F() { for (const TextLiteral& text : Table) Use(text.Format({{\"Name\", x}})); }\n",
        "namespace inner { constexpr TextLiteral Named = BothText; }\n"
        "auto a = inner::Named.Format({{\"Name\", x}});\n",
        "struct Row { static constexpr TextLiteral Title = BothText; };\n"
        "auto a = Text::Format(Row::Title, {{\"Name\", x}});\n",
        "auto a = Text::Format(static_cast<bool>(c) ? NameText : BothText, {{\"Name\", x}});\n",
        "void F() { const TextLiteral& text = c ? NameText : d ? NameText : BothText;\n"
        "  Use(text.Format({{\"Name\", x}})); }\n",
        "auto a = (c ? d ? BothText : NameText : NameText).Format({{\"Name\", x}});\n"};
    for (const StringView form : forms) {
        CheckCase({form, MissingCount, ""});
    }
}

// 조건식에서 틀린 후보만 오류다(저장 실패 창이 멈춘 꼴 — 후보마다 다른 인자를 쓴다).
TEST(TextCheckFormats_ChecksEveryChoiceOfAConditional) {
    CheckCase({"auto a = Text::Format(first ? NameText : BothText, {{\"Name\", x}, "
               "{\"Count\", n}});\n",
               "match text 'Alpha.Name': unused 'Count'\n", ""});
    CheckCase({"auto a = Text::Format(first ? NameText : NameText, {{\"Name\", x}});\n", "", ""});
}

// 인자를 따라가는 꼴이다.
TEST(TextCheckFormats_FollowsArgumentForms) {
    const StringView forms[] = {"void F() { const TextArgument arguments[] = {{\"Name\", x}};\n"
                                "  Use(Text::Format(Text(BothText), arguments)); }\n",
                                "void F() { const TextArgument arguments[] = {{\"Name\", x}};\n"
                                "  Use(BothText.Format(Span<const TextArgument>(arguments))); }\n",
                                "auto a = BothText.Format({TextArgument{\"Name\", x}});\n",
                                "constexpr StringView NameArgument = \"Name\";\n"
                                "auto a = BothText.Format({{NameArgument, x}});\n",
                                "constexpr char NameArgument[] = \"Name\";\n"
                                "auto a = BothText.Format({{NameArgument, x}});\n"};
    for (const StringView form : forms) {
        CheckCase({form, MissingCount, ""});
    }

    CheckCase({"auto a = Text::Format(PlainText, Span<const TextArgument>());\n", "", ""});
}

// 가까운 선언이 먼 선언을 가린다. 끝난 블록과 다른 함수의 이름은 보이지 않는다.
TEST(TextCheckFormats_UsesTheNearestVisibleDeclaration) {
    CheckCase(
        {"constexpr TextLiteral text = BothText;\n"
         "void F() { const TextLiteral text = NameText; Use(text.Format({{\"Name\", x}})); }\n",
         "", ""});
    CheckCase({"constexpr TextLiteral text = NameText;\n"
               "void G() { const TextLiteral text = BothText; Use(text); }\n"
               "void F() { { const TextLiteral text = BothText; Use(text); }\n"
               "  if (const TextLiteral text = BothText; c) { Use(text); }\n"
               "  Use(text.Format({{\"Name\", x}})); }\n",
               "", ""});
    // 매개변수도 먼 상수를 가린다.
    CheckCase(
        {"constexpr TextLiteral text = BothText;\n"
         "Text F(const TextLiteral& text) noexcept { return text.Format({{\"Name\", x}}); }\n",
         "", "Alpha.cpp:8:"});
    CheckCase({"constexpr TextLiteral text = BothText;\n"
               "struct A { A(TextLiteral text) noexcept : a_{text}, b_(1) {\n"
               "  Use(text.Format({{\"Name\", x}})); } };\n",
               "", "the pattern is a function parameter\n"});
}

// 따라가지 못하는 꼴마다 까닭을 낸다. 오류는 아니다.
TEST(TextCheckFormats_ListsCallsItCannotFollow) {
    const FormatCase cases[] = {
        {"Text F(TextLiteral text) { return Text::Format(Text(text), {{\"Name\", x}}); }\n", "",
         "the pattern is a function parameter\n"},
        {"void F() { const auto add = [&](const TextLiteral& text) noexcept {\n"
         "  return text.Format({{\"Name\", x}}); }; add(BothText); }\n",
         "", "the pattern is a function parameter\n"},
        {"void F() { Use(Text::Format(plan.hint, {{\"Name\", x}})); }\n", "",
         "the pattern is a member\n"},
        {"struct Row { TextLiteral text = BothText;\n"
         "  Text Make() const { return text.Format({{\"Name\", x}}); } };\n",
         "", "the pattern is a member\n"},
        {"auto a = PatternOf(kind).Format({{\"Name\", x}});\n", "",
         "the pattern is returned by a function\n"},
        {"auto a = Pick<int>(BothText).Format({{\"Name\", x}});\n", "",
         "the pattern is returned by a function\n"},
        {"void F() { const TextLiteral* text = &BothText; Use(text->Format({{\"Name\", x}})); }\n",
         "", "the pattern is behind a pointer\n"},
        {"void F() { TextLiteral text = BothText; if (c) { text = NameText; }\n"
         "  Use(text.Format({{\"Name\", x}})); }\n",
         "", "the pattern variable is assigned after its declaration\n"},
        {"void F() { TextLiteral text = BothText;\n"
         "  for (;;) { Use(text.Format({{\"Name\", x}})); text = NameText; } }\n",
         "", "the pattern variable is assigned after its declaration\n"},
        {"auto a = MissingText.Format({{\"Name\", x}});\n", "",
         "a constant was not found or is ambiguous\n"},
        {"auto a = BothText.Format({{MissingArgument, x}});\n", "",
         "a constant was not found or is ambiguous\n"},
        {"void F() { Use(Text::Format(BothText, arguments.View())); }\n", "",
         "the arguments are not a braced list\n"},
        {"auto a = Text::Format(*BothText, {{\"Name\", x}});\n", "",
         "the pattern is not a text constant\n"},
        {"constexpr TextLiteral A = B;\nconstexpr TextLiteral B = A;\n"
         "auto a = Text::Format(B, {{\"Name\", x}});\n",
         "", "format call not compared: "}};
    for (const FormatCase& expected : cases) {
        CheckCase(expected);
    }

    // 따라간 후보는 그래도 견준다.
    CheckCase({"auto a = Text::Format(c ? BothText : row.text, {{\"Name\", x}});\n", MissingCount,
               "the pattern is a member\n"});
}

// 문구가 아닌 `Format`과 `Text::Format`의 정의는 호출이 아니다. 호출이 없으면 개수 줄도 없다.
TEST(TextCheckFormats_IgnoresOtherFormatFunctions) {
    const String source = Joined(
        Texts, "Text Text::Format(const Text& pattern, Span<const TextArgument> a) noexcept {}\n"
               "auto a = settings.Format();\n"
               "auto b = settings.Format({});\n"
               "auto c = reader->Format(value, spec);\n"
               "auto d = String::Format(\"{}\", value);\n"
               "auto e = Format({{\"Name\", x}});\n"
               "#define MAKE(x) BothText.Format({{\"Name\", x}})\n");
    CapturedOutput captured;
    CHECK(RunFormats(source.View(), {}, captured) == TextCheckCommandSuccess);
    CHECK(captured.out.View().IsEmpty());
    CHECK(captured.err.View() == "text-check: 0 errors, 0 warnings\n");
}

// 전처리 갈래는 모두 읽는다. 갈래가 괄호를 나눠 짝이 맞지 않아도 끝까지 읽는다.
TEST(TextCheckFormats_ReadsEveryPreprocessorBranch) {
    const String branches = Joined(Texts, "#if A\n"
                                          "auto a = BothText.Format({{\"Name\", x}});\n"
                                          "#else\n"
                                          "auto a = NameText.Format({});\n"
                                          "#endif\n");
    CapturedOutput captured;
    CHECK(RunFormats(branches.View(), {}, captured) == TextCheckCommandFailed);
    CHECK(CountOf(captured.err.View(), "the format arguments do not match") == 2);
    CHECK(captured.out.View() == "text-check: 2 format calls, 0 not compared\n");

    CheckCase({"void F() {\n#if A\n  if (a) {\n#else\n  if (b) {\n#endif\n  }\n}\n"
               "}}])\n"
               "auto a = BothText.Format({{\"Name\", x}});\n",
               MissingCount, ""});
    CheckCase(
        {"auto a = Text::Format(BothText, {{\"Name\", x}\n", "", "the brackets do not match\n"});
}

// 헤더의 상수를 찾는다: 적은 한정자가 범위의 끝과 같아야 하고, 여럿이면 대조하지 않는다.
TEST(TextCheckFormats_FindsConstantsInHeaders) {
    const StringView header =
        "#pragma once\n"
        "namespace rocks::ui {\n"
        "class ROCKS_ALPHA_API SharedText final : public Base {\n"
        "public:\n"
        "    static constexpr TextLiteral Title = Loc(\"Alpha.Title\", \"{Name} {Kind}\");\n"
        "    static constexpr StringView KindArgument = \"Kind\";\n"
        "};\n"
        "inline constexpr TextLiteral Rows[] = {Loc(\"Alpha.Row\", \"{Name}\"),\n"
        "                                       Loc(\"Alpha.RowKind\", \"{Name} {Kind}\")};\n"
        "inline constexpr TextLiteral Alias = Other::Text;\n"
        "}\n"
        "namespace one { inline constexpr TextLiteral Twice = Loc(\"Alpha.One\", \"{Name}\"); }\n"
        "namespace two { inline constexpr TextLiteral Twice = Loc(\"Alpha.Two\", \"{Kind}\"); }\n";
    const StringView missing = "match text 'Alpha.Title': missing 'Kind'\n";
    CheckCase({"auto a = ui::SharedText::Title.Format({{\"Name\", x}});\n", missing, ""}, header);
    CheckCase({"auto a = Text::Format(SharedText::Title, {{\"Name\", x}});\n", missing, ""},
              header);
    CheckCase({"auto a = Title.Format({{\"Name\", x}, {SharedText::KindArgument, y}});\n", "", ""},
              header);
    CheckCase({"auto a = ui::Rows[index].Format({{\"Name\", x}});\n",
               "match text 'Alpha.RowKind': missing 'Kind'\n", ""},
              header);
    CheckCase({"auto a = one::Twice.Format({{\"Name\", x}});\n", "", ""}, header);
    const StringView unknown = "a constant was not found or is ambiguous\n";
    CheckCase({"auto a = Twice.Format({{\"Name\", x}});\n", "", unknown}, header);
    CheckCase({"auto a = other::Title.Format({{\"Name\", x}});\n", "", unknown}, header);
    CheckCase({"auto a = ui::Alias.Format({{\"Name\", x}});\n", "", unknown}, header);
}

// 같은 이름이면 자기 모듈의 헤더가 먼저다. 다른 모듈의 .cpp에 있는 상수는 보지 않는다.
TEST(TextCheckFormats_PrefersConstantsOfTheSameModule) {
    CommandScratch scratch;
    scratch.MakeFolder("Engine/Content/Localization");
    const StringView rules = "// rules\n";
    scratch.Write("Core/Source/Runtime/Alpha/Alpha.Build.cs", rules);
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = SharedText.Format({{\"Name\", x}});\n"
                  "auto b = OnlyBeta.Format({{\"Name\", x}});\n"
                  "auto c = HiddenText.Format({{\"Name\", x}});\n");
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.h",
                  "constexpr TextLiteral SharedText = Loc(\"Alpha.Shared\", \"{Name}\");\n");
    scratch.Write("Core/Source/Runtime/Beta/Beta.Build.cs", rules);
    scratch.Write("Core/Source/Runtime/Beta/Public/Beta/Beta.h",
                  "constexpr TextLiteral SharedText = Loc(\"Beta.Shared\", \"{Kind}\");\n"
                  "constexpr TextLiteral OnlyBeta = Loc(\"Beta.Only\", \"{Kind}\");\n");
    scratch.Write("Core/Source/Runtime/Beta/Private/Beta.cpp",
                  "constexpr TextLiteral HiddenText = Loc(\"Beta.Hidden\", \"{Kind}\");\n");
    const String root = RootArgument(scratch);
    Sync(root);
    const StringView args[] = {root.View(), "--formats"};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandFailed);
    CHECK(captured.err.View() ==
          "Core/Source/Runtime/Alpha/Private/Alpha.cpp:2:19: error: the format arguments do not "
          "match text 'Beta.Only': missing 'Kind', unused 'Name'\n"
          "text-check: 1 errors, 0 warnings\n");
    CHECK(captured.out.View() ==
          "Core/Source/Runtime/Alpha/Private/Alpha.cpp:3:21: format call not compared: a constant "
          "was not found or is ambiguous\n"
          "text-check: 3 format calls, 1 not compared\n");
}

// 번역하지 않는 문구도 패턴이다. 원문은 이스케이프해 한 줄로 적고, 서식 문법이 틀리면 그 오류다.
TEST(TextCheckFormats_ChecksInvariantPatterns) {
    CheckCase({"auto a = Invariant(\"{A}: {B}\").Format({{\"A\", x}, {\"B\", y}});\n", "", ""});
    CheckCase({"auto a = Invariant(\"\\\"{A}\\\"\\n{B}\").Format({{\"A\", x}});\n",
               "match the Invariant text \"\\\"{A}\\\"\\n{B}\": missing 'B'\n", ""});
    CheckCase({"auto a = Invariant(\"{A\").Format({{\"A\", x}});\n",
               "error: the Invariant text \"{A\" is not a valid format pattern\n", ""});
}

// --formats가 없으면 개수만 낸다. 두 번 주면 사용법 오류다.
TEST(TextCheckFormats_OptionListsOnlyWhenAsked) {
    CommandScratch scratch;
    MakeCleanRepository(scratch);
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Text::Format(plan.hint, {{\"Name\", x}});\n");
    const String root = RootArgument(scratch);
    Sync(root);
    const StringView args[] = {root.View(), "--cultures=ko"};
    CapturedOutput captured;
    CHECK(RunCheck(Span<const StringView>(args), captured) == TextCheckCommandSuccess);
    CHECK(captured.out.View().StartsWith("text-check: 1 format calls, 1 not compared\n",
                                         StringComparison::CaseSensitive));
    CHECK(!captured.out.View().Contains("format call not compared"));

    const StringView twice[] = {root.View(), "--formats", "--formats"};
    CapturedOutput usage;
    CHECK(RunCheck(Span<const StringView>(twice), usage) == TextCheckCommandUsage);
    CHECK(usage.err.View().StartsWith("text-check: --formats is given twice\n",
                                      StringComparison::CaseSensitive));
}

} // namespace text_check_format_tests_file
