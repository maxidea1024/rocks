#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/LinkService.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/Markdown/MarkdownView.h>

#include "RichTextTestSupport.h"
#include "TextContextTestSupport.h"

// MarkdownView 시험이다(Docs/Design/UiToolkit 28.3–28.6·28.9절 UW4m2): 블록
// 간격·들여쓰기(인용·목록), 표 열 폭(최대·최소), 코드 바탕·구분선 그리기, 목록 표지 자리,
// MeasureForWidth·배치 폭 원하는 크기,
// "#조각" 링크 스크롤·콜백 우선, 선택 켜도 문단이 Tab 정지가 아님, 실패 때 앞 화면 유지, 창의
// 언어로 블록을 다시 만듦(Docs/Design/Localization 9.2b절 LZ2b4b1).
//
// 셰이퍼는 RichText 시험 셰이퍼다(글자 한 byte = 폭 크기/2, 줄 높이 크기 × 1.25).

namespace rocks::ui {

namespace {

constexpr float MarkdownTestFontSize = 10.0f;
// 언어 전환 시험의 문구다.
constexpr TextId MarkdownLanguageId{0x4C5A32344231444DULL, 1};
constexpr uint64 MarkdownLanguageRevision = 1;
constexpr char MarkdownLanguageSource[] = "# Hello\n\nSome text";
constexpr char MarkdownLanguageGerman[] = "# Hallo\n\nEtwas Text";
constexpr Vec2 MarkdownLanguageViewport{400, 300};
// 할당 실패 지점을 옮겨 보는 최대 횟수다(뷰 한 번 다시 만들기의 할당 수보다 넉넉히).
constexpr uint64 MarkdownViewMaxFailAttempts = 4000;

struct MarkdownTestBench {
    SystemAllocator allocator;
    // 뷰 할당은 실패를 주입할 수 있다(기본은 실패 없음).
    test::NFailAllocator failing{allocator};
    SharedPtr<RichTestShaper> shaper;
    SharedPtr<MarkdownView> view;

    bool Make() noexcept {
        auto madeShaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        if (!madeShaper) {
            return false;
        }

        shaper = madeShaper.Value();
        auto made = SharedPtr<MarkdownView>::TryMake(allocator, failing, shaper);
        if (!made || !made.Value()->Initialize({.font = {.size = MarkdownTestFontSize}})) {
            return false;
        }

        view = made.Value();
        return true;
    }

    bool Set(StringView markdown) noexcept {
        Text text = Text::FromValue(markdown);
        return text.IsValid() && view->SetMarkdown(text);
    }

