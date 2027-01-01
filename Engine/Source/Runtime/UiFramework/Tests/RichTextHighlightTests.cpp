#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/RichText/RichText.h>

#include "RichTextTestSupport.h"

// RichText 강조 구간 시험이다(Docs/Design/UiToolkit 27.8a절): 구간의 바탕, 링크 hover와의 겹침,
// 스타일 바탕의 복원, 원문이 바뀐 뒤, 잘못된 구간, 구간의 상자.
//
// 작업대: 글자 한 byte = 폭 5 px(크기 10), 줄 높이 12.5.

namespace rocks::ui {

namespace {

constexpr Vec2 HighlightTestViewport{200, 40};
const ColorRef HighlightTestFound = ColorRef::FromTheme(ThemeSlot::Highlight);
const ColorRef HighlightTestMark = ColorRef::FromTheme(ThemeSlot::Input);

struct HighlightTestBench {
    SystemAllocator allocator;
    Application app{allocator};
    RichBench rich{allocator};

    bool Build(StringView markup) noexcept {
        if (!rich.Make() || !rich.rich->Styles().Set("Mark", {.highlight = HighlightTestMark}) ||
            !rich.Set(markup)) {
            return false;
        }

        app.SetRoot(rich.rich);
        return Update();
    }

    bool Update() noexcept {
        return static_cast<bool>(
            app.UpdatePaintCache(Geometry::Root(HighlightTestViewport, {}), 1));
    }

    Optional<ColorRef> Back(usize cluster) const noexcept {
        const auto decorations = rich.rich->Label()->Decorations();
        return cluster < decorations.Size() ? decorations[cluster].highlight : Optional<ColorRef>{};
    }
};

} // namespace

// 구간 안의 글자만 칠한다. 스타일의 바탕은 구간에서만 덮이고, 지우면 돌아온다.
TEST(UiFramework_RichTextHighlightCoversTheRangesOnly) {
    HighlightTestBench bench;
    REQUIRE(bench.Build("ab<Mark>cd</>ef"));
    const TextByteRange found[] = {{0, 1}, {2, 3}};
    REQUIRE(bench.rich.rich->SetHighlightRanges(found, HighlightTestFound));
    CHECK(bench.Back(0) == Optional<ColorRef>(HighlightTestFound));
    CHECK(!bench.Back(1));
    CHECK(bench.Back(2) == Optional<ColorRef>(HighlightTestFound));
    CHECK(bench.Back(3) == Optional<ColorRef>(HighlightTestMark));
    CHECK(!bench.Back(4));

    REQUIRE(bench.rich.rich->SetHighlightRanges({}, HighlightTestFound));
    CHECK(!bench.Back(0));
    CHECK(bench.Back(2) == Optional<ColorRef>(HighlightTestMark));
}

// 링크에 마우스를 올리고 떠나도 강조가 남고, 강조를 바꿔도 링크의 밑줄이 남는다.
TEST(UiFramework_RichTextHighlightStaysWithLinkHover) {
    HighlightTestBench bench;
    REQUIRE(bench.Build("ab<a href=\"https://example.com\">cd</>ef"));
    const TextByteRange found[] = {{1, 3}};
    REQUIRE(bench.rich.rich->SetHighlightRanges(found, HighlightTestFound));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, Vec2(12, 5)}));
    CHECK(bench.Back(2) == Optional<ColorRef>(HighlightTestFound));
    CHECK(bench.rich.rich->Label()->Decorations()[2].underline == LabelUnderline::Solid);
    REQUIRE(bench.rich.rich->SetHighlightRanges({}, HighlightTestFound));
    CHECK(!bench.Back(2));
    CHECK(bench.rich.rich->Label()->Decorations()[2].underline == LabelUnderline::Solid);

    REQUIRE(bench.rich.rich->SetHighlightRanges(found, HighlightTestFound));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, Vec2(2, 5)}));
    CHECK(bench.Back(1) == Optional<ColorRef>(HighlightTestFound));
    CHECK(bench.rich.rich->Label()->Decorations()[2].underline == LabelUnderline::Dotted);
}

// 글을 바꾸면 강조가 지워진다. 잘못된 구간은 거절하고 앞의 것을 남긴다.
// 순서가 없거나 겹친 구간도 저마다 칠한다. 같은 구간을 다시 주면 아무것도 다시 그리지 않는다.
TEST(UiFramework_RichTextHighlightTakesAnyOrder) {
    HighlightTestBench bench;
    REQUIRE(bench.Build("abcdefghij"));
    const TextByteRange found[] = {{6, 8}, {1, 3}, {2, 4}, {5, 5}};
    REQUIRE(bench.rich.rich->SetHighlightRanges(found, HighlightTestFound));
    REQUIRE(bench.Update());
    for (usize cluster = 0; cluster < 10; ++cluster) {
        const bool isFound = (cluster >= 1 && cluster < 4) || cluster == 6 || cluster == 7;
        CHECK(bench.Back(cluster).HasValue() == isFound);
    }

    const uint64 revision = bench.rich.rich->SubtreePaintRevision();
    REQUIRE(bench.rich.rich->SetHighlightRanges(found, HighlightTestFound));
    CHECK(bench.rich.rich->SubtreePaintRevision() == revision);
}

TEST(UiFramework_RichTextHighlightEndsWithTheText) {
    HighlightTestBench bench;
    REQUIRE(bench.Build("abcd"));
    const TextByteRange found[] = {{0, 2}};
    REQUIRE(bench.rich.rich->SetHighlightRanges(found, HighlightTestFound));
    const TextByteRange outside[] = {{1, 9}};
    const TextByteRange reversed[] = {{3, 1}};
    CHECK(bench.rich.rich->SetHighlightRanges(outside, HighlightTestFound).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bench.rich.rich->SetHighlightRanges(reversed, HighlightTestFound).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bench.Back(0) == Optional<ColorRef>(HighlightTestFound));

    REQUIRE(bench.rich.Set("abxy"));
    REQUIRE(bench.Update());
    CHECK(!bench.Back(0) && !bench.Back(1));
}

// 구간의 상자는 첫 줄 조각이다. 원문 밖이나 빈 구간에는 없다.
TEST(UiFramework_RichTextRangeBounds) {
    HighlightTestBench bench;
    REQUIRE(bench.rich.Make() && bench.rich.Set("abcdef"));
    // 한 줄에 세 글자다.
    REQUIRE(bench.rich.rich->SetLayoutOptions(0, text::TextAlignment::Left, true));
    REQUIRE(bench.rich.rich->Prepass(1));
    CHECK(bench.rich.rich->MeasureForWidth(15.0f).y == 25.0f);
    REQUIRE(bench.rich.rich->Arrange(Geometry::Root({15, 40}, {})));
    const Optional<Box2<float>> second = bench.rich.rich->RangeBounds(4, 6);
    REQUIRE(second.HasValue());
    CHECK(second->min.x == 5.0f && second->max.x == 15.0f);
    CHECK(second->min.y == 12.5f);
    const Optional<Box2<float>> both = bench.rich.rich->RangeBounds(1, 5);
    REQUIRE(both.HasValue());
    CHECK(both->min.x == 5.0f && both->min.y == 0.0f && both->max.y <= 12.5f);
    CHECK(!bench.rich.rich->RangeBounds(20, 30));
    CHECK(!bench.rich.rich->RangeBounds(3, 3));
}

} // namespace rocks::ui
