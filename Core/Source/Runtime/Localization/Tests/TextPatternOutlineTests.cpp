#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextAllocatorOverride.h>
#include <Localization/TextPatternOutline.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace text_pattern_outline_tests_file {

// 서식 문구 구조 꺼내기 시험이다(Docs/Design/Localization 5.2절 "구조 꺼내기", LZ3c2a).

TEST(TextPatternOutline_CollectsArgumentsAndValues) {
    TextPatternOutline outline;
    // "{Name}"은 6 byte, josa 자리는 17 byte(을은 3 byte)라 number 자리는 24 byte에서 시작한다.
    const StringView pattern =
        "{Name}{Name, josa, \xEC\x9D\x84} {Count, number}{Count, number, ::group-off}";
    auto read = outline.Read(pattern);
    REQUIRE(read);
    CHECK(!read.Value().Failed());

    const Span<const TextPatternOutline::Argument> arguments = outline.Arguments();
    REQUIRE(arguments.Size() == 2);
    CHECK(arguments[0].name == "Name");
    CHECK(arguments[0].use == TextArgumentUse::Any);
    CHECK(arguments[1].name == "Count");
    CHECK(arguments[1].use == TextArgumentUse::Number);

    const Span<const TextPatternOutline::Value> values = outline.Values();
    REQUIRE(values.Size() == 4);
    CHECK(values[0].name == "Name" && values[0].style == TextPatternValueStyle::Plain);
    CHECK(values[0].offset == 0);
    CHECK(values[1].name == "Name" && values[1].style == TextPatternValueStyle::Josa);
    CHECK(values[1].offset == 6);
    CHECK(values[2].name == "Count" && values[2].style == TextPatternValueStyle::Number);
    CHECK(values[2].offset == 24);
    CHECK(values[3].style == TextPatternValueStyle::NumberUngrouped);
    CHECK(outline.UsesJosa());
    CHECK(outline.Choices().IsEmpty());
    CHECK(outline.FindArgument("Count") == &arguments[1]);
    CHECK(outline.FindArgument("Total") == nullptr);
}

TEST(TextPatternOutline_CollectsChoicesAndSelectors) {
    TextPatternOutline outline;
    const StringView pattern = "{Count, plural, =0 {none} one {# file} other {{Kind, select, doc "
                               "{# doc} other {x}}}} {Place, selectordinal, two {a} other {b}}";
    auto read = outline.Read(pattern);
    REQUIRE(read);
    REQUIRE(!read.Value().Failed());

    // 안쪽 select가 바깥 plural보다 먼저 닫힌다.
    const Span<const TextPatternOutline::Choice> choices = outline.Choices();
    REQUIRE(choices.Size() == 3);
    CHECK(choices[0].name == "Kind");
    CHECK(choices[0].kind == TextPatternChoice::Select);
    CHECK(choices[0].offset == pattern.Find("{Kind", StringComparison::CaseSensitive));
    CHECK(choices[1].name == "Count");
    CHECK(choices[1].kind == TextPatternChoice::Plural);
    CHECK(choices[1].offset == 0);
    CHECK(choices[2].name == "Place");
    CHECK(choices[2].kind == TextPatternChoice::Ordinal);

    const Span<const TextPatternOutline::Selector> kind = outline.Selectors(choices[0]);
    REQUIRE(kind.Size() == 2);
    CHECK(kind[0].keyword == "doc" && !kind[0].exact);
    CHECK(kind[1].keyword == "other");

    const Span<const TextPatternOutline::Selector> count = outline.Selectors(choices[1]);
    REQUIRE(count.Size() == 3);
    CHECK(count[0].exact && count[0].exactValue == 0 && count[0].keyword.IsEmpty());
    CHECK(count[1].keyword == "one");
    CHECK(count[2].keyword == "other");
    CHECK(outline.Selectors(choices[2]).Size() == 2);

    const Span<const TextPatternOutline::Argument> arguments = outline.Arguments();
    REQUIRE(arguments.Size() == 3);
    CHECK(outline.FindArgument("Kind")->use == TextArgumentUse::Text);
    CHECK(outline.FindArgument("Count")->use == TextArgumentUse::Number);
    CHECK(!outline.UsesJosa());
    CHECK(outline.Values().IsEmpty());
}

TEST(TextPatternOutline_LiteralCharsMatchCheck) {
    const StringView patterns[] = {
        "abc {Name} \xEA\xB0\x80\xEB\x82\x98",
        "Delete {Count, plural, one {# asset} other {# assets}}?",
        "{Kind, select, a {short} other {a much longer case}} end",
    };
    for (const StringView pattern : patterns) {
        TextPatternOutline outline;
        auto read = outline.Read(pattern);
        REQUIRE(read);
        REQUIRE(!read.Value().Failed());
        detail::TextPatternArgumentSet arguments;
        usize expected = 0;
        REQUIRE(!CheckTextPattern(pattern, arguments, &expected).Failed());
        CHECK(outline.LiteralChars() == expected);
    }

    TextPatternOutline plain;
    REQUIRE(plain.Read("abc {Name} \xEA\xB0\x80\xEB\x82\x98"));
    CHECK(plain.LiteralChars() == 7);
}