    bool Layout(float width, float scale = 1) noexcept {
        return view->Prepass(scale) &&
               view->Arrange(Geometry::Root({width, 2000}, {scale, 0, 0, scale, 0, 0}));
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

// 연 주소를 기록하는 링크 서비스다.
class MarkdownTestLinks final : public LinkService {
public:
    explicit MarkdownTestLinks(Allocator& allocator) noexcept : last(allocator) {
    }

    Result<void> OpenLink(StringView url) noexcept override {
        ++calls;
        (void)last.TryAssign(url);
        return Result<void>::Success();
    }

    String last;
    uint32 calls = 0;
};

// 표 안 링크의 주소를 한 줄로 적어 두고 요소를 하나 준다. 링크가 둘보다 적으면 주지 않는다.
struct FooterMaker {
    explicit FooterMaker(MarkdownTestBench& bench) noexcept : allocator(bench.allocator) {
        bench.view->SetTableFooter(MarkdownView::TableFooter::CreateRaw(this, &FooterMaker::Make));
    }

    Result<SharedPtr<Element>> Make(Span<const StringView> links) noexcept {
        ++calls;
        seen.Clear();
        for (const StringView link : links) {
            seen.Append(link).Append(" ");
        }

        if (links.Size() < 2) {
            return Result<SharedPtr<Element>>::Success({});
        }

        auto made = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        made.Value()->SetDesiredSize({50, 16});
        return Result<SharedPtr<Element>>::Success(made.Value());
    }

    Allocator& allocator;
    StringBuilder<128> seen{allocator};
    uint32 calls = 0;
};

} // namespace

// 표 아래 요소는 표 바로 아래에 놓이고 뒤 블록을 민다. 표 밖의 링크는 받지 않는다.
TEST(UiFramework_MarkdownTableFooterFollowsTheTable) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    FooterMaker maker(bench);
    REQUIRE(bench.Set("[out](app:0)\n\n| a |\n|---|\n| [x](app:1) |\n| [y](app:2&3) |\n\nend"));
    REQUIRE(bench.Layout(200));
    CHECK(maker.seen.View() == "app:1 app:2&3 ");
    const usize table = bench.Find(MarkdownBlockKind::Table);
    const usize end = bench.Find(MarkdownBlockKind::Paragraph, 1);
    REQUIRE(table != MaxSize && end != MaxSize);
    const SharedPtr<Element> footer = bench.view->TableFooterElement(table);
    REQUIRE(static_cast<bool>(footer));
    const MarkdownStyle& style = DefaultMarkdownStyle();
    const float top = footer->GetGeometry().layout.Apply({}).y;
    CHECK(top == bench.Bounds(table).max.y + style.itemSpacing);
    CHECK(bench.Bounds(end).min.y == top + 16 + style.blockSpacing);
}

// 빽빽한 목록은 앞 문단에 붙지만, 바탕이나 선이 있는 표·코드 뒤에서는 블록 간격만큼 떨어진다.
TEST(UiFramework_MarkdownTightListLeavesFramedBlocks) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("| a |\n|---|\n| b |\n\n- one\n- two\n\ntext\n\n- three\n\n```\nc\n```\n\n"
                      "1. four"));
    REQUIRE(bench.Layout(200));
    const MarkdownStyle& style = DefaultMarkdownStyle();
    const usize table = bench.Find(MarkdownBlockKind::Table);
    const usize one = bench.Find(MarkdownBlockKind::Paragraph);
    const usize two = bench.Find(MarkdownBlockKind::Paragraph, 1);
    const usize text = bench.Find(MarkdownBlockKind::Paragraph, 2);
    const usize three = bench.Find(MarkdownBlockKind::Paragraph, 3);
    const usize code = bench.Find(MarkdownBlockKind::CodeBlock);
    const usize four = bench.Find(MarkdownBlockKind::Paragraph, 4);
    REQUIRE(table != MaxSize && code != MaxSize && four != MaxSize);
    CHECK(bench.Bounds(one).min.y == bench.Bounds(table).max.y + style.blockSpacing);
    CHECK(bench.Bounds(two).min.y == bench.Bounds(one).max.y + style.itemSpacing);
    CHECK(bench.Bounds(three).min.y == bench.Bounds(text).max.y + style.itemSpacing);
    CHECK(bench.Bounds(four).min.y == bench.Bounds(code).max.y + style.blockSpacing);
}

// 답이 흘러오는 동안: 줄이 더 붙은 표만 아래 요소를 다시 만들고 앞의 것은 뗀다. 끝난 표는 그대로다.
TEST(UiFramework_MarkdownTableFooterKeepsUpWithNewRows) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    FooterMaker maker(bench);
    REQUIRE(bench.Set("| a |\n|---|\n| [x](app:1) |"));
    const usize table = bench.Find(MarkdownBlockKind::Table);
    REQUIRE(table != MaxSize);
    CHECK(!bench.view->TableFooterElement(table));
    REQUIRE(bench.Set("| a |\n|---|\n| [x](app:1) |\n| [y](app:2) |"));
    const SharedPtr<Element> two = bench.view->TableFooterElement(table);
    REQUIRE(static_cast<bool>(two));
    REQUIRE(bench.Set("| a |\n|---|\n| [x](app:1) |\n| [y](app:2) |\n| [z](app:3) |"));
    const SharedPtr<Element> three = bench.view->TableFooterElement(table);
    REQUIRE(static_cast<bool>(three));
    CHECK(three.Get() != two.Get());
    CHECK(two->Parent() == nullptr && three->Parent() == bench.view.Get());
    const uint32 calls = maker.calls;
    REQUIRE(bench.Set("| a |\n|---|\n| [x](app:1) |\n| [y](app:2) |\n| [z](app:3) |\n\nend"));
    CHECK(maker.calls == calls);
    CHECK(bench.view->TableFooterElement(table).Get() == three.Get());
}

