#include <TestSupport/Test.h>
#include <TestSupport/NFailAllocator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Localization/TextAllocatorOverride.h>
#include "TextContextTestSupport.h"

using namespace rocks;
namespace text_tests_file {

namespace {
constexpr TextId GreetingId{10, 20};
constexpr char Korean[] = "\xED\x95\x9C\xEA\xB8\x80";
constexpr char Emoji[] = "\xF0\x9F\x8E\xAE";

void CheckText(const Text& text, StringView expected,
               const TextContextSnapshot& context = TextContextSnapshot::Source()) {
    auto resolved = ResolveText(text, context);
    REQUIRE(resolved);
    CHECK(resolved.Value().value.View() == expected);
}

// 형식만 바꾼 Format 하나다(인자 하나).
Text FormatOne(const Text& pattern, StringView name, const Text& value) {
    const TextArgument args[] = {{name, value}};
    return Text::Format(pattern, {args, 1});
}
} // namespace

TEST(TextFromValueOwnsUtf8AndEmbeddedNullAfterInputDestruction) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        Text text;
        {
            char scratch[] = {'a', '\0', '\xED', '\x95', '\x9C'};
            text = Text::FromValue(StringView(scratch, sizeof(scratch)));
            REQUIRE(text.IsValid());
            for (char& byte : scratch) {
                byte = 'x';
            }
        }
        const char expected[] = {'a', '\0', '\xED', '\x95', '\x9C'};
        auto output = ResolveText(text, TextContextSnapshot::Source());
        REQUIRE(output);
        text.Reset();
        CHECK(output.Value().value.View() == StringView(expected, sizeof(expected)));
        CHECK(output.Value().diagnostics.missingTranslations == 0);
        CHECK(output.Value().diagnostics.staleTranslations == 0);
        CHECK(output.Value().value.CStr()[sizeof(expected)] == '\0');
        // 저장된 데이터를 읽는 경로(Localized)는 잘못된 UTF-8을 오류로 돌려준다. FromValue는 계약
        // 위반으로 Fatal이다(TextFatalTests).
        auto invalid = Text::Localized(GreetingId, 1, StringView("\xC0\xAF", 2));
        CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextIntegerHasExactSignedDecimalBoundaryGoldens) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        const int64 numbers[] = {0, -1, 9223372036854775807LL, (-9223372036854775807LL - 1)};
        const char* expected[] = {"0", "-1", "9223372036854775807", "-9223372036854775808"};
        for (usize index = 0; index < 4; ++index) {
            Text text = Text::Integer(numbers[index]);
            REQUIRE(text.IsValid());
            CheckText(text, expected[index]);
        }
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextFormatNumberArgumentsUseTemporaryEnglishRules) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        Text pattern = Text::FromValue("{Signed} {Unsigned} {Real} {Small}");
        const uint64 big = 18446744073709551615ULL;
        const int8 small = -8;
        Text text = Text::Format(
            pattern, {{"Signed", -42}, {"Unsigned", big}, {"Real", 2.5}, {"Small", small}});
        REQUIRE(text.IsValid());
        // 숫자 인자는 언어 규칙으로 쓴다(지금은 임시 영어 — 묶음 , 3자리, 5.5절).
        CheckText(text, "-42 18,446,744,073,709,551,615 2.5 -8");
        // 숫자 이력은 저장할 수 있는 형태가 아니다.
        TextPersistentView view;
        CHECK(!text.TryGetPersistentForm(view));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextLocalizedDistinguishesMissingStaleAndMatchingTranslation) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        auto text = Text::Localized(GreetingId, 2, "source fallback");
        REQUIRE(text);
        auto missing = ResolveText(text.Value(), TextContextSnapshot::Source());
        REQUIRE(missing);
        CHECK(missing.Value().value.View() == StringView("source fallback"));
        // 원문 언어(빈 사슬)는 번역을 찾지 않으므로 세지 않는다(5.6절).
        CHECK(missing.Value().diagnostics.missingTranslations == 0);
        CHECK(missing.Value().diagnostics.staleTranslations == 0);
        const CatalogEntry staleEntry[] = {{GreetingId, 1, "old translation"}};
        auto staleCatalog = CatalogSnapshot::Create("ko", 10, {staleEntry, 1});
        REQUIRE(staleCatalog);
        auto stale = ResolveText(text.Value(), test::localization::ContextOf(staleCatalog.Value()));
        REQUIRE(stale);
        CHECK(stale.Value().value.View() == StringView("source fallback"));
        CHECK(stale.Value().diagnostics.missingTranslations == 0);
        CHECK(stale.Value().diagnostics.staleTranslations == 1);
        const CatalogEntry correctEntry[] = {{GreetingId, 2, Korean}};
        auto correctCatalog = CatalogSnapshot::Create("ko", 11, {correctEntry, 1});
        REQUIRE(correctCatalog);
        auto translated =
            ResolveText(text.Value(), test::localization::ContextOf(correctCatalog.Value()));
        REQUIRE(translated);
        CHECK(translated.Value().value.View() == StringView(Korean));
        CHECK(translated.Value().diagnostics.missingTranslations == 0);
        CHECK(translated.Value().diagnostics.staleTranslations == 0);
        const CatalogEntry unrelatedEntry[] = {{{100, 200}, 2, "unrelated"}};
        auto unrelated = CatalogSnapshot::Create("en", 3, {unrelatedEntry, 1});
        REQUIRE(unrelated);
        auto absent = ResolveText(text.Value(), test::localization::ContextOf(unrelated.Value()));
        REQUIRE(absent);
        CHECK(absent.Value().value.View() == StringView("source fallback"));
        CHECK(absent.Value().diagnostics.missingTranslations == 1);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextFormatUnicodeQuotesRepeatedNamesAndOpaqueArgumentBraces) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        // '{' 와 '}' 는 인용한 글자다(ICU 따옴표 — {{·}} 이스케이프는 없어졌다). 인자의 결과에 든
        // 중괄호는 다시 읽지 않는다.
        Text pattern =
            Text::FromValue("\xED\x95\x9C\xEA\xB8\x80 '{' {Item} '}' \xF0\x9F\x8E\xAE {Item}");
        Text argument = Text::FromValue("{unbound} \xF0\x9F\x8E\xAE");
        Text text = Text::Format(pattern, {{"Item", argument}});
        REQUIRE(text.IsValid());
        CheckText(text, "\xED\x95\x9C\xEA\xB8\x80 { {unbound} \xF0\x9F\x8E\xAE } \xF0\x9F\x8E\xAE "
                        "{unbound} \xF0\x9F\x8E\xAE");
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextFormatRetainsHistoryAndCopiesNamesAfterScratchDestruction) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        Text formatted;
        {
            String source(allocator);
            String argumentName(allocator);
            REQUIRE(source.TryAssign("hello {Player}"));
            REQUIRE(argumentName.TryAssign("Player"));
            Text pattern = Text::FromValue(source.View());
            Text value = Text::FromValue(Korean);
            formatted = FormatOne(pattern, argumentName.View(), value);
            REQUIRE(formatted.IsValid());
            REQUIRE(source.TryAssign("overwritten"));
            REQUIRE(argumentName.TryAssign("different"));
        }
        Text retained = formatted.Clone();
        Text moved(Move(formatted));
        CHECK(!formatted.IsValid());
        moved.Reset();
        CheckText(retained, "hello \xED\x95\x9C\xEA\xB8\x80");
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextFormatDataPatternErrorsKeepThePatternVisible) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        // 데이터(에셋 Localized) pattern의 문법 오류는 Format이 Error 로그와 pattern 그대로를
        // 돌려주고, 해석은 원문 글자 그대로 낸다(화면에 보여 문제가 숨지 않는다 — 4.6절). 코드
        // pattern의 같은 오류는 Fatal이다(TextFatalTests).
        const char* patterns[] = {"{", "}", "{}", "{missing}", "{A-B}", "{A{B}", "{{}"};
        for (const char* source : patterns) {
            auto pattern = Text::Localized({7, 8}, 1, source);
            REQUIRE(pattern);
            Text format = Text::Format(pattern.Value(), Span<const TextArgument>());
            CHECK(format.IsIdentical(pattern.Value(), {.maxDepth = 1, .maxWork = 0}));
            CheckText(format, source);
        }

        // 인자가 원문과 맞지 않아도(빠짐·남음·종류) 같다.
        auto pattern = Text::Localized({7, 9}, 1, "{Count, plural, one {# item} other {# items}}");
        REQUIRE(pattern);
        Text word = Text::FromValue("x");
        Text missing = Text::Format(pattern.Value(), Span<const TextArgument>());
        Text extra = Text::Format(pattern.Value(), {{"Count", 1}, {"Extra", word}});
        Text kind = Text::Format(pattern.Value(), {{"Count", word}});
        CHECK(missing.IsIdentical(pattern.Value(), {.maxDepth = 1, .maxWork = 0}));
        CHECK(extra.IsIdentical(pattern.Value(), {.maxDepth = 1, .maxWork = 0}));
        CHECK(kind.IsIdentical(pattern.Value(), {.maxDepth = 1, .maxWork = 0}));

        // 인용: '{' 는 {, '' 는 ', 인용 안의 '' 도 ' 다. 홀로 선 ' 는 글자다.
        Text quoted = Text::Format(Text::FromValue("'{''}'|Don't"), Span<const TextArgument>());
        CheckText(quoted, "{'}|Don't");
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextFormatParsesSelectedTranslationAndCountsRepeatedLocalizedVisits) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        auto pattern = Text::Localized(GreetingId, 1, "source {Person}");
        auto person = Text::Localized({50, 60}, 1, "Rocks");
        REQUIRE(pattern && person);
        Text text = FormatOne(pattern.Value(), "Person", person.Value());
        REQUIRE(text.IsValid());
        const CatalogEntry entries[] = {{GreetingId, 1, "{Person} / {Person}"}};
        auto catalog = CatalogSnapshot::Create("ko", 2, {entries, 1});
        REQUIRE(catalog);
        auto result = ResolveText(text, test::localization::ContextOf(catalog.Value()));
        REQUIRE(result);
        CHECK(result.Value().value.View() == StringView("Rocks / Rocks"));
        CHECK(result.Value().diagnostics.missingTranslations == 2);
        CHECK(result.Value().diagnostics.staleTranslations == 0);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextResolveOutputDepthAndWorkLimitsFailWithoutMutatingInputs) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        Text literal = Text::FromValue(Emoji);
        TextResolveLimits limits;
        limits.maxOutputBytes = 4;
        limits.maxDepth = 1;
        auto exact = ResolveText(literal, TextContextSnapshot::Source(), limits);
        REQUIRE(exact);
        CHECK(exact.Value().value.View() == StringView(Emoji));
        limits.maxOutputBytes = 3;
        auto overOutput = ResolveText(literal, TextContextSnapshot::Source(), limits);
        CHECK(!overOutput && overOutput.Error() == ErrorCode::CapacityExceeded);
        limits = {};
        limits.maxWork = 0;
        auto overWork = ResolveText(literal, TextContextSnapshot::Source(), limits);
        CHECK(!overWork && overWork.Error() == ErrorCode::CapacityExceeded);
        limits = {};
        limits.maxDepth = 65;
        auto invalidDepth = ResolveText(literal, TextContextSnapshot::Source(), limits);
        CHECK(!invalidDepth && invalidDepth.Error() == ErrorCode::InvalidArgument);
        Text pattern = Text::FromValue("{V}");
        Text formatted = FormatOne(pattern, "V", literal);
        REQUIRE(formatted.IsValid());
        limits = {};
        limits.maxDepth = 1;
        auto tooShallow = ResolveText(formatted, TextContextSnapshot::Source(), limits);
        CHECK(!tooShallow && tooShallow.Error() == ErrorCode::CapacityExceeded);
        limits.maxDepth = 2;
        auto enough = ResolveText(formatted, TextContextSnapshot::Source(), limits);
        REQUIRE(enough);
        CHECK(enough.Value().value.View() == StringView(Emoji));
        CheckText(literal, Emoji);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextCreationLimitsAndSharedDeepHistoryReleaseNeedNoAllocation) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    {
        ScopedTextAllocatorOverride scope(failing);
        TextCreateLimits limits;
        limits.maxSourceBytes = 3;
        auto tooLong = Text::Localized(GreetingId, 1, "four", limits);
        CHECK(!tooLong && tooLong.Error() == ErrorCode::CapacityExceeded);
        limits = {};
        limits.maxSourceBytes = MaxTextSourceBytes + 1;
        auto badLimits = Text::Localized(GreetingId, 1, "x", limits);
        CHECK(!badLimits && badLimits.Error() == ErrorCode::InvalidArgument);
        Text pattern = Text::FromValue("{V}");
        Text chain = Text::FromValue("leaf");
        for (usize depth = 0; depth < 2048; ++depth) {
            Text next = FormatOne(pattern, "V", chain);
            REQUIRE(next.IsValid());
            chain = Move(next);
        }
        Text clone = chain.Clone();
        auto bounded = ResolveText(chain, TextContextSnapshot::Source());
        CHECK(!bounded && bounded.Error() == ErrorCode::CapacityExceeded);
        failing.FailOnAttempt(1);
        chain.Reset();
        clone.Reset();
        pattern.Reset();
        CHECK(failing.Attempts() == 0);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextResolveMaximumDepthBoundaryHasExactGolden) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        Text pattern = Text::FromValue("{V}");
        Text chain = Text::FromValue("x");
        for (usize count = 0; count < 63; ++count) {
            Text next = FormatOne(pattern, "V", chain);
            REQUIRE(next.IsValid());
            chain = Move(next);
        }
        CheckText(chain, "x");
        Text tooDeep = FormatOne(pattern, "V", chain);
        REQUIRE(tooDeep.IsValid());
        auto rejected = ResolveText(tooDeep, TextContextSnapshot::Source());
        CHECK(!rejected && rejected.Error() == ErrorCode::CapacityExceeded);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextDefaultAllocatorNeedsNoAllocatorArgument) {
    // 시험 override 없이 기본 문구 allocator를 쓴다(프로세스 수명). 다른 스레드에서 푸는 경우는
    // TextConcurrencyTests가 본다.
    Text name = Text::FromValue("Rocks");
    Text pattern = Text::FromValue("Hello {Name}, {Count}");
    Text text = Text::Format(pattern, {{"Name", name}, {"Count", 3}});
    REQUIRE(text.IsValid());
    CheckText(text, "Hello Rocks, 3");
    Text other = text.Clone();
    text.Reset();
    CheckText(other, "Hello Rocks, 3");
}

