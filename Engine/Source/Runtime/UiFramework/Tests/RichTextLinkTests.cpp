#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/LinkService.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/AccessibleNode.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/RichText/RichText.h>

#include "RichTextTestSupport.h"

// RichText 링크 시험이다(Docs/Design/UiToolkit 27.7절 UW4r4): 링크 데코레이터·속성·스타일, 점선
// 밑줄과 hover·초점 실선, 커서 Hand, 누름·끌기 문턱, 클릭 콜백 → LinkService, 서비스 없음, 초점
// 자식 Tab·Enter, href 툴팁, 말줄임으로 숨은 링크, 마크업을 바꾸면 hover·초점 자식을 지움.
//
// 작업대: 글자 한 byte = 폭 5 px(크기 10), 줄 높이 12.5. "ab<a …>cd</>ef<a …>gh</>"에서 링크 0은
// x 10–20, 링크 1은 x 30–40이다.

namespace rocks::ui {

namespace {

constexpr Vec2 LinkTestViewport{200, 40};
constexpr Vec2 LinkTestFirst{15, 5};
constexpr Vec2 LinkTestSecond{35, 5};
constexpr Vec2 LinkTestPlain{5, 5};
constexpr StringView LinkTestMarkup =
    "ab<a href=\"https://example.com/a\" data=\"x&amp;y\">cd</>ef<a id=\"two\">gh</>";

// 받은 URL을 기록하는 가짜 링크 서비스다(실제 브라우저를 띄우지 않는다).
class LinkTestService final : public LinkService {
public:
    explicit LinkTestService(Allocator& allocator) noexcept : last(allocator) {
    }

    Result<void> OpenLink(StringView url) noexcept override {
        ++calls;
        (void)last.TryAssign(url);
        return Result<void>::Success();
    }

    String last;
    uint32 calls = 0;
};

struct LinkTestBench {
    SystemAllocator allocator;
    Application app{allocator};
    RichBench rich{allocator};
    SharedPtr<LinkTestService> links;

    bool Build(StringView markup = LinkTestMarkup) noexcept {
        auto service = SharedPtr<LinkTestService>::TryMake(allocator, allocator);
        if (!service || !rich.Make() || !rich.Set(markup)) {
            return false;
        }

        links = service.Value();
        app.SetRoot(rich.rich);
        return app.SetLinkService(links) && Update();
    }

    bool Update() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(LinkTestViewport, {}), 1));
    }

    bool Click(Vec2 point) noexcept {
        return app.RoutePointer({PointerEventType::Down, point}) &&
               app.RoutePointer({PointerEventType::Up, point});
    }

    LabelUnderline Underline(usize cluster) const noexcept {
        const auto decorations = rich.rich->Label()->Decorations();
        return cluster < decorations.Size() ? decorations[cluster].underline : LabelUnderline::None;
    }
};

} // namespace

// <a>는 스타일 run이고 속성 전체(이스케이프를 푼 값)가 링크 값이다. 링크 글자는 Hyperlink 색에 점선
// 밑줄이다. 대상 없는 <a>·자체 닫힘은 링크가 아니다(내용은 남는다).
TEST(UiFramework_RichTextLinkDecoratesAndKeepsAttributes) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(bench.Set(LinkTestMarkup));
    CHECK(bench.rich->GetPlainText() == "abcdefgh");
    REQUIRE(bench.rich->LinkCount() == 2);
    const RichTextLink first = bench.rich->Link(0);
    CHECK(first.Index() == 0 && first.Href() == "https://example.com/a" && first.Id().IsEmpty());
    REQUIRE(first.AttributeCount() == 2);
    CHECK(first.AttributeName(1) == "data" &&
          first.Attribute("data") == Optional<StringView>("x&y"));
    CHECK(bench.rich->Link(1).Id() == "two" && bench.rich->Link(1).Href().IsEmpty());
    CHECK(bench.rich->Link(2).AttributeCount() == 0);
    const auto decorations = bench.rich->Label()->Decorations();
    REQUIRE(decorations.Size() == 8);
    CHECK(decorations[1].underline == LabelUnderline::None);
    CHECK(decorations[2].underline == LabelUnderline::Dotted);
    CHECK(decorations[3].color == Optional<ColorRef>(ColorRef::FromTheme(ThemeSlot::Primary)));
    CHECK(decorations[4].underline == LabelUnderline::None && !decorations[4].color);
    // 색만 바꾸는 Hyperlink는 run을 나누지 않는다.
    CHECK(bench.shaper->runs.Size() == 1);

    REQUIRE(bench.Set("<a>x</><a href=\"\">y</><a href=\"h:/\"/>z"));
    CHECK(bench.rich->LinkCount() == 0 && bench.rich->GetPlainText() == "xyz");
    CHECK(bench.rich->Label()->Decorations()[0].underline == LabelUnderline::None);
}