// 언어가 적힌 코드 블록만 칠한다. 언어만 바뀌어도 다시 칠하고, 앞쪽의 같은 블록은 다시 부르지
// 않는다.
TEST(UiFramework_MarkdownViewColorsCodeBlocks) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    usize calls = 0;
    bool fails = false;
    const ColorRef key = ColorRef::FromTheme(ThemeSlot::Primary);
    bench.view->SetCodeColorizer(MarkdownView::CodeColorizer::CreateLambda(
        [&](StringView language, StringView code, Array<RichTextColorRange>& colors) noexcept {
            ++calls;
            CHECK(code == "a <b>");
            return fails              ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : language == "js" ? colors.TryPushBack({2, 5, key})
                                      : Result<void>::Success();
        }));
    const auto colorAt = [&](usize block, usize cluster) noexcept {
        return bench.view->BlockElement(block)->Label()->Decorations()[cluster].color;
    };
    const Optional<ColorRef> colored(key);
    REQUIRE(bench.view->SetMarkdown(Text::FromValue("```js\na <b>\n```\n\n```\na <b>\n```")));
    CHECK(calls == 1);
    CHECK(!(colorAt(0, 1) == colored));
    CHECK(colorAt(0, 2) == colored);
    CHECK(!(colorAt(1, 2) == colored));

    REQUIRE(bench.view->SetMarkdown(Text::FromValue("```js\na <b>\n```\n\n```json\na <b>\n```")));
    CHECK(calls == 2);
    CHECK(colorAt(0, 2) == colored);

    // 색을 못 만들어도 글은 보인다.
    fails = true;
    REQUIRE(bench.view->Refresh());
    CHECK(calls == 4);
    CHECK(bench.view->BlockElement(0)->GetPlainText() == "a <b>");
    CHECK(!(colorAt(0, 2) == colored));
}

// 문장 안 코드는 둥근 바탕이고, 표 머리의 굵기와 색은 스타일이 정한다.
TEST(UiFramework_MarkdownViewStylesInlineCodeAndTableHeader) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    MarkdownStyle style;
    style.inlineCode = ColorRef::FromTheme(ThemeSlot::Header);
    style.inlineCodeRadius = 5;
    style.tableHeaderText = ColorRef::FromTheme(ThemeSlot::Success);
    style.tableText = ColorRef::FromTheme(ThemeSlot::Warning);
    REQUIRE(bench.view->SetMarkdown(Text::FromValue("a`b`\n\n| h |\n|---|\n| c |")));
    bench.view->SetStyle(style);
    const LabelDecoration& code = bench.view->BlockElement(0)->Label()->Decorations()[1];
    CHECK(code.highlight == Optional<ColorRef>(style.inlineCode));
    CHECK(code.highlightRadius == 5.0f);
    CHECK(!bench.view->BlockElement(0)->Label()->Decorations()[0].highlight.HasValue());

    usize header = 0;
    usize cell = 0;
    for (usize i = 0; i < bench.view->BlockCount(); ++i) {
        const MarkdownBlock& block = bench.view->Document()->Blocks()[i];
        if (block.kind == MarkdownBlockKind::TableCell) {
            (block.header ? header : cell) = i;
        }
    }

    REQUIRE(header != 0 && cell != 0);
    CHECK(bench.view->BlockElement(header)->Label()->GetColor() == *style.tableHeaderText);
    CHECK(bench.view->BlockElement(cell)->Label()->GetColor() == *style.tableText);
    CHECK(bench.view->BlockElement(0)->Label()->GetColor() != *style.tableText);
    // 머리 칸만 있는 표로 마지막에 셰이핑한 글꼴을 본다.
    REQUIRE(bench.view->SetMarkdown(Text::FromValue("| h |\n|---|")));
    CHECK(bench.shaper->runs.Last().font.typeface == Typeface::Bold);
    style.tableHeaderBold = false;
    bench.view->SetStyle(style);
    CHECK(bench.shaper->runs.Last().font.typeface == Typeface::Regular);
}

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
    // 최소 합과 최대 합 사이면 남는 폭을 나눠 표가 꼭 맞는다.
    const float between = 50 + pad * 2;
    REQUIRE(bench.Layout(between));
    const float firstWidth = bench.Bounds(first).max.x - bench.Bounds(first).min.x;
    CHECK(firstWidth >= 5 + pad && firstWidth <= 5 + pad + 0.01f);
    CHECK(math::Abs(bench.Bounds(second).max.x - between) < 0.01f);
    // 최소 합보다 좁으면 열마다 최소 폭(가장 긴 단어 — 시험 셰이퍼는 byte마다 줄바꿈 기회라 한
    // 글자)이고 표는 넘친다.
    REQUIRE(bench.Layout(5));
    CHECK(bench.Bounds(second).max.x - bench.Bounds(second).min.x == 5 + pad);
    CHECK(bench.Bounds(second).max.x > 5);
}

