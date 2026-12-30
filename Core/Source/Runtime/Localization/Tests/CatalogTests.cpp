#include <Base/TypeTraits.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Text.h>
#include <Localization/TextAllocatorOverride.h>
#include "TextContextTestSupport.h"

using namespace rocks;
namespace catalog_tests_file {

TEST(CatalogOwnsInputsAndRetainedSnapshotOutlivesStoreAndPublishSources) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        CatalogSnapshot oldReader;
        CatalogSnapshot newReader;
        auto text = Text::Localized({1, 2}, 7, "fallback");
        REQUIRE(text);
        {
            CatalogStore store;
            auto empty = store.Acquire();
            CHECK(!empty && empty.Error() == ErrorCode::NotFound);
            {
                char culture[] = "en-US";
                char translation[] = "Hello";
                const CatalogEntry entries[] = {{{1, 2}, 7, translation}};
                auto original = CatalogSnapshot::Create(culture, 11, {entries, 1});
                REQUIRE(original);
                REQUIRE(store.Publish(original.Value()));
                culture[0] = 'x';
                translation[0] = 'x';
                auto read = store.Acquire();
                REQUIRE(read);
                oldReader = Move(read.Value());
            }
            const CatalogEntry nextEntries[] = {{{1, 2}, 7, "Bonjour"}};
            auto next = CatalogSnapshot::Create("fr-FR", 12, {nextEntries, 1});
            REQUIRE(next);
            REQUIRE(store.Publish(next.Value()));
            auto read = store.Acquire();
            REQUIRE(read);
            newReader = Move(read.Value());
            CatalogSnapshot invalid;
            auto refused = store.Publish(invalid);
            CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
            auto unchanged = store.Acquire();
            REQUIRE(unchanged);
            CHECK(unchanged.Value().Revision() == 12);
            store.Close();
            store.Close();
            auto closed = store.Acquire();
            CHECK(!closed && closed.Error() == ErrorCode::ShuttingDown);
            auto rejected = store.Publish(next.Value());
            CHECK(!rejected && rejected.Error() == ErrorCode::ShuttingDown);
        }
        CHECK(oldReader.Culture() == StringView("en-US"));
        CHECK(oldReader.Revision() == 11);
        CHECK(oldReader.EntryCount() == 1);
        CHECK(newReader.Culture() == StringView("fr-FR"));
        auto oldOutput = ResolveText(text.Value(), test::localization::ContextOf(oldReader));
        auto newOutput = ResolveText(text.Value(), test::localization::ContextOf(newReader));
        REQUIRE(oldOutput && newOutput);
        oldReader.Reset();
        newReader.Reset();
        CHECK(oldOutput.Value().value.View() == StringView("Hello"));
        CHECK(newOutput.Value().value.View() == StringView("Bonjour"));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(CatalogCloneMoveAndIdentityKeepExactOpaqueCulture) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        static_assert(!IsConstructibleV<CatalogSnapshot, const CatalogSnapshot&>);
        CatalogSnapshot invalid;
        CHECK(!invalid.IsValid());
        CHECK(invalid.Culture().IsEmpty());
        CHECK(invalid.Revision() == 0);
        CHECK(invalid.EntryCount() == 0);
        auto original = CatalogSnapshot::Create("eN-private", 9, {});
        REQUIRE(original);
        auto clone = original.Value().Clone();
        REQUIRE(clone);
        const StringView borrowed = original.Value().Culture();
        CatalogSnapshot moved(Move(original.Value()));
        CHECK(!original.Value().IsValid());
        moved.Reset();
        CHECK(borrowed == StringView("eN-private"));
        CHECK(clone.Value().Culture() == StringView("eN-private"));
        CHECK(clone.Value().Revision() == 9);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(CatalogRejectsInvalidIdentityUtf8DuplicatesAndConfiguredLimits) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        const CatalogEntry valid[] = {{{1, 1}, 1, "abc"}};
        CHECK(!CatalogSnapshot::Create("", 1, {valid, 1}));
        CHECK(!CatalogSnapshot::Create(StringView("\xC0", 1), 1, {valid, 1}));
        CHECK(!CatalogSnapshot::Create("en", 0, {valid, 1}));
        const CatalogEntry zeroId[] = {{{0, 0}, 1, "abc"}};
        CHECK(!CatalogSnapshot::Create("en", 1, {zeroId, 1}));
        const CatalogEntry zeroRevision[] = {{{1, 1}, 0, "abc"}};
        CHECK(!CatalogSnapshot::Create("en", 1, {zeroRevision, 1}));
        const CatalogEntry duplicate[] = {{{1, 1}, 1, "first"}, {{1, 1}, 2, "second"}};
        auto repeated = CatalogSnapshot::Create("en", 1, {duplicate, 2});
        CHECK(!repeated);
        const CatalogEntry invalidUtf8[] = {{{1, 1}, 1, StringView("\xED\xA0\x80", 3)}};
        CHECK(!CatalogSnapshot::Create("en", 1, {invalidUtf8, 1}));
        CatalogLimits limits;
        limits.maxEntries = 0;
        auto tooMany = CatalogSnapshot::Create("en", 1, {valid, 1}, limits);
        CHECK(!tooMany && tooMany.Error() == ErrorCode::CapacityExceeded);
        limits = {};
        limits.maxTotalBytes = 5;
        auto exact = CatalogSnapshot::Create("en", 1, {valid, 1}, limits);
        REQUIRE(exact);
        limits.maxTotalBytes = 4;
        auto tooLong = CatalogSnapshot::Create("en", 1, {valid, 1}, limits);
        CHECK(!tooLong && tooLong.Error() == ErrorCode::CapacityExceeded);