// 링크 안 링크는 안쪽이 이기고, style 속성은 집합 스타일을 덮는다. 링크 안 아이콘 객체에는 밑줄이
// 없지만 링크다.
TEST(UiFramework_RichTextLinkNestingStyleAndObjects) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("<a id=\"o\">a<a id=\"i\" style=\"Bold\">b</>c</>"));
    REQUIRE(bench.rich->LinkCount() == 2);
    const auto runs = bench.shaper->runs.View();
    REQUIRE(runs.Size() == 3);
    CHECK(runs[1].byteEnd == 2 && runs[1].font.typeface == Typeface::Bold);
    REQUIRE(bench.Layout(LinkTestViewport));
    const Optional<Box2<float>> outer = bench.rich->LinkBounds(0);
    const Optional<Box2<float>> inner = bench.rich->LinkBounds(1);
    REQUIRE(outer && inner);
    CHECK(outer->min.x == 0 && outer->max.x == 5);
    CHECK(inner->min.x == 5 && inner->max.x == 10);
    // 모르는 style 이름은 경고만 하고 링크는 남는다.
    REQUIRE(bench.Set("<a id=\"x\" style=\"Nope\">q</><a id=\"y\"><icon src=\"Common/Save\"/></>"));
    CHECK(bench.rich->LinkCount() == 2);
    REQUIRE(bench.Layout(LinkTestViewport));
    CHECK(bench.rich->Label()->Decorations()[1].underline == LabelUnderline::None);
    CHECK(bench.rich->LinkBounds(1).HasValue());
}

// 포인터가 링크 위면 hover(실선 밑줄)·커서 Hand이고, 벗어나면 점선·Arrow로 돌아온다.
TEST(UiFramework_RichTextLinkHoverShowsHandAndSolidUnderline) {
    LinkTestBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, LinkTestFirst}));
    CHECK(bench.rich.rich->HoveredLink() == 0);
    CHECK(bench.app.QueryMouseCursor(LinkTestFirst, 0) == input::MouseCursor::Hand);
    CHECK(bench.Underline(2) == LabelUnderline::Solid &&
          bench.Underline(3) == LabelUnderline::Solid);
    CHECK(bench.Underline(6) == LabelUnderline::Dotted);
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, LinkTestPlain}));
    CHECK(bench.rich.rich->HoveredLink() == MaxSize);
    CHECK(bench.app.QueryMouseCursor(LinkTestPlain, 0) == input::MouseCursor::Arrow);
    CHECK(bench.Underline(2) == LabelUnderline::Dotted);
    // 초점 자식은 hit 대상이 아니다(누름·커서는 RichText가 받는다).
    Element* hit = bench.rich.rich->HitTest(LinkTestFirst);
    CHECK(hit != bench.rich.rich->LinkTarget(0).Get());
}

// 누름 → 같은 링크 위 놓음이면 연다: 콜백이 처리하면 끝, 아니면 href를 LinkService로. 끌기 문턱을
// 넘거나 다른 곳에서 놓으면 열지 않는다. 누름은 키보드 초점을 옮기지 않는다.
TEST(UiFramework_RichTextLinkClickOpensThroughCallbackOrService) {
    LinkTestBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Click(LinkTestFirst));
    CHECK(bench.links->calls == 1 && bench.links->last.View() == "https://example.com/a");
    CHECK(!bench.app.GetFocus(0));

    uint32 handled = 0;
    bench.rich.rich->SetOnLinkClicked(
        RichText::LinkClickedHandler::CreateLambda([&](const RichTextLink& link) noexcept {
            if (link.Id() == "two") {
                ++handled;
                return true;
            }

            return false;
        }));
    REQUIRE(bench.Click(LinkTestSecond));
    CHECK(handled == 1 && bench.links->calls == 1);
    // 콜백이 거짓이면 href로 연다.
    REQUIRE(bench.Click(LinkTestFirst));
    CHECK(bench.links->calls == 2);

    // 끌기 문턱을 넘으면 열지 않는다.
    REQUIRE(bench.app.RoutePointer({PointerEventType::Down, LinkTestFirst}));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, {LinkTestFirst.x + 8, 5}}));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, LinkTestFirst}));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, LinkTestFirst}));
    CHECK(bench.links->calls == 2);
    // 링크 밖에서 놓으면 열지 않는다.
    REQUIRE(bench.app.RoutePointer({PointerEventType::Down, LinkTestFirst}));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, LinkTestPlain}));
    CHECK(bench.links->calls == 2);
    // 오른쪽 누름은 링크가 아니다.
    PointerEvent right{PointerEventType::Down, LinkTestFirst};
    right.button = input::MouseButton::Right;
    REQUIRE(bench.app.RoutePointer(right));
    right.type = PointerEventType::Up;
    REQUIRE(bench.app.RoutePointer(right));
    CHECK(bench.links->calls == 2);
}

