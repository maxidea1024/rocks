#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/Markdown/MarkdownView.h>

#include "RichTextTestSupport.h"

// MarkdownView 시험이다(Docs/Design/UiToolkit 28.3–28.6·28.9절 UW4m2): 블록
// 간격·들여쓰기(인용·목록), 표 열 폭(최대·최소), 코드 바탕·구분선 그리기, 목록 표지 자리,
// MeasureForWidth·배치 폭 원하는 크기,
// "#조각" 링크 스크롤·콜백 우선, 선택 켜도 문단이 Tab 정지가 아님, 실패 때 앞 화면 유지.
//
// 셰이퍼는 RichText 시험 셰이퍼다(글자 한 byte = 폭 크기/2, 줄 높이 크기 × 1.25).

namespace rocks::ui {

namespace {

constexpr float MarkdownTestFontSize = 10.0f;

struct MarkdownTestBench {
    SystemAllocator allocator;
    SharedPtr<RichTestShaper> shaper;
    SharedPtr<MarkdownView> view;

    bool Make() noexcept {
        auto madeShaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        if (!madeShaper) {
            return false;
        }

        shaper = madeShaper.Value();
        auto made = SharedPtr<MarkdownView>::TryMake(allocator, allocator, shaper);
        if (!made || !made.Value()->Initialize({.font = {.size = MarkdownTestFontSize}})) {
            return false;
        }

        view = made.Value();
        return true;
    }

    bool Set(StringView markdown) noexcept {
        auto text = Text::Invariant(allocator, markdown);
        return text && view->SetMarkdown(text.Value());
    }

    bool Layout(float width) noexcept {
        return view->Prepass(1) && view->Arrange(Geometry::Root({width, 2000}, {}));
    }

    usize Find(MarkdownBlockKind kind, usize nth = 0) const noexcept {
        for (usize i = 0; i < view->BlockCount(); ++i) {
            if (view->BlockKind(i) == kind && nth-- == 0) {
                return i;
            }
        }

        return MaxSize;
    }

    Box2<float> Bounds(usize index) const noexcept {
        const Optional<Box2<float>> bounds = view->BlockBounds(index);
        return bounds ? *bounds : Box2<float>{};
    }
};

} // namespace

// 블록은 위에서 아래로 쌓이고(블록 간격·제목 위 간격), 코드 바탕·구분선은 줄 끝까지다.
TEST(UiFramework_MarkdownViewStacksBlocks) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("para\n\n## Head\n\n```\ncode\n```\n\n---\n"));
    REQUIRE(bench.Layout(200));
    const MarkdownStyle& style = DefaultMarkdownStyle();
    const usize para = bench.Find(MarkdownBlockKind::Paragraph);
    const usize head = bench.Find(MarkdownBlockKind::Heading);
    const usize code = bench.Find(MarkdownBlockKind::CodeBlock);
    const usize rule = bench.Find(MarkdownBlockKind::ThematicBreak);
    REQUIRE(para != MaxSize && head != MaxSize && code != MaxSize && rule != MaxSize);
    CHECK(bench.Bounds(para).min.y == 0);
    CHECK(bench.Bounds(head).min.y == bench.Bounds(para).max.y + style.headingSpacing);
    CHECK(bench.Bounds(code).min.y == bench.Bounds(head).max.y + style.blockSpacing);
    CHECK(bench.Bounds(code).max.x == 200 && bench.Bounds(rule).max.x == 200);
    CHECK(bench.Bounds(rule).max.y - bench.Bounds(rule).min.y == style.ruleThickness);
    // 코드 글은 안쪽 여백만큼 들어간다.
    const Vec2 codeText = bench.view->BlockElement(code)->GetGeometry().layout.Apply({});
    CHECK(codeText.x == style.codePadding);
    CHECK(codeText.y == bench.Bounds(code).min.y + style.codePadding);
    // H2는 아래 선 자리만큼 높다.
    CHECK(bench.Bounds(head).max.y - bench.Bounds(head).min.y >
          bench.view->BlockElement(head)->GetDesiredSize().y);
}

// 인용은 들여쓰기, 목록 항목 글은 표지 열만큼 들어가고 중첩은 쌓인다. 표지는 첫 줄에 놓인다.
TEST(UiFramework_MarkdownViewIndentsQuotesAndLists) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("> quoted\n\n- a\n  - b\n\n1. one\n- [x] task\n"));
    REQUIRE(bench.Layout(300));
    const MarkdownStyle& style = DefaultMarkdownStyle();
    const usize quoted = bench.Find(MarkdownBlockKind::Paragraph);
    CHECK(bench.Bounds(quoted).min.x == style.quoteIndent);
    const usize a = bench.Find(MarkdownBlockKind::Paragraph, 1);
    const usize b = bench.Find(MarkdownBlockKind::Paragraph, 2);
    const float column = style.listMinMarkerWidth + style.listMarkerGap;
    CHECK(bench.Bounds(a).min.x == column);
    CHECK(bench.Bounds(b).min.x == column * 2);
    const usize item = bench.Find(MarkdownBlockKind::ListItem);
    const Optional<Box2<float>> bullet = bench.view->MarkerBounds(item);
    REQUIRE(bullet);
    CHECK(bullet->min.x == 0 && bullet->max.x - bullet->min.x == style.bulletSize);
    CHECK(bullet->min.y >= bench.Bounds(a).min.y && bullet->max.y <= bench.Bounds(a).max.y);
    const usize ordered = bench.Find(MarkdownBlockKind::ListItem, 2);
    CHECK(bench.view->MarkerBounds(ordered).HasValue());
    const usize task = bench.Find(MarkdownBlockKind::ListItem, 3);
    const Optional<Box2<float>> box = bench.view->MarkerBounds(task);
    REQUIRE(box);
    CHECK(box->max.x - box->min.x == style.taskBoxSize);
}