// 줄마다 바탕을 그리는 표는 한 덩어리로 보인다. 첫 줄의 위와 마지막 줄의 아래 모서리만 둥글고,
// 머리 줄은 바탕이 없다. 줄이 하나면 네 모서리가 둥글다.
TEST(UiFramework_MarkdownViewRoundsTheTableRowsTogether) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    MarkdownStyle style;
    style.tableRows = true;
    style.tableRowRadius = 8;
    style.tableRowGap = 1;
    bench.view->SetStyle(style);
    const auto radii = [&bench](StringView markdown, usize count,
                                const Vec4* expected) noexcept -> bool {
        PaintList list(bench.allocator);
        if (!bench.Set(markdown) || !bench.Layout(200) || !bench.view->OnPaint(list, 0) ||
            list.Boxes().Size() != count) {
            return false;
        }

        for (usize index = 0; index < count; ++index) {
            if (list.Boxes()[index].cornerRadius != expected[index]) {
                return false;
            }
        }

        return true;
    };
    const Vec4 three[] = {{8, 8, 0, 0}, {}, {0, 0, 8, 8}};
    CHECK(radii("| h |\n|---|\n| a |\n| b |\n| c |", 3, three));
    // 뒤에 다른 글과 표가 와도 저마다 센다.
    const Vec4 apart[] = {{8, 8, 8, 8}, {8, 8, 0, 0}, {0, 0, 8, 8}};
    CHECK(radii("| h |\n|---|\n| a |\n\ntext\n\n| h |\n|---|\n| b |\n| c |\n\nend", 3, apart));
    CHECK(radii("| h |\n|---|", 0, nullptr));
}

// 빈 셀과 이스케이프한 \|는 표 셀이 된다.
TEST(UiFramework_MarkdownViewTableEdgeCells) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("| a | b \\| c |\n|---|---|\n| | x |\n"));
    REQUIRE(bench.Layout(300));
    const usize escaped = bench.Find(MarkdownBlockKind::TableCell, 1);
    const usize empty = bench.Find(MarkdownBlockKind::TableCell, 2);
    REQUIRE(escaped != MaxSize && empty != MaxSize);
    CHECK(bench.view->BlockElement(escaped)->Label()->GetText() == "b | c");
    CHECK(bench.view->BlockElement(empty)->Label()->GetText().IsEmpty());
}