// href 없는 링크를 콜백이 처리하지 않으면 NotFound, 서비스가 없으면 NotReady다(둘 다 경고).
TEST(UiFramework_RichTextLinkReportsUnhandledAndMissingService) {
    LinkTestBench bench;
    REQUIRE(bench.Build());
    CHECK(bench.rich.rich->ActivateLink(1).Error() == ErrorCode::NotFound);
    CHECK(bench.rich.rich->ActivateLink(2).Error() == ErrorCode::InvalidArgument);
    REQUIRE(bench.app.SetLinkService({}));
    CHECK(bench.rich.rich->ActivateLink(0).Error() == ErrorCode::NotReady);
    CHECK(bench.links->calls == 0);
}

// 링크마다 초점 자식이 있어 Tab이 링크 사이를 돌고, 초점 링크는 실선 밑줄·외곽선, Enter가 연다.
TEST(UiFramework_RichTextLinkKeyboardFocusAndEnter) {
    LinkTestBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.app.MoveFocus(0, true, false, FocusCause::Navigation).Value());
    const SharedPtr<Element> first = bench.rich.rich->LinkTarget(0);
    REQUIRE(first && bench.app.GetFocus(0) == first);
    CHECK(first->IsFocusOutlineVisible());
    CHECK(bench.Underline(2) == LabelUnderline::Solid &&
          bench.Underline(6) == LabelUnderline::Dotted);
    CHECK(first->GetGeometry().size.x == 10);
    REQUIRE(first->SendKey(0, input::InputEvent::KeyDown(input::Key::Enter)).IsHandled());
    CHECK(bench.links->calls == 1);
    // 다음 Tab은 두 번째 링크, Shift+Tab은 다시 첫 링크다.
    REQUIRE(bench.app.MoveFocus(0, true, false, FocusCause::Navigation).Value());
    CHECK(bench.app.GetFocus(0) == bench.rich.rich->LinkTarget(1));
    CHECK(bench.Underline(2) == LabelUnderline::Dotted &&
          bench.Underline(6) == LabelUnderline::Solid);
    REQUIRE(bench.app.MoveFocus(0, false, false, FocusCause::Navigation).Value());
    CHECK(bench.app.GetFocus(0) == first);
    // 확인 키가 아닌 키는 처리하지 않는다.
    CHECK(!first->SendKey(0, input::InputEvent::KeyDown(input::Key::A)).IsHandled());
    CHECK(bench.links->calls == 1);
}

// href 링크 위에서만 툴팁이 있고, hover 링크가 바뀌면 툴팁 revision이 오른다. 끌 수 있다.
TEST(UiFramework_RichTextLinkToolTipShowsHref) {
    LinkTestBench bench;
    REQUIRE(bench.Build());
    RichText& rich = *bench.rich.rich;
    CHECK(rich.HasToolTip());
    CHECK(rich.MakeToolTip().Error() == ErrorCode::NotFound);
    const uint64 before = rich.ToolTipRevision();
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, LinkTestFirst}));
    CHECK(rich.ToolTipRevision() != before);
    auto tip = rich.MakeToolTip();
    CHECK(tip && tip.Value());
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, LinkTestSecond}));
    CHECK(rich.MakeToolTip().Error() == ErrorCode::NotFound);
    // href 툴팁을 끄면 링크 위에서도 툴팁이 없다(잘린 글이 아니므로 전체 글자 툴팁도 없다).
    REQUIRE(rich.SetLinkToolTips(false));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, LinkTestFirst}));
    CHECK(rich.HasToolTip() && rich.MakeToolTip().Error() == ErrorCode::NotFound);
    REQUIRE(rich.SetLinkToolTips(true));
    CHECK(static_cast<bool>(rich.MakeToolTip()));
}

