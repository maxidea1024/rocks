#include <TestSupport/Test.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Text.h>
#include <Localization/TextAllocatorOverride.h>
#include "TextContextTestSupport.h"

using namespace rocks;
namespace text_budget_tests_file {

TEST(TextPositiveWorkBudgetCountsNodesSourceOutputAndCatalogCandidate) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        Text invariant = Text::FromValue("x");
        auto localized = Text::Localized({1, 1}, 1, "fallback");
        const CatalogEntry entries[] = {{{1, 1}, 1, "x"}};
        auto catalog = CatalogSnapshot::Create("en", 1, {entries, 1});
        REQUIRE(invariant.IsValid() && localized && catalog);
        TextResolveLimits limits;
        // 공개 계약: node 1 + source byte 1 + output byte 1 = 3.
        limits.maxWork = 2;
        auto shortLiteral = ResolveText(invariant, TextContextSnapshot::Source(), limits);
        CHECK(!shortLiteral && shortLiteral.Error() == ErrorCode::CapacityExceeded);
        limits.maxWork = 3;
        auto exactLiteral = ResolveText(invariant, TextContextSnapshot::Source(), limits);
        REQUIRE(exactLiteral);
        CHECK(exactLiteral.Value().value.View() == StringView("x"));
        // Localized는 서식으로 읽으므로(5.2절) 노드 1 + catalog 후보 1 + 서식 byte 읽기 2(검사와
        // 출력) + 결과 출력 1 = 5다. 0만 특별 취급하는 구현은 실패한다.
        limits.maxWork = 4;
        auto shortLocalized =
            ResolveText(localized.Value(), test::localization::ContextOf(catalog.Value()), limits);
        CHECK(!shortLocalized && shortLocalized.Error() == ErrorCode::CapacityExceeded);
        limits.maxWork = 5;
        auto exactLocalized =
            ResolveText(localized.Value(), test::localization::ContextOf(catalog.Value()), limits);
        REQUIRE(exactLocalized);
        CHECK(exactLocalized.Value().value.View() == StringView("x"));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(TextPositiveWorkBudgetBoundsFormatResolution) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        Text pattern = Text::FromValue("{Last}{Last}{Last}{Last}");
        Text value = Text::FromValue("x");
        Text withSearch = Text::Format(pattern, {{"Last", value}});
        REQUIRE(withSearch.IsValid());
        TextResolveLimits limits;
        // 선형/색인 검색 구현을 고정하지 않는다. 원문조차 검사할 수 없는 양수 예산과
        // 충분한 예산에서의 고정 출력을 대조하여 0 전용 거부만 구현한 회귀를 검출한다.
        limits.maxWork = 8;
        auto shortBudget = ResolveText(withSearch, TextContextSnapshot::Source(), limits);
        CHECK(!shortBudget && shortBudget.Error() == ErrorCode::CapacityExceeded);
        limits.maxWork = 1000;
        auto ampleBudget = ResolveText(withSearch, TextContextSnapshot::Source(), limits);
        REQUIRE(ampleBudget);
        CHECK(ampleBudget.Value().value.View() == StringView("xxxx"));
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}
} // namespace text_budget_tests_file