// 깊이 상한을 넘은 인용은 더 들여 쓰지 않는다. 쪼갤 수 없는 긴 낱말은 폭 안에서 꺾인다.
TEST(UiFramework_MarkdownViewDepthCapAndLongToken) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    StringBuilder<> deep(bench.allocator);
    REQUIRE(deep.TryAppendRepeated('>', 30));
    REQUIRE(deep.TryAppend(" x\n\nabcdefghijklmnopqrstuvwxyz\n"));
    REQUIRE(bench.Set(deep.View()));
    REQUIRE(bench.Layout(50));
    const usize quoted = bench.Find(MarkdownBlockKind::Paragraph);
    REQUIRE(quoted != MaxSize);
    CHECK(bench.Bounds(quoted).min.x ==
          DefaultMarkdownStyle().quoteIndent * MarkdownDocument::MaxMarkdownDepth);
    const usize token = bench.Find(MarkdownBlockKind::Paragraph, 1);
    REQUIRE(token != MaxSize);
    CHECK(bench.Bounds(token).max.x <= 50);
    CHECK(bench.view->BlockElement(token)->Label()->Layout().Lines().Size() > 1);
}

// 창 배율이 1이 아니어도 표지는 첫 줄 기준선에 놓인다(로컬 좌표 — 배율이 곱해지지 않는다).
TEST(UiFramework_MarkdownViewMarkerIgnoresScale) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("- a\n- b\n"));
    REQUIRE(bench.Layout(300));
    const usize item = bench.Find(MarkdownBlockKind::ListItem, 1);
    REQUIRE(item != MaxSize);
    const Optional<Box2<float>> unscaled = bench.view->MarkerBounds(item);
    REQUIRE(unscaled);
    REQUIRE(bench.Layout(300, 2));
    const Optional<Box2<float>> scaled = bench.view->MarkerBounds(item);
    REQUIRE(scaled);
    CHECK(scaled->min == unscaled->min && scaled->max == unscaled->max);
}

// 측정(MeasureForWidth·원하는 크기)은 블록 레이블을 다시 나누지 않는다 — 두 번째 배치 뒤에도 줄은
// 그대로다.
TEST(UiFramework_MarkdownViewMeasureKeepsLabels) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("a long paragraph that wraps when the view is narrow\n\n"
                      "| a | long words here |\n|---|---|\n| 1 | 2 |\n"));
    // 첫 배치가 원하는 크기를 배치 폭 기준으로 바꾸고(무효화 한 번), 두 번째부터는 같다.
    REQUIRE(bench.Layout(60));
    REQUIRE(bench.Layout(60));
    const SharedPtr<RichText> para = bench.view->BlockElement(0);
    REQUIRE(para);
    const usize lines = para->Label()->Layout().Lines().Size();
    REQUIRE(lines > 1);
    const Vec2 desired = bench.view->GetDesiredSize();
    (void)bench.view->MeasureForWidth(1000);
    CHECK(para->Label()->Layout().Lines().Size() == lines);
    REQUIRE(bench.Layout(60));
    CHECK(para->Label()->Layout().Lines().Size() == lines);
    CHECK(bench.view->GetDesiredSize() == desired);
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

// percent-encoding한 "#조각"도 제목을 찾고, 다른 링크는 앱 LinkService로 간다.
TEST(UiFramework_MarkdownViewLinksReachService) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("[go](#\xC3\xBCn\xC3\xAF) [web](https://example.com/)\n\n"
                      "p\n\np\n\np\n\np\n\np\n\np\n\np\n\np\n\n# \xC3\x9Cn\xC3\xAF\n"));
    auto scroll = SharedPtr<ScrollView>::TryMake(bench.allocator, bench.allocator);
    auto links = SharedPtr<MarkdownTestLinks>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(scroll && links && scroll.Value()->TryAddChild(bench.view));
    Application app(bench.allocator);
    app.SetRoot(scroll.Value());
    REQUIRE(app.SetLinkService(links.Value()));
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 60}, {}), 1));
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 60}, {}), 1));
    const SharedPtr<RichText> first = bench.view->BlockElement(0);
    REQUIRE(first && first->LinkCount() == 2);
    CHECK(first->Link(0).Href() == "#%C3%BCn%C3%AF");
    REQUIRE(first->ActivateLink(0));
    CHECK(scroll.Value()->GetScrollOffset() > 0 && links.Value()->calls == 0);
    REQUIRE(first->ActivateLink(1));
    CHECK(links.Value()->calls == 1 && links.Value()->last.View() == "https://example.com/");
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

