#include <TestSupport/Test.h>
#include <Localization/CodeTextId.h>
#include <Localization/Loc.h>
#include <Localization/TextPattern.h>
#include "TextContextTestSupport.h"
#include <Platform/PlatformMath.h>

// 서식 문법(Docs/Design/Localization 5.2·5.3절)과 해석(5.6절, 임시 영어 규칙 5.5절 — LZ1c).
using namespace rocks;

namespace text_pattern_tests_file {

namespace {

// 컴파일 때 검사가 같은 파서를 쓰는지 상수 평가로 본다.
constexpr TextPatternFailure Check(StringView pattern) noexcept {
    detail::TextPatternArgumentSet arguments;
    return CheckTextPattern(pattern, arguments);
}

constexpr bool Fails(StringView pattern, TextPatternError error, usize offset) noexcept {
    const TextPatternFailure failure = Check(pattern);
    return failure.error == error && failure.offset == offset;
}

constexpr usize LiteralChars(StringView pattern) noexcept {
    detail::TextPatternArgumentSet arguments;
    usize chars = 0;
    (void)CheckTextPattern(pattern, arguments, &chars);
    return chars;
}

static_assert(!Check("Hello").Failed());
static_assert(!Check("Don't '{' quote '}' it''s").Failed());
static_assert(!Check("{Count, plural, =0 {none} one {# item} other {# items}}").Failed());
static_assert(!Check("{Place, selectordinal, one {#st} two {#nd} few {#rd} other {#th}}").Failed());
static_assert(!Check("{Gender, select, female {her} male {his} other {their}}").Failed());
static_assert(!Check("{Year, number, ::group-off} { Count , number }").Failed());
static_assert(!Check("{Ratio, number, percent}{Ratio ,number , percent }").Failed());
static_assert(
    !Check("{When, date}{When, date, short}{When, date, medium}{When, date, long}"
           "{When, date, full}{When, time}{When, time, short}{When , time , medium }{When}")
         .Failed());
static_assert(!Check("{When, time, long}{When, time, full}{When , time , ::Hm }").Failed());
static_assert(
    !Check("{When, date, ::y}{When, date, ::yM}{When, date, ::yMd}{When, date, ::yMEd}"
           "{When, date, ::yMMM}{When, date, ::yMMMd}{When, date, ::yMMMEd}"
           "{When, date, ::yMMMM}{When, date, ::yMMMMd}{When, date, ::yMMMMEd}"
           "{When, date, ::Md}{When, date, ::MEd}{When, date, ::MMM}{When, date, ::MMMd}"
           "{When, date, ::MMMEd}{When, date, ::MMMM}{When, date, ::MMMMd}"
           "{When, date, ::MMMMEd}{When, date, ::Ed}{When, date, ::E}{When, date, ::EEEE}")
         .Failed());
static_assert(!Check("{When, time, ::h}{When, time, ::hm}{When, time, ::hms}{When, time, ::H}"
                     "{When, time, ::Hm}{When, time, ::Hms}{When, time, ::ms}")
                   .Failed());
static_assert(!Check("{Took, duration}{Took ,duration }{Took}").Failed());
static_assert(!Check("{Price, number, currency}{Price , number , currency }{Price}").Failed());
static_assert(!Check("{Name}{Name, josa, \xEC\x9D\x84}").Failed());
static_assert(Fails("a}", TextPatternError::UnmatchedCloseBrace, 1));
static_assert(Fails("a {Name", TextPatternError::UnclosedArgument, 7));
static_assert(Fails("{name}", TextPatternError::InvalidArgumentName, 1));
static_assert(Fails("{Na_me}", TextPatternError::InvalidArgumentName, 3));
static_assert(Fails("{Name x}", TextPatternError::InvalidArgumentSyntax, 6));
static_assert(Fails("{N, pluralX, other {a}}", TextPatternError::UnknownArgumentType, 4));
static_assert(Fails("{Name;}", TextPatternError::InvalidArgumentSyntax, 5));
static_assert(Fails("{Name, spellout}", TextPatternError::UnknownArgumentType, 7));
static_assert(Fails("{Name, number, ::percent}", TextPatternError::InvalidNumberStyle, 15));
static_assert(Fails("{Name, number, percents}", TextPatternError::InvalidNumberStyle, 15));
static_assert(Fails("{Name, number, }", TextPatternError::InvalidNumberStyle, 15));
static_assert(Fails("{Name, number, percent x}", TextPatternError::InvalidNumberStyle, 23));
static_assert(Fails("{When, date, tiny}", TextPatternError::InvalidDateTimeStyle, 13));
static_assert(Fails("{When, date, ::yQQQ}", TextPatternError::InvalidDateTimeStyle, 13));
static_assert(Fails("{When, date, ::}", TextPatternError::InvalidDateTimeStyle, 13));
static_assert(Fails("{When, date, :yMd}", TextPatternError::InvalidDateTimeStyle, 13));
static_assert(Fails("{When, date, :: yMd}", TextPatternError::InvalidDateTimeStyle, 13));
static_assert(Fails("{When, date, ::ymd}", TextPatternError::InvalidDateTimeStyle, 13));
static_assert(Fails("{When, date, ::yMd Hm}", TextPatternError::InvalidDateTimeStyle, 19));
static_assert(Fails("{When, date, ::hm}", TextPatternError::InvalidDateTimeStyle, 13));
static_assert(Fails("{When, time, ::yMd}", TextPatternError::InvalidDateTimeStyle, 13));
static_assert(Fails("{When, date, ::yMd", TextPatternError::UnclosedArgument, 18));
static_assert(Fails("{When, date, yMd}", TextPatternError::InvalidDateTimeStyle, 13));
static_assert(Fails("{When, date, }", TextPatternError::InvalidDateTimeStyle, 13));
static_assert(Fails("{When, date short}", TextPatternError::InvalidDateTimeStyle, 12));
static_assert(Fails("{When, time, longer}", TextPatternError::InvalidDateTimeStyle, 13));
static_assert(Fails("{When, date", TextPatternError::UnclosedArgument, 11));
static_assert(Fails("{N, duration, short}", TextPatternError::InvalidArgumentSyntax, 12));
static_assert(Fails("{N, duration", TextPatternError::UnclosedArgument, 12));
static_assert(Fails("{N, number, currency USD}", TextPatternError::InvalidNumberStyle, 21));
static_assert(Fails("{N, duration} {N, number}", TextPatternError::ConflictingArgumentKinds, 15));
static_assert(Fails("{N, duration} {N, date}", TextPatternError::ConflictingArgumentKinds, 15));
static_assert(Fails("{N, number, currency} {N, number}", TextPatternError::ConflictingArgumentKinds,
                    23));
static_assert(Fails("{N, number, currency} {N, plural, other {a}}",
                    TextPatternError::ConflictingArgumentKinds, 23));
static_assert(Fails("{N, date} {N, number}", TextPatternError::ConflictingArgumentKinds, 11));
static_assert(Fails("{N, plural, other {a}} {N, time}", TextPatternError::ConflictingArgumentKinds,
                    24));
static_assert(Fails("{N, date} {N, select, other {b}}", TextPatternError::ConflictingArgumentKinds,
                    11));
static_assert(Fails("{N, plural, single {a} other {b}}", TextPatternError::InvalidSelector, 12));
static_assert(Fails("{N, select, =1 {a} other {b}}", TextPatternError::InvalidSelector, 12));
static_assert(Fails("{N, plural, one {a} one {b} other {c}}", TextPatternError::DuplicateSelector,
                    20));
static_assert(Fails("{N, plural, one a}", TextPatternError::MissingCaseBody, 16));
static_assert(Fails("{N, plural, one {a", TextPatternError::UnclosedCase, 18));
static_assert(Fails("{N, plural, one {a}}", TextPatternError::MissingOtherCase, 0));
static_assert(Fails("{N, josa, \xEC\x97\x90\xEA\xB2\x8C}", TextPatternError::InvalidJosaParticle,
                    10));
static_assert(Fails("{N, plural, other {a}} {N, select, other {b}}",
                    TextPatternError::ConflictingArgumentKinds, 24));
// 깊이 9(맨 위 인자가 1)는 MaxTextFormatDepth(8)를 넘는다.
static_assert(!Check("{A, select, other {{A, select, other {{A, select, other {{A, select, other "
                     "{{A, select, other {{A, select, other {{A, select, other {{B}}}}}}}}}}}}}}}")
                   .Failed());
static_assert(Fails("{A, select, other {{A, select, other {{A, select, other {{A, select, other "
                    "{{A, select, other {{A, select, other {{A, select, other {{A, select, other "
                    "{{B}}}}}}}}}}}}}}}}}",
                    TextPatternError::TooDeep, 152));
// Loc의 두 단계 검사(작은 칸이 차면 전체 칸으로 다시)는 전체 검사와 같은 결과다.
static_assert(!ValidateTextPattern("{A}{B}{C}{D}{E}{F}").Failed());
static_assert(!ValidateTextPattern(
                   "{N, plural, =0 {a} =1 {b} zero {c} one {d} two {e} few {f} many {g} other {h}}")
                   .Failed());
static_assert(ValidateTextPattern("{N, plural, =0 {a} =1 {b} =2 {c} =3 {d} =4 {e} =5 {f} =1 {g} "
                                  "other {h}}")
                  .error == TextPatternError::DuplicateSelector);
static_assert(ValidateTextPattern("{A}{B}{C}{D}{E, select, other {}} {E, plural, other {}}")
                  .error == TextPatternError::ConflictingArgumentKinds);

// 서식 자리를 뺀 글자 수다(선택 인자는 가장 긴 case, 인용 '' 는 한 글자).
static_assert(LiteralChars("a {N, plural, one {xy} other {xyz}} b''") == 8);
static_assert(LiteralChars("\xED\x95\x9C\xEA\xB8\x80") == 2);

Text Plain(StringView text) noexcept {
    return Text::FromValue(text);
}

StringView Show(const Text& text, ResolvedText& storage,
                const TextContextSnapshot& context = TextContextSnapshot::Source()) {
    auto resolved = ResolveText(text, context);
    CHECK(resolved);
    if (!resolved) {
        return "(resolve failed)";
    }

    storage = Move(resolved.Value());
    return storage.value.View();
}

} // namespace

TEST(TextPattern_PluralChoosesExactThenCategoryAndFormatsHash) {
    ResolvedText out;
    constexpr TextLiteral Items =
        Loc("PatternTest.Items", "{Count, plural, =0 {No items} one {# item} other {# items}}");
    CHECK(Show(Items.Format({{"Count", 0}}), out) == StringView("No items"));
    CHECK(Show(Items.Format({{"Count", 1}}), out) == StringView("1 item"));
    CHECK(Show(Items.Format({{"Count", 2}}), out) == StringView("2 items"));
    CHECK(Show(Items.Format({{"Count", 1234567}}), out) == StringView("1,234,567 items"));
    // 복수 규칙은 절댓값으로 본다(CLDR 피연산자 n·i): -1도 one이다.
    CHECK(Show(Items.Format({{"Count", -1}}), out) == StringView("-1 item"));
    // 실수는 보이는 소수 자리로 고른다: 1.0은 "1"(one), 1.5는 other.
    CHECK(Show(Items.Format({{"Count", 1.0}}), out) == StringView("1 item"));
    CHECK(Show(Items.Format({{"Count", 1.5}}), out) == StringView("1.5 items"));
    CHECK(Show(Items.Format({{"Count", 0.0}}), out) == StringView("No items"));
    CHECK(Show(Items.Format({{"Count", uint64{18446744073709551615u}}}), out) ==
          StringView("18,446,744,073,709,551,615 items"));
}

TEST(TextPattern_OrdinalSelectAndNestedHashScope) {
    ResolvedText out;
    constexpr TextLiteral Place = Loc(
        "PatternTest.Place", "{Place, selectordinal, one {#st} two {#nd} few {#rd} other {#th}}");
    const int64 places[] = {1, 2, 3, 4, 11, 12, 13, 21, 22, 23, 101, 111};
    const StringView expected[] = {"1st",  "2nd",  "3rd",  "4th",  "11th",  "12th",
                                   "13th", "21st", "22nd", "23rd", "101st", "111th"};
    for (usize index = 0; index < sizeof(places) / sizeof(places[0]); ++index) {
        CHECK(Show(Place.Format({{"Place", places[index]}}), out) == expected[index]);
    }

    // select 안의 # 는 글자다(ICU — # 는 plural·selectordinal 바로 아래 문구에서만 숫자다).
    constexpr TextLiteral Who = Loc(
        "PatternTest.Who",
        "{Count, plural, one {{Gender, select, female {her # item} other {# their}}} other {#}}");
    CHECK(Show(Who.Format({{"Count", 1}, {"Gender", Invariant("female")}}), out) ==
          StringView("her # item"));
    CHECK(Show(Who.Format({{"Count", 1}, {"Gender", Invariant("x")}}), out) ==
          StringView("# their"));
    CHECK(Show(Who.Format({{"Count", 5}, {"Gender", Invariant("x")}}), out) == StringView("5"));
}

TEST(TextPattern_NumberStylesRealsAndSpecialValues) {
    ResolvedText out;
    constexpr TextLiteral Pair =
        Loc("PatternTest.Pair", "{Year, number, ::group-off}/{Value, number}/{Value}");
    CHECK(Show(Pair.Format({{"Year", 2026}, {"Value", 1234.5}}), out) ==
          StringView("2026/1,234.5/1,234.5"));
    CHECK(Show(Pair.Format({{"Year", -10000}, {"Value", 0.12345}}), out) ==
          StringView("-10000/0.123/0.123"));
    CHECK(Show(Pair.Format({{"Year", 0}, {"Value", 2.0}}), out) == StringView("0/2/2"));
    const double nan = platform::PlatformMath::QuietNaN<double>();
    const double infinity = platform::PlatformMath::Infinity<double>();
    CHECK(Show(Pair.Format({{"Year", 1}, {"Value", nan}}), out) == StringView("1/NaN/NaN"));
    CHECK(Show(Pair.Format({{"Year", 1}, {"Value", -infinity}}), out) ==
          StringView("1/-\xE2\x88\x9E/-\xE2\x88\x9E"));
    // Text::Integer는 ASCII 고정 표기다(묶음 기호 없음).
    constexpr TextLiteral Value = Loc("PatternTest.Value", "{Value}");
    CHECK(Show(Value.Format({{"Value", Text::Integer(1234567)}}), out) == StringView("1234567"));
}

TEST(TextPattern_JosaWritesBothFormsAfterLatinLetters) {
    ResolvedText out;
    // 라틴 문자 뒤는 받침을 정할 수 없어 두 형태를 함께 쓴다(5.4절 — 받침 판정은 TextJosaTests).
    constexpr TextLiteral Object = Loc(
        "PatternTest.Object", "{Name}{Name, josa, \xEB\xA5\xBC} {Name}{Name, josa, \xEB\xA1\x9C}");
    CHECK(Show(Object.Format({{"Name", Invariant("Rocks")}}), out) ==
          StringView("Rocks\xEC\x9D\x84(\xEB\xA5\xBC) Rocks(\xEC\x9C\xBC)\xEB\xA1\x9C"));
}

TEST(TextPattern_LocalizedSourcesReadAsPatternsAndInvariantsVerbatim) {
    ResolvedText out;
    // 인자가 없어도 서식이다: '{' 는 {, '' 는 '.
    CHECK(Show(Loc("PatternTest.Quote", "'{'Braces'}' and it''s"), out) ==
          StringView("{Braces} and it's"));
    // Invariant·FromValue는 글자 그대로다.
    CHECK(Show(Invariant("'{'x''"), out) == StringView("'{'x''"));
    CHECK(Show(Plain("{Name} ''"), out) == StringView("{Name} ''"));

    // Format 없이 쓴 서식 문구의 인자 자리는 원문대로 보이고 진단에 센다.
    auto bare = ResolveText(Loc("PatternTest.Bare", "Hello {Name}, {Count, plural, other {#}}"),
                            TextContextSnapshot::Source());
    REQUIRE(bare);
    CHECK(bare.Value().value.View() == StringView("Hello {Name}, {Count, plural, other {#}}"));
    CHECK(bare.Value().diagnostics.missingArguments == 2);
}

TEST(TextPattern_TranslationsAreRenderedAndInvalidOnesFallBack) {
    constexpr TextLiteral Items =
        Loc("PatternTest.Translated", "{Count, plural, one {# item} other {# items}}");
    const TextId id = CodeKeyTextId("PatternTest.Translated");
    const uint64 revision = CodeTextSourceRevision(Items.Source());
    const Text text = Items.Format({{"Count", 3}});

    // 번역은 원문 인자의 부분집합만 쓴다(여기서는 같은 인자).
    const CatalogEntry good[] = {{id, revision, "{Count, plural, other {# Stueck}}"}};
    auto catalog = CatalogSnapshot::Create("de", 1, {good, 1});
    REQUIRE(catalog);
    ResolvedText out;
    CHECK(Show(text, out, test::localization::ContextOf(catalog.Value())) ==
          StringView("3 Stueck"));

    // 문법이 틀린 번역은 원문으로 대신하고 센다(들어오는 문을 거치지 않은 번역).
    const CatalogEntry bad[] = {{id, revision, "{Count, plural, one {#}}"}};
    auto broken = CatalogSnapshot::Create("de", 2, {bad, 1});
    REQUIRE(broken);
    auto resolved = ResolveText(text, test::localization::ContextOf(broken.Value()));
    REQUIRE(resolved);
    CHECK(resolved.Value().value.View() == StringView("3 items"));
    CHECK(resolved.Value().diagnostics.invalidTranslations == 1);
}

TEST(TextPattern_FormatAcceptsInvariantPatternsAndLiteralArguments) {
    ResolvedText out;
    // Invariant·FromValue를 pattern으로 쓰면 그때만 서식으로 읽는다.
    const Text line =
        Text::Format(Plain("{First} '{'{Second}'}'"),
                     {{"First", Loc("PatternTest.First", "One")}, {"Second", Invariant("Two")}});
    CHECK(Show(line, out) == StringView("One {Two}"));
    // 같은 이름을 여러 번 써도 인자는 하나다.
    const Text twice = Text::Format(Plain("{A}{A}{A}"), {{"A", Invariant("x")}});
    CHECK(Show(twice, out) == StringView("xxx"));
}

TEST(TextPattern_QuotesAndHashAtRuntime) {
    ResolvedText out;
    // plural 바로 아래에서 '#' 는 글자 #, 밖에서는 ' 와 # 모두 글자다.
    constexpr TextLiteral Hash = Loc("PatternTest.HashQuote", "{N, plural, other {'#' is #}}");
    CHECK(Show(Hash.Format({{"N", 3}}), out) == StringView("# is 3"));
    CHECK(Show(Loc("PatternTest.HashOutside", "a'#b #c"), out) == StringView("a'#b #c"));
    // 닫지 않은 인용은 끝까지 글자다.
    CHECK(Show(Loc("PatternTest.OpenQuote", "a '{b"), out) == StringView("a {b"));
}

TEST(TextPattern_NumberEdgesAndRealOrdinals) {
    ResolvedText out;
    constexpr TextLiteral Items =
        Loc("PatternTest.Edges", "{Count, plural, =0 {No items} one {# item} other {# items}}");
    // -0은 -0으로 보이고(ICU 기본 부호 표시와 같다) =0에 맞는다.
    CHECK(Show(Items.Format({{"Count", -0.0}}), out) == StringView("No items"));
    constexpr TextLiteral Value = Loc("PatternTest.EdgeValue", "{Value}");
    CHECK(Show(Value.Format({{"Value", -0.0}}), out) == StringView("-0"));
    CHECK(Show(Value.Format({{"Value", -0.0001}}), out) == StringView("-0"));
    // 반올림한 표시 값으로 고른다: 0.9996은 "1"(one).
    CHECK(Show(Items.Format({{"Count", 0.9996}}), out) == StringView("1 item"));
    CHECK(Show(Value.Format({{"Value", 0.9994}}), out) == StringView("0.999"));
    // 큰 실수도 버퍼 안에서 묶음 표기한다(309자리 + 묶음 102개).
    const StringView huge = Show(Value.Format({{"Value", 1e308}}), out);
    CHECK(huge.ByteCount() == 411);
    CHECK(huge.Data()[0] == '1' && huge.Data()[3] == ',');
    constexpr TextLiteral Place =
        Loc("PatternTest.RealPlace", "{Place, selectordinal, one {#st} other {#th}}");
    CHECK(Show(Place.Format({{"Place", 1.0}}), out) == StringView("1st"));
    CHECK(Show(Place.Format({{"Place", 1.5}}), out) == StringView("1.5th"));
}

TEST(TextPattern_TranslationArgumentsAndSingleCountedDiagnostics) {
    constexpr TextLiteral Outer = Loc("PatternTest.Outer", "{Item}!");
    const Text text = Outer.Format({{"Item", Loc("PatternTest.Inner", "inner")}});
    const TextId id = CodeKeyTextId("PatternTest.Outer");
    const uint64 revision = CodeTextSourceRevision(Outer.Source());

    // 번역이 원문에 없는 인자를 쓰면 그 자리는 원문대로 보이고 센다.
    const CatalogEntry renamed[] = {{id, revision, "{Other}?"}};
    auto catalog = CatalogSnapshot::Create("de", 1, {renamed, 1});
    REQUIRE(catalog);
    auto shown = ResolveText(text, test::localization::ContextOf(catalog.Value()));
    REQUIRE(shown);
    CHECK(shown.Value().value.View() == StringView("{Other}?"));
    CHECK(shown.Value().diagnostics.missingArguments == 1);

    // 문법이 틀린 번역은 출력·진단을 남기기 전에 걸러진다(원문으로 한 번만 푼다).
    const CatalogEntry broken[] = {{id, revision, "{Item} {"}};
    auto bad = CatalogSnapshot::Create("de", 2, {broken, 1});
    REQUIRE(bad);
    auto fallback = ResolveText(text, test::localization::ContextOf(bad.Value()));
    REQUIRE(fallback);
    CHECK(fallback.Value().value.View() == StringView("inner!"));
    CHECK(fallback.Value().diagnostics.invalidTranslations == 1);
    // Inner(번역 없음)만 한 번 센다.
    CHECK(fallback.Value().diagnostics.missingTranslations == 1);
}

} // namespace text_pattern_tests_file