// SourcePattern 시험의 번역 문구 id와 원문 revision이다.
constexpr TextId PatternTextId{0x5450415454455231ULL, 1};
constexpr uint64 PatternTextRevision = 1;

TEST(TextSourcePatternIsTheUnresolvedOuterSource) {
    CHECK(Text().SourcePattern().IsEmpty());
    CHECK(Text::FromValue("{Name}").SourcePattern() == StringView("{Name}"));
    auto localized = Text::Localized(PatternTextId, PatternTextRevision, "{Count} items");
    REQUIRE(localized);
    CHECK(localized.Value().SourcePattern() == StringView("{Count} items"));

    // Format은 그 pattern의 원문이다(인자를 넣지 않는다).
    const Text formatted =
        Text::Format(Text::FromValue("<{Name}>"), {{"Name", Text::FromValue("Rocks")}});
    CHECK(formatted.SourcePattern() == StringView("<{Name}>"));
    CHECK(Text::Integer(42).SourcePattern().IsEmpty());
}

TEST(TextIsEmptyOnlyForTextsWithoutVisibleSource) {
    CHECK(Text().IsEmpty());
    CHECK(Text::FromValue("").IsEmpty());
    CHECK(!Text::FromValue("x").IsEmpty());
    CHECK(!Text(Invariant("X")).IsEmpty());
    CHECK(!Text(Loc("Tests.IsEmpty", "Copy")).IsEmpty());
    // 번역 대상은 원문이 비어도 번역이 있을 수 있다.
    auto localized = Text::Localized(PatternTextId, PatternTextRevision, "");
    REQUIRE(localized);
    CHECK(!localized.Value().IsEmpty());
    // Format·숫자 이력은 푼 결과를 모른다.
    CHECK(!Text::Format(Text::FromValue("{Name}"), {{"Name", Text::FromValue("")}}).IsEmpty());
    CHECK(!Text::Integer(0).IsEmpty());
}

} // namespace text_tests_file
