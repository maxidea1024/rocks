#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/RichText/RichText.h>

#include "RichTextTestSupport.h"

// RichText 글자색 구간과 글자 둘레만 칠하는 바탕의 시험이다(Docs/Design/UiToolkit 27.8b·27.8c절).
// 작업대: 글자 한 byte = 폭 5 px(크기 10), 줄 높이 12.5.

namespace rocks::ui {

namespace {

const ColorRef ColorRangeTestKey = ColorRef::FromTheme(ThemeSlot::Primary);
const ColorRef ColorRangeTestValue = ColorRef::FromTheme(ThemeSlot::Success);
const ColorRef ColorRangeTestMark = ColorRef::FromTheme(ThemeSlot::Input);

struct ColorRangeTestBench {
    SystemAllocator allocator;
    Application app{allocator};
    RichBench rich{allocator};

    bool Build(StringView markup, float width = 200) noexcept {
        if (!rich.Make() ||
            !rich.rich->Styles().Set("Mark",
                                     {.highlight = ColorRangeTestMark, .highlightRadius = 3.0f}) ||
            !rich.Set(markup) || !rich.rich->SetLayoutOptions(0, text::TextAlignment::Left, true)) {
            return false;
        }

        app.SetRoot(rich.rich);
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root({width, 60}, {}), 1));
    }

    const LabelDecoration& At(usize cluster) const noexcept {
        return rich.rich->Label()->Decorations()[cluster];
    }
};

} // namespace

// 구간의 글자만 색이 바뀌고, 강조와 함께 쓸 수 있고, 지우면 처음 색이다.
TEST(UiFramework_RichTextColorRangesCoverTheRangesOnly) {
    ColorRangeTestBench bench;
    REQUIRE(bench.Build("abcdef"));
    const RichTextColorRange colors[] = {{0, 2, ColorRangeTestKey}, {3, 5, ColorRangeTestValue}};
    REQUIRE(bench.rich.rich->SetColorRanges(colors));
    CHECK(bench.At(0).color == Optional<ColorRef>(ColorRangeTestKey));
    CHECK(bench.At(1).color == Optional<ColorRef>(ColorRangeTestKey));
    const Optional<ColorRef> own = bench.At(2).color;
    CHECK(!(own == Optional<ColorRef>(ColorRangeTestKey)));
    CHECK(bench.At(3).color == Optional<ColorRef>(ColorRangeTestValue));
    CHECK(bench.At(5).color == own);

    const TextByteRange found[] = {{1, 4}};
    REQUIRE(bench.rich.rich->SetHighlightRanges(found, ColorRangeTestMark));
    CHECK(bench.At(1).color == Optional<ColorRef>(ColorRangeTestKey));
    CHECK(bench.At(1).highlight.HasValue());

    REQUIRE(bench.rich.rich->SetColorRanges({}));
    CHECK(bench.At(0).color == own);
    CHECK(bench.At(1).highlight.HasValue());
}

// 링크의 색은 덮지 않는다. 글을 바꾸면 지워진다. 어긋난 구간은 거절하고 앞의 색을 남긴다.
TEST(UiFramework_RichTextColorRangesRejectDisorderAndKeepLinks) {
    ColorRangeTestBench bench;
    REQUIRE(bench.Build("ab<a href=\"https://example.com\">cd</>ef"));
    const Optional<ColorRef> link = bench.At(2).color;
    const RichTextColorRange all[] = {{0, 6, ColorRangeTestKey}};
    REQUIRE(bench.rich.rich->SetColorRanges(all));
    CHECK(bench.At(1).color == Optional<ColorRef>(ColorRangeTestKey));
    CHECK(bench.At(2).color == link);
    CHECK(bench.At(4).color == Optional<ColorRef>(ColorRangeTestKey));

    const RichTextColorRange overlapping[] = {{0, 3, ColorRangeTestKey},
                                              {2, 4, ColorRangeTestValue}};
    const RichTextColorRange outside[] = {{0, 7, ColorRangeTestValue}};
    const RichTextColorRange reversed[] = {{3, 2, ColorRangeTestValue}};
    CHECK(bench.rich.rich->SetColorRanges(overlapping).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.rich.rich->SetColorRanges(outside).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.rich.rich->SetColorRanges(reversed).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.At(0).color == Optional<ColorRef>(ColorRangeTestKey));

    REQUIRE(bench.rich.Set("abxyzw"));
    CHECK(!(bench.At(0).color == Optional<ColorRef>(ColorRangeTestKey)));
}