// 표 열 폭: 넉넉하면 최대(줄바꿈 없음), 좁으면 최소(가장 긴 단어)까지 줄인다.
TEST(UiFramework_MarkdownViewTableColumns) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("| a | long words here |\n|---|--:|\n| 1 | 2 |\n"));
    REQUIRE(bench.Layout(400));
    const MarkdownStyle& style = DefaultMarkdownStyle();
    const float pad = style.cellPadding.x + style.cellPadding.z;
    const usize first = bench.Find(MarkdownBlockKind::TableCell);
    const usize second = bench.Find(MarkdownBlockKind::TableCell, 1);
    CHECK(bench.Bounds(first).max.x - bench.Bounds(first).min.x == 5 + pad);
    CHECK(bench.Bounds(second).max.x - bench.Bounds(second).min.x == 15 * 5 + pad);
    CHECK(bench.Bounds(second).min.x == bench.Bounds(first).max.x);
    REQUIRE(bench.Layout(40));
    // 좁으면 최소 폭(가장 긴 단어 "words" — 셰이퍼는 byte마다 줄바꿈 기회라 한 글자)이다.
    CHECK(bench.Bounds(second).max.x - bench.Bounds(second).min.x < 15 * 5 + pad);
}

// MeasureForWidth는 그 폭의 줄바꿈 높이이고, 배치한 뒤 원하는 크기는 그 배치 폭 기준이다.
TEST(UiFramework_MarkdownViewDesiredSizeFollowsArrangedWidth) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("a long paragraph that wraps when the view is narrow"));
    const float wide = bench.view->MeasureForWidth(1000).y;
    const float narrow = bench.view->MeasureForWidth(60).y;
    CHECK(narrow > wide);
    REQUIRE(bench.Layout(60));
    CHECK(bench.view->ComputeDesiredSize(1).y == narrow);
}

// "#조각" 링크는 조상 ScrollView를 그 제목으로 옮기고, 콜백이 처리하면 옮기지 않는다.
TEST(UiFramework_MarkdownViewAnchorLinkScrolls) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("[jump](#far-away)\n\n"
                      "p\n\np\n\np\n\np\n\np\n\np\n\np\n\np\n\n# Far Away\n"));
    auto scroll = SharedPtr<ScrollView>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(scroll && scroll.Value()->TryAddChild(bench.view));
    Application app(bench.allocator);
    app.SetRoot(scroll.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 60}, {}), 1));
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 60}, {}), 1));
    CHECK(scroll.Value()->GetScrollOffset() == 0);
    const SharedPtr<RichText> link = bench.view->BlockElement(0);
    REQUIRE(link && link->LinkCount() == 1);
    REQUIRE(link->ActivateLink(0));
    CHECK(scroll.Value()->GetScrollOffset() > 0);

    REQUIRE(scroll.Value()->SetScrollOffset(0));
    uint32 handled = 0;
    bench.view->SetOnLinkClicked(
        RichText::LinkClickedHandler::CreateLambda([&](const RichTextLink&) noexcept {
            ++handled;
            return true;
        }));
    REQUIRE(link->ActivateLink(0));
    CHECK(handled == 1 && scroll.Value()->GetScrollOffset() == 0);
    CHECK(bench.view->ScrollToHeading("missing").Error() == ErrorCode::NotFound);
}

// 선택을 켜도 문단 RichText는 Tab 정지가 아니다(누르면 초점을 얻는다). 링크 초점 자식은 Tab 정지다.
TEST(UiFramework_MarkdownViewSelectionIsNotATabStop) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    bench.view->SetSelectable(true);
    REQUIRE(bench.Set("one\n\ntwo [link](https://example.com/)\n"));
    const SharedPtr<RichText> first = bench.view->BlockElement(0);
    REQUIRE(first && first->IsSelectable() && first->SupportsKeyboardFocus());
    CHECK(!first->IsTabStop());
    Application app(bench.allocator);
    app.SetRoot(bench.view);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({300, 100}, {}), 1));
    REQUIRE(app.MoveFocus(0, true, false, FocusCause::Navigation).Value());
    CHECK(app.GetFocus(0) == bench.view->BlockElement(1)->LinkTarget(0));
}

// 실패하면(잘못된 UTF-8) 앞 문서·블록을 그대로 둔다. 자식을 직접 더할 수 없다.
TEST(UiFramework_MarkdownViewKeepsPreviousOnFailure) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("# Kept\n\ntext"));
    const usize count = bench.view->BlockCount();
    auto bad = Text::Invariant(bench.allocator, StringView("x\xFF", 2));
    if (bad) {
        CHECK(!bench.view->SetMarkdown(bad.Value()));
    }

    CHECK(bench.view->BlockCount() == count);
    CHECK(bench.view->HeadingSlug(0) == "kept");
    CHECK(bench.view->TryAddChild(SharedPtr<Element>{}).Error() == ErrorCode::Unsupported);
    CHECK(bench.view->DefaultAccessibleText() == "Kept\ntext");
}

} // namespace rocks::ui