        // 하드 상한보다 큰 한도는 요청 자체가 잘못이다.
        CHECK(CatalogLimits{}.maxEntries == MaxCatalogEntries);
        CHECK(CatalogLimits{}.maxTotalBytes == MaxCatalogBytes);
        limits = {};
        limits.maxEntries = MaxCatalogEntries + 1;
        auto entriesAbove = CatalogSnapshot::Create("en", 1, {valid, 1}, limits);
        CHECK(!entriesAbove && entriesAbove.Error() == ErrorCode::InvalidArgument);
        limits = {};
        limits.maxTotalBytes = MaxCatalogBytes + 1;
        auto bytesAbove = CatalogSnapshot::Create("en", 1, {valid, 1}, limits);
        CHECK(!bytesAbove && bytesAbove.Error() == ErrorCode::InvalidArgument);

        // 중복은 입력 순서와 무관하게 정렬 뒤 이웃 비교로 찾는다.
        const CatalogEntry apart[] = {
            {{5, 1}, 1, "a"}, {{1, 9}, 1, "b"}, {{3, 3}, 1, "c"}, {{5, 1}, 2, "d"}};
        auto farApart = CatalogSnapshot::Create("en", 1, Span<const CatalogEntry>(apart));
        CHECK(!farApart && farApart.Error() == ErrorCode::AlreadyExists);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 입력 순서와 관계없이 TextId 순으로 보관하고 high가 같으면 low로 가른다.
TEST(CatalogFindsEveryEntryOfUnsortedInput) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        const CatalogEntry entries[] = {{{2, 1}, 1, "two-one"},
                                        {{1, 2}, 1, "one-two"},
                                        {{1, 1}, 3, "one-one"},
                                        {{NumericLimits<uint64>::Max(), 0}, 1, "max"},
                                        {{0, 1}, 1, "zero-one"}};
        auto catalog = CatalogSnapshot::Create("en", 1, Span<const CatalogEntry>(entries));
        REQUIRE(catalog);
        CHECK(catalog.Value().EntryCount() == 5);
        const TextContextSnapshot context = test::localization::ContextOf(catalog.Value());
        for (const CatalogEntry& entry : entries) {
            auto text = Text::Localized(entry.id, entry.sourceRevision, "source");
            REQUIRE(text);
            auto shown = ResolveText(text.Value(), context);
            REQUIRE(shown);
            CHECK(shown.Value().value.View() == entry.translation);
            CHECK(shown.Value().diagnostics.missingTranslations == 0);
        }