// 말줄임으로 잘린 리치 텍스트는 링크 밖에서 전체 글자 툴팁을 보인다(27.9절).
TEST(UiFramework_RichTextElidedTextShowsFullTextToolTip) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(bench.rich->SetOverflow(TextOverflow::End));
    REQUIRE(bench.Set("abcdefghij <a href=\"https://example.com\">link</>"));
    REQUIRE(bench.Layout({30, 20}));
    REQUIRE(bench.rich->Label()->IsElided());
    auto tip = bench.rich->MakeToolTip();
    CHECK(tip && tip.Value());
}

// 전체 글자 툴팁은 같은 마크업의 새 RichText다 — 인라인 아이콘·앱 스타일이 남고, 글자색은 툴팁
// 글자색이고, 말줄임이 없다(27.9절 — 2026-12-08 툴팁 안 아이콘이 빈칸이던 것을 고침).
TEST(UiFramework_RichTextFullTextToolTipKeepsObjectsAndStyles) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(bench.rich->Styles().Set("Accent", {.color = ColorRef::FromTheme(ThemeSlot::Primary)}));
    // 원본이 지운 기본 스타일은 사본에도 없다.
    REQUIRE(bench.rich->Styles().Find("Bold"));
    bench.rich->Styles().Clear();
    REQUIRE(bench.rich->Styles().Set("Accent", {.color = ColorRef::FromTheme(ThemeSlot::Primary)}));
    REQUIRE(bench.rich->SetOverflow(TextOverflow::End));
    REQUIRE(bench.Set("<Accent>abcdefghij</> <icon src=\"Common/Save\"/> tail"));
    REQUIRE(bench.Layout({30, 20}));
    REQUIRE(bench.rich->Label()->IsElided());
    auto tip = bench.rich->MakeToolTip();
    REQUIRE(tip && tip.Value());
    RichText* full = ElementCast<RichText>(tip.Value()->ChildAt(0));
    REQUIRE(full);
    CHECK(full != bench.rich.Get());
    CHECK(full->ObjectCount() == 1 && full->ObjectKind(0) == RichTextObjectKind::Icon);
    CHECK(full->Styles().Find("Accent") && !full->Styles().Find("Bold"));
    REQUIRE(full->Label());
    CHECK(full->Label()->GetColor() == DefaultToolTipStyle().text.color);
    CHECK(full->Label()->GetWrapPolicy() == bench.rich->Label()->GetWrapPolicy());
    REQUIRE(tip.Value()->Prepass(1));
    REQUIRE(tip.Value()->Arrange(Geometry::Root(tip.Value()->GetDesiredSize(), {})));
    CHECK(!full->Label()->IsTruncated());
}

// 말줄임으로 숨은 링크는 조각이 없고 초점을 받지 않으며 누를 수 없다.
TEST(UiFramework_RichTextLinkHiddenByEllipsis) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(bench.rich->SetOverflow(TextOverflow::End));
    REQUIRE(bench.Set("abcdef<a href=\"https://example.com\">gh</>"));
    REQUIRE(bench.Layout({30, 20}));
    REQUIRE(bench.rich->Label()->IsElided());
    CHECK(!bench.rich->LinkBounds(0));
    CHECK(!bench.rich->LinkTarget(0)->SupportsKeyboardFocus());
    CHECK(bench.rich->QueryMouseCursor({35, 5}) == input::MouseCursor::Arrow);
}

// 링크마다 Link 역할 접근성 노드가 있고 글자는 그 링크의 원문(객체는 alt)이다. 말줄임으로 숨은
// 링크와 뗀 초점 자식은 노드를 내지 않는다(27.7절 — UW4e).
TEST(UiFramework_RichTextLinkAccessibleNodes) {
    LinkTestBench bench;
    REQUIRE(bench.Build("ab<a href=\"https://example.com/a\">c<icon src=\"Common/Save\" "
                        "alt=\"[save]\"/>d</>ef<a id=\"two\">gh</>"));
    const auto countLinks = [&](StringView first, StringView second) noexcept {
        auto tree = bench.app.AccessibleTree(0);
        if (!tree) {
            return MaxSize;
        }

        usize found = 0;
        for (const AccessibleNode& node : tree.Value()) {
            if (node.role != AccessibleRole::Link) {
                continue;
            }

            const StringView expected = found == 0 ? first : second;
            if (node.name.View() != expected || !node.focusable) {
                return MaxSize;
            }

            ++found;
        }

        return found;
    };
    CHECK(countLinks("c[save]d", "gh") == 2);
    const SharedPtr<Element> old = bench.rich.rich->LinkTarget(0);
    CHECK(old->GetAccessibleRole() == AccessibleRole::Link);
    // 마크업을 바꾸면 앞 초점 자식은 노드를 내지 않는다(떼어졌고 Excluded).
    REQUIRE(bench.rich.Set("plain <a id=\"n\">new</>"));
    REQUIRE(bench.Update());
    CHECK(!old->IsAccessible() && old->DefaultAccessibleText().SourcePattern().IsEmpty());
    CHECK(countLinks("new", {}) == 1);
}