TEST(TextPatternOutline_SyntaxErrorsAreValuesAndClearLists) {
    TextPatternOutline outline;
    REQUIRE(outline.Read("{Name} {Count, plural, one {a} other {b}}"));
    CHECK(outline.Arguments().Size() == 2);

    // 다음 Read는 앞 결과를 버린다. 문법 오류면 목록이 비고 오류 위치를 값으로 돌려준다.
    auto broken = outline.Read("{Count, plural, one {x}}");
    REQUIRE(broken);
    CHECK(broken.Value().error == TextPatternError::MissingOtherCase);
    CHECK(broken.Value().offset == 0);
    CHECK(outline.Arguments().IsEmpty());
    CHECK(outline.Values().IsEmpty());
    CHECK(outline.Choices().IsEmpty());
    CHECK(outline.LiteralChars() == 0);

    auto unknown = outline.Read("{Name, spellout}");
    REQUIRE(unknown);
    CHECK(unknown.Value().error == TextPatternError::UnknownArgumentType);

    auto plain = outline.Read("no arguments");
    REQUIRE(plain);
    CHECK(!plain.Value().Failed());
    CHECK(outline.Arguments().IsEmpty());
    CHECK(outline.LiteralChars() == 12);
}

TEST(TextPatternOutline_AllocationFailuresAreReported) {
    SystemAllocator system;
    const StringView pattern = "{Name} {Count, plural, one {# {Kind, select, a {x} other {y}}} "
                               "other {#}} {Name, josa, \xEC\x9D\x84}";
    // n번째 할당을 실패시키며 성공할 때까지 늘린다. 실패는 OutOfMemory이고 목록은 비어 있다.
    constexpr uint64 MaxAttempts = 1000;
    bool succeeded = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !succeeded; ++attempt) {
        test::NFailAllocator failing(system);
        failing.FailOnAttempt(attempt);
        ScopedTextAllocatorOverride scope(failing);
        TextPatternOutline outline;
        auto read = outline.Read(pattern);
        if (!read) {
            CHECK(read.Error() == ErrorCode::OutOfMemory);
            CHECK(outline.Arguments().IsEmpty());
            CHECK(outline.Values().IsEmpty());
            CHECK(outline.Choices().IsEmpty());
            continue;
        }

        succeeded = true;
        CHECK(!read.Value().Failed());
        CHECK(outline.Arguments().Size() == 3);
        CHECK(outline.Values().Size() == 2);
        CHECK(outline.Choices().Size() == 2);
    }

    CHECK(succeeded);
}

TEST(TextPatternOutline_ValuesInsideCasesAndReRead) {
    TextPatternOutline outline;
    const StringView pattern =
        "{C, plural, one {{Name} x} other {{Name, josa, \xEC\x9D\x84} {C, number}}}";
    auto read = outline.Read(pattern);
    REQUIRE(read);
    REQUIRE(!read.Value().Failed());
    // case 본문 안의 값 자리도 문구에 나온 순으로 모인다. 선택 인자는 그 뒤 한 번이다.
    const Span<const TextPatternOutline::Value> values = outline.Values();
    REQUIRE(values.Size() == 3);
    CHECK(values[0].style == TextPatternValueStyle::Plain);
    CHECK(values[0].offset == pattern.Find("{Name}", StringComparison::CaseSensitive));
    CHECK(values[1].style == TextPatternValueStyle::Josa);
    CHECK(values[1].offset == pattern.Find("{Name, josa", StringComparison::CaseSensitive));
    CHECK(values[2].name == "C" && values[2].style == TextPatternValueStyle::Number);
    REQUIRE(outline.Choices().Size() == 1);
    CHECK(outline.FindArgument("C")->use == TextArgumentUse::Number);

    // 성공한 Read 뒤 다른 문구를 읽으면 앞 값이 남지 않는다.
    auto again = outline.Read("{Other}");
    REQUIRE(again);
    REQUIRE(!again.Value().Failed());
    REQUIRE(outline.Arguments().Size() == 1);
    CHECK(outline.Arguments()[0].name == "Other");
    CHECK(outline.Values().Size() == 1);
    CHECK(outline.Choices().IsEmpty());
    CHECK(!outline.UsesJosa());
}

// 선택 hook을 세는 처리기다(출력 함수는 모두 성공).
struct OutlineHookCounter {
    uint32 checkedValues = 0;
    uint32 checkedChoices = 0;
    bool stopValues = false;
    bool stopChoices = false;