// 글자가 그대로인 채 다시 만들면(글꼴이 늦게 왔다) 색과 강조가 남는다.
TEST(UiFramework_RichTextRangesSurviveARebuildOfTheSameText) {
    ColorRangeTestBench bench;
    REQUIRE(bench.Build("abcdef"));
    const RichTextColorRange colors[] = {{0, 2, ColorRangeTestKey}};
    const TextByteRange found[] = {{1, 4}};
    REQUIRE(bench.rich.rich->SetColorRanges(colors));
    REQUIRE(bench.rich.rich->SetHighlightRanges(found, ColorRangeTestMark));
    REQUIRE(bench.rich.rich->Refresh());
    CHECK(bench.At(1).color == Optional<ColorRef>(ColorRangeTestKey));
    CHECK(bench.At(3).highlight == Optional<ColorRef>(ColorRangeTestMark));
    CHECK(!bench.At(4).highlight.HasValue());
}

// 반경이 있는 바탕은 글자 높이만 덮고 양 끝을 3 내민다. 옆 글자와는 4를 비워 닿지 않는다. 두 줄로
// 나뉘면 줄마다 하나이고 서로 닿지 않는다. 찾은 글 강조는 그 위에서 줄 높이를 채운다.
TEST(UiFramework_RichTextRoundHighlightHugsTheText) {
    ColorRangeTestBench bench;
    REQUIRE(bench.Build("ab<Mark>cdefgh</>", 25));
    REQUIRE(bench.rich.rich->Label()->SetParagraphStyle(
        {.lineHeightScale = 2, .centersLines = true}, {}, {}));
    REQUIRE(bench.app.UpdatePaintCache(Geometry::Root({25, 60}, {}), 1));
    PaintList paint(bench.allocator);
    REQUIRE(bench.rich.rich->Label()->OnPaint(paint, 0));
    Array<PaintBox> rounded(bench.allocator);
    for (const PaintBox& box : paint.Boxes()) {
        if (box.roundedBox) {
            REQUIRE(rounded.TryPushBack(box));
        }
    }

    REQUIRE(rounded.Size() == 2);
    const float top = rounded[0].geometry.layout.Apply({}).y;
    CHECK(rounded[0].geometry.layout.Apply({}).x == 11.0f);
    CHECK(rounded[0].geometry.size.x == 16.0f);
    CHECK(rounded[1].geometry.layout.Apply({}).x == -3.0f);
    CHECK(rounded[1].geometry.size.x == 26.0f);
    CHECK(rounded[0].geometry.size.y == 12.5f);
    CHECK(top == 6.25f);
    CHECK(rounded[1].geometry.layout.Apply({}).y == top + 25.0f);

    const TextByteRange found[] = {{2, 3}};
    REQUIRE(bench.rich.rich->SetHighlightRanges(found, ColorRangeTestKey));
    CHECK(bench.At(2).highlightRadius == 0.0f);
    CHECK(bench.At(3).highlightRadius == 3.0f);
}

// 이어진 같은 바탕 안에서는 글꼴이 바뀌어도 벌어지지 않는다. 바탕이 없는 글은 그대로다.
TEST(UiFramework_RichTextRoundHighlightKeepsItsDistance) {
    ColorRangeTestBench bench;
    REQUIRE(bench.rich.Make());
    REQUIRE(bench.rich.rich->Styles().Set(
        "Mark", {.highlight = ColorRangeTestMark, .highlightRadius = 3.0f}));
    REQUIRE(bench.rich.rich->Styles().Set("Heavy", {.typeface = Typeface::Bold}));
    REQUIRE(bench.rich.Set("ab<Mark>c<Heavy>d</>e</>,f"));
    const auto clusters = bench.rich.rich->Label()->ShapedClusters();
    REQUIRE(clusters.Size() == 7);
    const float letter = clusters[0].advance;
    CHECK(clusters[1].advance == letter && clusters[5].advance == letter);
    CHECK(clusters[2].spaceLeft == 4.0f && clusters[2].advance == letter + 4.0f);
    CHECK(clusters[3].advance == letter);
    CHECK(clusters[4].spaceRight == 4.0f && clusters[4].advance == letter + 4.0f);

    REQUIRE(bench.rich.Set("ab<Heavy>cd</>ef"));
    for (const text::TextCluster& cluster : bench.rich.rich->Label()->ShapedClusters()) {
        CHECK(cluster.spaceLeft == 0.0f && cluster.spaceRight == 0.0f);
    }
}

} // namespace rocks::ui
