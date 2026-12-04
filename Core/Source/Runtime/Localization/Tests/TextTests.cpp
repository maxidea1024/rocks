#include <TestSupport/Test.h>
#include <TestSupport/NFailAllocator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Text.h>
#include <Localization/TextAllocatorOverride.h>

using namespace rocks;
namespace text_tests_file {

namespace {
constexpr TextId GreetingId{10, 20};
constexpr char Korean[] = "\xED\x95\x9C\xEA\xB8\x80";
constexpr char Emoji[] = "\xF0\x9F\x8E\xAE";

void CheckText(const Text& text, StringView expected, const CatalogSnapshot& catalog = {}) {
    auto resolved = ResolveText(text, catalog);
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
        auto output = ResolveText(text, {});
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

TEST(TextFormatNumberArgumentsKeepLocaleIndependentDigits) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        Text pattern = Text::FromValue("{Signed} {Unsigned} {Real} {Small}");
        const uint64 big = 18446744073709551615ULL;
        const int8 small = -8;
        Text text = Text::Format(
            pattern, {{"Signed", -42}, {"Unsigned", big}, {"Real", 2.5}, {"Small", small}});
        REQUIRE(text.IsValid());
        CheckText(text, "-42 18446744073709551615 2.5 -8");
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
        auto missing = ResolveText(text.Value(), {});
        REQUIRE(missing);
        CHECK(missing.Value().value.View() == StringView("source fallback"));
        CHECK(missing.Value().diagnostics.missingTranslations == 1);
        CHECK(missing.Value().diagnostics.staleTranslations == 0);
        const CatalogEntry staleEntry[] = {{GreetingId, 1, "old translation"}};
        auto staleCatalog = CatalogSnapshot::Create("ko", 10, {staleEntry, 1});
        REQUIRE(staleCatalog);
        auto stale = ResolveText(text.Value(), staleCatalog.Value());
        REQUIRE(stale);
        CHECK(stale.Value().value.View() == StringView("source fallback"));
        CHECK(stale.Value().diagnostics.missingTranslations == 0);
        CHECK(stale.Value().diagnostics.staleTranslations == 1);
        const CatalogEntry correctEntry[] = {{GreetingId, 2, Korean}};
        auto correctCatalog = CatalogSnapshot::Create("ko", 11, {correctEntry, 1});
        REQUIRE(correctCatalog);
        auto translated = ResolveText(text.Value(), correctCatalog.Value());
        REQUIRE(translated);
        CHECK(translated.Value().value.View() == StringView(Korean));
        CHECK(translated.Value().diagnostics.missingTranslations == 0);
        CHECK(translated.Value().diagnostics.staleTranslations == 0);
        const CatalogEntry unrelatedEntry[] = {{{100, 200}, 2, "unrelated"}};
        auto unrelated = CatalogSnapshot::Create("en", 3, {unrelatedEntry, 1});
        REQUIRE(unrelated);
        auto absent = ResolveText(text.Value(), unrelated.Value());
        REQUIRE(absent);
        CHECK(absent.Value().value.View() == StringView("source fallback"));
        CHECK(absent.Value().diagnostics.missingTranslations == 1);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextFormatUnicodeEscapesRepeatedNamesAndOpaqueArgumentBraces) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        Text pattern =
            Text::FromValue("\xED\x95\x9C\xEA\xB8\x80 {{ {item} }} \xF0\x9F\x8E\xAE {item}");
        Text argument = Text::FromValue("{unbound} \xF0\x9F\x8E\xAE");
        Text unused = Text::FromValue("unused");
        Text text = Text::Format(pattern, {{"item", argument}, {"unused", unused}});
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
            REQUIRE(source.TryAssign("hello {player}"));
            REQUIRE(argumentName.TryAssign("player"));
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

TEST(TextFormatDefersSyntaxAndMissingBindingErrorsUntilResolve) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        const char* patterns[] = {"{", "}", "{}", "{missing}", "{a-b}", "{a{b}", "{{}"};
        for (const char* source : patterns) {
            Text pattern = Text::FromValue(source);
            Text format = Text::Format(pattern, {});
            REQUIRE(format.IsValid());
            auto result = ResolveText(format, {});
            CHECK(!result && result.Error() == ErrorCode::InvalidArgument);
        }
        Text pattern = Text::FromValue("{{}}|");
        Text format = Text::Format(pattern, {});
        REQUIRE(format.IsValid());
        CheckText(format, "{}|");
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextFormatParsesSelectedTranslationAndCountsRepeatedLocalizedVisits) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        auto pattern = Text::Localized(GreetingId, 1, "source {person}");
        auto person = Text::Localized({50, 60}, 1, "Rocks");
        REQUIRE(pattern && person);
        Text text = FormatOne(pattern.Value(), "person", person.Value());
        REQUIRE(text.IsValid());
        const CatalogEntry entries[] = {{GreetingId, 1, "{person} / {person}"}};
        auto catalog = CatalogSnapshot::Create("ko", 2, {entries, 1});
        REQUIRE(catalog);
        auto result = ResolveText(text, catalog.Value());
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
        auto exact = ResolveText(literal, {}, limits);
        REQUIRE(exact);
        CHECK(exact.Value().value.View() == StringView(Emoji));
        limits.maxOutputBytes = 3;
        auto overOutput = ResolveText(literal, {}, limits);
        CHECK(!overOutput && overOutput.Error() == ErrorCode::CapacityExceeded);
        limits = {};
        limits.maxWork = 0;
        auto overWork = ResolveText(literal, {}, limits);
        CHECK(!overWork && overWork.Error() == ErrorCode::CapacityExceeded);
        limits = {};
        limits.maxDepth = 65;
        auto invalidDepth = ResolveText(literal, {}, limits);
        CHECK(!invalidDepth && invalidDepth.Error() == ErrorCode::InvalidArgument);
        Text pattern = Text::FromValue("{v}");
        Text formatted = FormatOne(pattern, "v", literal);
        REQUIRE(formatted.IsValid());
        limits = {};
        limits.maxDepth = 1;
        auto tooShallow = ResolveText(formatted, {}, limits);
        CHECK(!tooShallow && tooShallow.Error() == ErrorCode::CapacityExceeded);
        limits.maxDepth = 2;
        auto enough = ResolveText(formatted, {}, limits);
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
        Text pattern = Text::FromValue("{v}");
        Text chain = Text::FromValue("leaf");
        for (usize depth = 0; depth < 2048; ++depth) {
            Text next = FormatOne(pattern, "v", chain);
            REQUIRE(next.IsValid());
            chain = Move(next);
        }
        Text clone = chain.Clone();
        auto bounded = ResolveText(chain, {});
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
        Text pattern = Text::FromValue("{v}");
        Text chain = Text::FromValue("x");
        for (usize count = 0; count < 63; ++count) {
            Text next = FormatOne(pattern, "v", chain);
            REQUIRE(next.IsValid());
            chain = Move(next);
        }
        CheckText(chain, "x");
        Text tooDeep = FormatOne(pattern, "v", chain);
        REQUIRE(tooDeep.IsValid());
        auto rejected = ResolveText(tooDeep, {});
        CHECK(!rejected && rejected.Error() == ErrorCode::CapacityExceeded);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextDefaultAllocatorNeedsNoAllocatorArgument) {
    // 시험 override 없이 기본 문구 allocator를 쓴다(프로세스 수명). 노드는 만든 스레드와 다른
    // 스레드에서 풀려도 같은 allocator로 돌아간다.
    Text name = Text::FromValue("Rocks");
    Text pattern = Text::FromValue("Hello {Name}, {Count}");
    Text text = Text::Format(pattern, {{"Name", name}, {"Count", 3}});
    REQUIRE(text.IsValid());
    CheckText(text, "Hello Rocks, 3");
    Text other = text.Clone();
    text.Reset();
    CheckText(other, "Hello Rocks, 3");
}
} // namespace text_tests_file