    constexpr TextPatternError OnArgument(StringView, TextArgumentUse) noexcept {
        return TextPatternError::None;
    }

    bool OnLiteral(StringView) noexcept {
        return true;
    }

    bool OnValue(StringView, TextPatternValueStyle, usize, StringView) noexcept {
        return true;
    }

    bool OnChoiceTarget(StringView, TextPatternChoice, StringView,
                        TextPatternChoiceTarget&) noexcept {
        return true;
    }

    bool OnPluralNumber(StringView) noexcept {
        return true;
    }

    bool OnCheckedValue(StringView, TextPatternValueStyle, usize) noexcept {
        ++checkedValues;
        return !stopValues;
    }

    bool OnCheckedChoice(StringView, TextPatternChoice, const TextPatternCase*, usize,
                         usize) noexcept {
        ++checkedChoices;
        return !stopChoices;
    }
};

TEST(TextPatternOutline_HooksOnlyInCheckModeAndStop) {
    const StringView pattern = "a {Name} {Count, plural, one {#} other {{Name}}}";

    // 출력 모드는 선택 hook을 부르지 않는다.
    OutlineHookCounter rendered;
    CHECK(!RenderTextPattern(pattern, rendered).Failed());
    CHECK(rendered.checkedValues == 0);
    CHECK(rendered.checkedChoices == 0);

    OutlineHookCounter checked;
    detail::TextPatternParser<OutlineHookCounter> parser(pattern, checked, false, false);
    usize chars = 0;
    CHECK(!parser.Run(chars).Failed());
    CHECK(checked.checkedValues == 2);
    CHECK(checked.checkedChoices == 1);

    // hook이 false면 그 자리의 '{' 위치로 Stopped다.
    OutlineHookCounter stopValue;
    stopValue.stopValues = true;
    detail::TextPatternParser<OutlineHookCounter> valueParser(pattern, stopValue, false, false);
    const TextPatternFailure valueStop = valueParser.Run(chars);
    CHECK(valueStop.error == TextPatternError::Stopped);
    CHECK(valueStop.offset == 2);
    CHECK(stopValue.checkedValues == 1);

    OutlineHookCounter stopChoice;
    stopChoice.stopChoices = true;
    detail::TextPatternParser<OutlineHookCounter> choiceParser(pattern, stopChoice, false, false);
    const TextPatternFailure choiceStop = choiceParser.Run(chars);
    CHECK(choiceStop.error == TextPatternError::Stopped);
    CHECK(choiceStop.offset == pattern.Find("{Count", StringComparison::CaseSensitive));
}

// 검사 모드 글자 hook(OnCheckedLiteral)이 받은 조각이다.
struct LiteralHookRecorder : OutlineHookCounter {
    static constexpr usize Capacity = 16;

    bool OnCheckedLiteral(StringView bytes, usize offset) noexcept {
        if (count == Capacity || count == stopAfter) {
            return false;
        }

        pieces[count] = bytes;
        offsets[count] = offset;
        ++count;
        return true;
    }

    StringView pieces[Capacity];
    usize offsets[Capacity] = {};
    usize count = 0;
    usize stopAfter = Capacity;
};

// 글자 hook은 검사 모드에서 따옴표 규칙을 푼 글자 구간을 모든 case 본문까지 문구 순으로 받는다
// (offset은 조각 첫 byte). false면 그 조각 위치로 Stopped다. 출력 모드는 부르지 않는다.
TEST(TextPatternOutline_LiteralHookGetsUnquotedPieces) {
    const StringView pattern = "a'{'b''c {N} {C, plural, one {#y} other {z'#'}}";
    LiteralHookRecorder checked;
    detail::TextPatternParser<LiteralHookRecorder> parser(pattern, checked, false, false);
    usize chars = 0;
    CHECK(!parser.Run(chars).Failed());
    const StringView expectedPieces[] = {"a", "{", "b'", "c ", " ", "y", "z", "#"};
    const usize expectedOffsets[] = {0, 2, 4, 7, 12, 31, 41, 43};
    REQUIRE(checked.count == 8);
    for (usize index = 0; index < checked.count; ++index) {
        CHECK(checked.pieces[index] == expectedPieces[index]);
        CHECK(checked.offsets[index] == expectedOffsets[index]);
    }

    LiteralHookRecorder stopped;
    stopped.stopAfter = 2;
    detail::TextPatternParser<LiteralHookRecorder> stopParser(pattern, stopped, false, false);
    const TextPatternFailure stop = stopParser.Run(chars);
    CHECK(stop.error == TextPatternError::Stopped);
    CHECK(stop.offset == 4);

    LiteralHookRecorder rendered;
    CHECK(!RenderTextPattern(pattern, rendered).Failed());
    CHECK(rendered.count == 0);
}

} // namespace text_pattern_outline_tests_file