        auto absent = Text::Localized({1, 3}, 1, "absent");
        auto stale = Text::Localized({1, 1}, 2, "stale");
        REQUIRE(absent && stale);
        auto missing = ResolveText(absent.Value(), context);
        auto old = ResolveText(stale.Value(), context);
        REQUIRE(missing && old);
        CHECK(missing.Value().value.View() == StringView("absent"));
        CHECK(missing.Value().diagnostics.missingTranslations == 1);
        CHECK(old.Value().value.View() == StringView("stale"));
        CHECK(old.Value().diagnostics.staleTranslations == 1);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 항목 MaxCatalogEntries개 catalog에서도 조회는 이진 탐색 한 번(작업량 1)이다(7.6절).
TEST(CatalogLooksUpMaximumEntriesWithOneWorkUnit) {
    constexpr uint64 Scramble = 0x9E3779B97F4A7C15ull;
    constexpr usize Target = 777;
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        // high는 색인에 홀수를 곱한 값이라 모두 다르고 입력 순서가 TextId 순이 아니다.
        Array<CatalogEntry> entries(allocator);
        REQUIRE(entries.TryReserve(MaxCatalogEntries + 1));
        for (usize index = 1; index <= MaxCatalogEntries + 1; ++index) {
            const StringView translation = index == Target ? StringView("y") : StringView("x");
            REQUIRE(entries.TryPushBack({{index * Scramble, index}, 1, translation}));
        }

        auto tooMany = CatalogSnapshot::Create(
            "en", 1, Span<const CatalogEntry>(entries.Data(), MaxCatalogEntries + 1));
        CHECK(!tooMany && tooMany.Error() == ErrorCode::CapacityExceeded);
        auto catalog = CatalogSnapshot::Create(
            "en", 1, Span<const CatalogEntry>(entries.Data(), MaxCatalogEntries));
        REQUIRE(catalog);
        CHECK(catalog.Value().EntryCount() == MaxCatalogEntries);

        // 노드 1 + 이진 탐색 1 + 서식 byte 읽기 2 + 출력 1 = 5다.
        auto text = Text::Localized({Target * Scramble, Target}, 1, "s");
        REQUIRE(text);
        const TextContextSnapshot context = test::localization::ContextOf(catalog.Value());
        TextResolveLimits limits;
        limits.maxWork = 4;
        auto tight = ResolveText(text.Value(), context, limits);
        CHECK(!tight && tight.Error() == ErrorCode::CapacityExceeded);
        limits.maxWork = 5;
        auto exact = ResolveText(text.Value(), context, limits);
        REQUIRE(exact);
        CHECK(exact.Value().value.View() == StringView("y"));

        // 정렬 순서의 처음과 끝 항목(탐색 경계)도 찾는다.
        TextId smallest = entries[0].id;
        TextId largest = entries[0].id;
        for (usize index = 1; index < MaxCatalogEntries; ++index) {
            if (GuidLess(entries[index].id, smallest)) {
                smallest = entries[index].id;
            }

            if (GuidLess(largest, entries[index].id)) {
                largest = entries[index].id;
            }
        }

        auto first = Text::Localized(smallest, 1, "s");
        auto last = Text::Localized(largest, 1, "s");
        REQUIRE(first && last);
        auto firstShown = ResolveText(first.Value(), context, limits);
        auto lastShown = ResolveText(last.Value(), context, limits);
        REQUIRE(firstShown && lastShown);
        CHECK(firstShown.Value().value.View() == StringView("x"));
        CHECK(lastShown.Value().value.View() == StringView("x"));

        // 멀리 떨어진 중복(처음과 끝)도 찾는다.
        entries[MaxCatalogEntries - 1].id = entries[0].id;
        auto duplicate = CatalogSnapshot::Create(
            "en", 1, Span<const CatalogEntry>(entries.Data(), MaxCatalogEntries));
        CHECK(!duplicate && duplicate.Error() == ErrorCode::AlreadyExists);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(CatalogCreateAllocationFailuresLeaveNothing) {
    SystemAllocator backing;
    test::NFailAllocator failing(backing);
    {
        ScopedTextAllocatorOverride scope(failing);
        const CatalogEntry entries[] = {{{3, 1}, 1, "three"}, {{1, 1}, 1, "one"}};
        failing.DisableFailure();
        {
            auto made = CatalogSnapshot::Create("en", 1, Span<const CatalogEntry>(entries));
            REQUIRE(made);
        }

        const uint64 attempts = failing.Attempts();
        REQUIRE(attempts > 0);
        for (uint64 nth = 1; nth <= attempts; ++nth) {
            failing.FailOnAttempt(nth);
            auto made = CatalogSnapshot::Create("en", 1, Span<const CatalogEntry>(entries));
            failing.DisableFailure();
            CHECK(!made && made.Error() == ErrorCode::OutOfMemory);
            CHECK(backing.Stats().liveAllocations == 0);
        }
    }

    CHECK(backing.Stats().liveAllocations == 0);
}

TEST(CatalogPreservesEmptyAndEmbeddedNullTranslations) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        const char embedded[] = {'a', '\0', 'b'};
        const CatalogEntry entries[] = {{{1, 1}, 1, ""}, {{1, 2}, 1, StringView(embedded, 3)}};
        auto catalog = CatalogSnapshot::Create("en", 1, {entries, 2});
        auto emptyText = Text::Localized({1, 1}, 1, "must not fall back");
        auto nullText = Text::Localized({1, 2}, 1, "fallback");
        REQUIRE(catalog && emptyText && nullText);
        auto empty = ResolveText(emptyText.Value(), test::localization::ContextOf(catalog.Value()));
        auto bytes = ResolveText(nullText.Value(), test::localization::ContextOf(catalog.Value()));
        REQUIRE(empty && bytes);
        CHECK(empty.Value().value.IsEmpty());
        CHECK(empty.Value().diagnostics.missingTranslations == 0);
        CHECK(bytes.Value().value.View() == StringView(embedded, 3));

        // 정렬상 마지막 항목의 빈 번역(오프셋 = 묶음 끝)과 번역이 모두 빈 catalog다.
        const CatalogEntry lastEmpty[] = {{{2, 1}, 1, ""}, {{1, 1}, 1, "first"}};
        const CatalogEntry allEmpty[] = {{{1, 1}, 1, ""}, {{2, 1}, 1, ""}};
        auto lastEmptyCatalog =
            CatalogSnapshot::Create("en", 1, Span<const CatalogEntry>(lastEmpty));
        auto allEmptyCatalog = CatalogSnapshot::Create("en", 1, Span<const CatalogEntry>(allEmpty));
        auto lastText = Text::Localized({2, 1}, 1, "must not fall back");
        REQUIRE(lastEmptyCatalog && allEmptyCatalog && lastText);
        auto lastShown =
            ResolveText(lastText.Value(), test::localization::ContextOf(lastEmptyCatalog.Value()));
        auto allShown =
            ResolveText(lastText.Value(), test::localization::ContextOf(allEmptyCatalog.Value()));
        REQUIRE(lastShown && allShown);
        CHECK(lastShown.Value().value.IsEmpty());
        CHECK(lastShown.Value().diagnostics.missingTranslations == 0);
        CHECK(allShown.Value().value.IsEmpty());
        CHECK(allShown.Value().diagnostics.missingTranslations == 0);
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}
} // namespace catalog_tests_file