// 링크 안 링크: 안쪽 글자는 안쪽 링크 몫이고, 바깥 링크는 나머지 글자다. 글자가 모두 안쪽 몫이면
// 바깥 링크는 href, href가 없으면 id로 이름 짓는다(27.7절).
TEST(UiFramework_RichTextNestedLinkAccessibleText) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("<a href=\"https://out\">pre<a id=\"in\">mid</>post</>"));
    REQUIRE(bench.rich->LinkCount() == 2);
    CHECK(bench.rich->LinkTarget(0)->DefaultAccessibleText().SourcePattern() == "prepost");
    CHECK(bench.rich->LinkTarget(1)->DefaultAccessibleText().SourcePattern() == "mid");
    REQUIRE(bench.Set("<a href=\"https://out\"><a id=\"in\">all</></>"));
    CHECK(bench.rich->LinkTarget(0)->DefaultAccessibleText().SourcePattern() == "https://out");
    CHECK(bench.rich->LinkTarget(1)->DefaultAccessibleText().SourcePattern() == "all");
    REQUIRE(bench.Set("<a id=\"outer\"><a href=\"https://in\">all</></>"));
    CHECK(bench.rich->LinkTarget(0)->DefaultAccessibleText().SourcePattern() == "outer");
}

// 말줄임으로 숨은 링크의 초점 자식은 접근성에서 빠지고, 다시 보이면 돌아온다.
TEST(UiFramework_RichTextLinkHiddenByEllipsisIsNotAccessible) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(bench.rich->SetOverflow(TextOverflow::End));
    REQUIRE(bench.Set("abcdef<a href=\"https://example.com\">gh</>"));
    REQUIRE(bench.Layout({30, 20}));
    REQUIRE(bench.rich->Label()->IsElided());
    CHECK(!bench.rich->LinkTarget(0)->IsAccessible());
    REQUIRE(bench.Layout({200, 20}));
    CHECK(bench.rich->LinkTarget(0)->IsAccessible());
    CHECK(bench.rich->LinkTarget(0)->DefaultAccessibleText().SourcePattern() == "gh");
}

// 마크업을 바꾸면 hover를 지우고 앞 초점 자식을 뗀다. 초점을 쥔 링크가 있었으면 같은 번호의 새
// 링크로 초점을 옮긴다(키보드로 연 링크의 콜백이 글자를 바꿔도 자리를 잃지 않는다).
TEST(UiFramework_RichTextLinkRebuildClearsHoverAndKeepsFocus) {
    LinkTestBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, LinkTestFirst}));
    REQUIRE(bench.app.MoveFocus(0, true, false, FocusCause::Navigation).Value());
    const SharedPtr<Element> old = bench.rich.rich->LinkTarget(0);
    REQUIRE(bench.rich.Set("plain <a id=\"n\">new</>"));
    CHECK(bench.rich.rich->HoveredLink() == MaxSize);
    CHECK(!old->Parent() && !old->SupportsKeyboardFocus());
    REQUIRE(bench.rich.rich->LinkCount() == 1);
    REQUIRE(bench.Update());
    CHECK(bench.app.GetFocus(0) == bench.rich.rich->LinkTarget(0));
    CHECK(bench.app.GetFocusCause(0) == FocusCause::Navigation);
    CHECK(bench.Underline(6) == LabelUnderline::Solid);
    // 초점 링크가 없어지면(링크 없는 글) 초점은 다음 갱신에서 놓인다.
    REQUIRE(bench.rich.Set("no links"));
    REQUIRE(bench.Update());
    CHECK(!bench.app.GetFocus(0));
}

} // namespace rocks::ui