// 실패하면(원문 크기 초과·할당 실패) 앞 문서·블록을 그대로 둔다. 자식을 직접 더할 수 없다.
TEST(UiFramework_MarkdownViewKeepsPreviousOnFailure) {
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("# Kept\n\ntext"));
    const usize count = bench.view->BlockCount();
    StringBuilder<> huge(bench.allocator);
    REQUIRE(huge.TryAppendRepeated('a', MarkdownDocument::MaxMarkdownBytes + 1));
    Text big = Text::FromValue(huge.View());
    // Text 풀이 상한(1 MiB)이 먼저 막는다 — 오류 코드는 풀이 쪽이다.
    CHECK(!bench.view->SetMarkdown(big));
    CHECK(bench.view->BlockCount() == count);

    // 할당이 어디서 실패해도 앞 블록이 남는다(실패 지점을 하나씩 옮긴다).
    Text next = Text::FromValue("# New\n\n- a\n- b\n\n| x |\n|---|\n| 1 |\n");
    bool replaced = false;
    for (uint64 attempt = 1; attempt <= MarkdownViewMaxFailAttempts && !replaced; ++attempt) {
        bench.failing.FailOnAttempt(attempt);
        const auto set = bench.view->SetMarkdown(next);
        bench.failing.DisableFailure();
        replaced = static_cast<bool>(set);
        if (!replaced) {
            CHECK(set.Error() == ErrorCode::OutOfMemory);
            CHECK(bench.view->BlockCount() == count && bench.view->HeadingSlug(0) == "kept");
        }
    }

    CHECK(replaced && bench.view->HeadingSlug(0) == "new");
    REQUIRE(bench.Set("# Kept\n\ntext"));
    CHECK(bench.view->BlockCount() == count);
    CHECK(bench.view->HeadingSlug(0) == "kept");
    CHECK(bench.view->TryAddChild(SharedPtr<Element>{}).Error() == ErrorCode::Unsupported);
    CHECK(bench.view->DefaultAccessibleText().SourcePattern() == "Kept\ntext");
}

// 붙은 창의 언어로 풀어 블록을 만들고, 언어가 바뀌면 다시 만든다(푼 글자가 같으면 하지 않는다).
TEST(UiFramework_MarkdownViewFollowsTheHostLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    MarkdownTestBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->SetMarkdown(MakeTestLocalizedText(
        MarkdownLanguageId, MarkdownLanguageRevision, MarkdownLanguageSource)));
    // 제목은 첫 블록이라 첫 RichText 자식이다.
    const auto heading = [&bench]() noexcept -> StringView {
        for (usize i = 0; i < bench.view->ChildCount(); ++i) {
            if (const auto* text = ElementCast<RichText>(bench.view->ChildAt(i))) {
                return text->GetPlainText();
            }
        }

        return {};
    };
    CHECK(heading() == "Hello");
    Application app(bench.allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(bench.view);
    const Geometry viewport = Geometry::Root(MarkdownLanguageViewport, {});
    REQUIRE(app.PrepareLayout(viewport, 1));

    // 번역이 없는 언어로 바뀌면 블록을 다시 만들지 않는다.
    const uint32 shaped = bench.shaper->shapeCalls;
    provider.Set(MakeTestTextContext("fr", {}));
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(bench.shaper->shapeCalls == shaped);
    CHECK(heading() == "Hello");

    // 다시 만들기가 실패하면 앞 블록을 그대로 둔다.
    const CatalogEntry entries[] = {
        {MarkdownLanguageId, MarkdownLanguageRevision, MarkdownLanguageGerman}};
    bench.shaper->failAfterShaping = 1;
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(bench.shaper->failAfterShaping == 0);
    CHECK(heading() == "Hello");

    // 다음 전환에 다시 시도한다.
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(heading() == "Hallo");
    CHECK(bench.view->GetMarkdown().SourcePattern() == StringView(MarkdownLanguageSource));

    // 원문 문맥으로 돌아오면 다시 원문이다.
    provider.Set(TextContextSnapshot::Source());
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(heading() == "Hello");
}

} // namespace rocks::ui
