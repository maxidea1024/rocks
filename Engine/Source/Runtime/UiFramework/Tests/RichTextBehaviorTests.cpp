#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/LinkService.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Text/RichText/RichText.h>

#include "RichTextTestSupport.h"

// RichText 동작 보강 시험이다(Docs/Design/UiToolkit 27.14절 — UW4r 리뷰 반영): 마크업 가장자리(빈
// 글·태그만·원문의 진짜 U+FFFC), 데코레이터 등록 순서·실패 시 바깥 스타일 내용, 선택 바탕이 실제로
// 그려지는지(초점 없으면 흐림), 여러 줄 링크의 조각별 초점 외곽선, 말줄임으로 숨은 인라인 Element의
// 보이기, 셰이퍼 없는 넘침 정책, 링크 서비스 실패 전달, 태그 밖 run 스타일, 말줄임 표지 크기.

namespace rocks::ui {

namespace {

constexpr Vec2 BehaviorViewport{200, 60};

// 태그 이름 하나를 받아 호출 수를 세는 데코레이터다(fail이면 실패를 돌려준다).
class BehaviorCountingDecorator final : public RichTextDecorator {
public:
    BehaviorCountingDecorator(StringView name, bool fail) noexcept : name_(name), fail_(fail) {
    }

    bool Supports(const RichTextTagView& tag) const noexcept override {
        return tag.Name() == name_;
    }

    Result<RichTextDecoration> Decorate(Allocator&, const RichTextTagView&,
                                        const FontStyle&) noexcept override {
        ++calls;
        if (fail_) {
            return Result<RichTextDecoration>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<RichTextDecoration>::Success(
            {.style = {.color = ColorRef::FromTheme(ThemeSlot::Error)}});
    }

    uint32 calls = 0;

private:
    StringView name_;
    bool fail_ = false;
};

// <box/>를 고정 크기 버튼으로 바꾼다.
class BehaviorBoxDecorator final : public RichTextDecorator {
public:
    bool Supports(const RichTextTagView& tag) const noexcept override {
        return tag.Name() == "box";
    }

    Result<RichTextDecoration> Decorate(Allocator& allocator, const RichTextTagView&,
                                        const FontStyle&) noexcept override {
        auto made = SharedPtr<Button>::TryMake(allocator, allocator);
        if (!made) {
            return Result<RichTextDecoration>::Failure(made.Error());
        }

        button = made.Value();
        button->SetDesiredSize({10, 10});
        RichTextDecoration decoration;
        decoration.object = true;
        decoration.element = button;
        decoration.baselineOffset = 0.0f;
        return Result<RichTextDecoration>::Success(Move(decoration));
    }

    SharedPtr<Button> button;
};

// 늘 실패하는 링크 서비스다.
class BehaviorFailingLinks final : public LinkService {
public:
    Result<void> OpenLink(StringView) noexcept override {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }
};

struct BehaviorBench {
    SystemAllocator allocator;
    Application app{allocator};
    RichBench rich{allocator};

    bool Build(StringView markup) noexcept {
        if (!rich.Make() || !rich.Set(markup)) {
            return false;
        }

        app.SetRoot(rich.rich);
        return Update();
    }

    bool Update() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(BehaviorViewport, {}), 1));
    }

    // 지금 그리기 목록에서 color인 상자 수다.
    usize Boxes(LinearColor color) noexcept {
        auto cache = app.UpdatePaintCache(Geometry::Root(BehaviorViewport, {}), 1);
        usize count = 0;
        if (cache) {
            for (const PaintBox& box : cache.Value()->List().Boxes()) {
                count += box.color == color ? 1 : 0;
            }
        }

        return count;
    }

    // 초점 외곽선 상자 수다(기본 FocusOutlineStyle — Primary 1 px 외곽선).
    usize FocusOutlines() noexcept {
        auto cache = app.UpdatePaintCache(Geometry::Root(BehaviorViewport, {}), 1);
        usize count = 0;
        if (cache) {
            for (const PaintBox& box : cache.Value()->List().Boxes()) {
                count += box.roundedBox && box.outlineWidth == 1 &&
                                 box.outlineColor == app.Theme().Get(ThemeSlot::Primary)
                             ? 1
                             : 0;
            }
        }

        return count;
    }
};

} // namespace

// 빈 글·태그만 있는 글은 원문이 비고, 원문에 원래 있던 U+FFFC는 객체가 아니라 글자다(복사에도
// 그대로).
TEST(UiFramework_RichTextMarkupEdgeCases) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(bench.Set(""));
    CHECK(bench.rich->GetPlainText().IsEmpty() && bench.rich->ObjectCount() == 0);
    REQUIRE(bench.Set("<Bold></>"));
    CHECK(bench.rich->GetPlainText().IsEmpty());
    REQUIRE(bench.Set("a\xEF\xBF\xBC"
                      "b"));
    CHECK(bench.rich->ObjectCount() == 0 && bench.rich->GetPlainText() == "a\xEF\xBF\xBC"
                                                                          "b");
    bench.rich->SetSelectable(true);
    bench.rich->SelectAll();
    String copied(allocator);
    REQUIRE(bench.rich->SelectedText(copied));
    CHECK(copied.View() == "a\xEF\xBF\xBC"
                           "b");
}

// 앱 데코레이터는 등록 순서로 보고(Supports가 참인 첫 것), 기본 아이콘보다 먼저다. 실패하면 그
// 태그는 알 수 없는 태그처럼 내용만 바깥 스타일로 남는다.
TEST(UiFramework_RichTextDecoratorOrderAndFailure) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    auto first = SharedPtr<BehaviorCountingDecorator>::TryMake(allocator, "x", false);
    auto second = SharedPtr<BehaviorCountingDecorator>::TryMake(allocator, "x", false);
    auto icons = SharedPtr<BehaviorCountingDecorator>::TryMake(allocator, "icon", false);
    auto failing = SharedPtr<BehaviorCountingDecorator>::TryMake(allocator, "fail", true);
    REQUIRE(first && second && icons && failing);
    REQUIRE(bench.rich->AddDecorator(first.Value()));
    REQUIRE(bench.rich->AddDecorator(second.Value()));
    REQUIRE(bench.rich->AddDecorator(icons.Value()));
    REQUIRE(bench.rich->AddDecorator(failing.Value()));
    REQUIRE(bench.Set("<x>a</><icon src=\"Common/Save\">b</><Bold><fail>c</></>"));
    CHECK(first.Value()->calls == 1 && second.Value()->calls == 0);
    // 앱이 icon을 가져갔다 — 객체가 아니라 스타일 run이다.
    CHECK(icons.Value()->calls == 1 && bench.rich->ObjectCount() == 0);
    CHECK(bench.rich->GetPlainText() == "abc");
    // 실패한 태그의 내용은 바깥(Bold) 스타일이다.
    REQUIRE(bench.shaper->runs.Size() == 2);
    CHECK(bench.shaper->runs[1].font.typeface == Typeface::Bold);
    const auto decorations = bench.rich->Label()->Decorations();
    CHECK(decorations[0].color == Optional<ColorRef>(ColorRef::FromTheme(ThemeSlot::Error)));
    CHECK(!decorations[2].color);
}

// 선택 바탕은 색·바탕이 없는 글(레이블 빠른 길)에서도 그려지고, 초점이 없으면 알파 0.5다.
TEST(UiFramework_RichTextSelectionIsPainted) {
    BehaviorBench bench;
    REQUIRE(bench.Build("plain words"));
    bench.rich.rich->SetSelectable(true);
    REQUIRE(bench.rich.rich->Select(0, 5));
    LinearColor color =
        DefaultEditableTextStyle().selection.Resolve(bench.app.Theme(), StyleColorContext{});
    LinearColor dim = color;
    dim.a *= 0.5f;
    CHECK(bench.Boxes(dim) == 1);
    REQUIRE(bench.app.SetFocus(0, bench.rich.rich, FocusCause::Pointer));
    CHECK(bench.Boxes(color) == 1);
    bench.rich.rich->ClearSelection();
    CHECK(bench.Boxes(color) == 0);
}

// 줄을 넘는 링크에 키보드 초점이 오면 보이는 조각(줄)마다 외곽선을 그린다.
TEST(UiFramework_RichTextLinkFocusOutlinesEveryPiece) {
    BehaviorBench bench;
    REQUIRE(bench.rich.Make());
    REQUIRE(bench.rich.rich->SetLayoutOptions(30, text::TextAlignment::Left, true));
    REQUIRE(bench.rich.Set("<a href=\"https://example.com/\">aaaa bbbb</>"));
    bench.app.SetRoot(bench.rich.rich);
    REQUIRE(bench.Update());
    REQUIRE(bench.rich.rich->Label()->Layout().Lines().Size() == 2);
    REQUIRE(bench.app.MoveFocus(0, true, false, FocusCause::Navigation).Value());
    CHECK(bench.FocusOutlines() == 2);
}

// 말줄임으로 숨은 인라인 Element는 Hidden이고(그리지 않고 Tab에서 빠진다), 다시 보이면 원래 값이다.
TEST(UiFramework_RichTextHiddenInlineElementLeavesTabOrder) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    auto boxes = SharedPtr<BehaviorBoxDecorator>::TryMake(allocator);
    REQUIRE(boxes && bench.rich->AddDecorator(boxes.Value()));
    REQUIRE(bench.rich->SetOverflow(TextOverflow::End));
    REQUIRE(bench.Set("abcdefgh <box/>"));
    REQUIRE(bench.Layout({30, 20}));
    REQUIRE(boxes.Value()->button);
    CHECK(boxes.Value()->button->GetVisibility() == Visibility::Hidden);
    REQUIRE(bench.Layout({200, 20}));
    CHECK(boxes.Value()->button->GetVisibility() == Visibility::Visible);
}

// 셰이퍼가 없으면 표지를 만들 수 없어 넘침 정책은 NotReady다(조용히 Clip이 되지 않는다). 링크
// 서비스 실패는 그 오류를 돌려준다(경고 로그와 함께).
TEST(UiFramework_RichTextReportsMissingShaperAndServiceFailure) {
    SystemAllocator allocator;
    auto bare = SharedPtr<RichText>::TryMake(allocator, allocator, SharedPtr<TextShaper>{});
    REQUIRE(bare && bare.Value()->Initialize({.font = {.size = RichTestFontSize}}));
    CHECK(bare.Value()->SetOverflow(TextOverflow::End).Error() == ErrorCode::NotReady);
    CHECK(bare.Value()->SetOverflow(TextOverflow::Clip));

    BehaviorBench bench;
    REQUIRE(bench.Build("<a href=\"https://example.com/\">x</>"));
    auto failing = SharedPtr<BehaviorFailingLinks>::TryMake(bench.allocator);
    REQUIRE(failing && bench.app.SetLinkService(failing.Value()));
    CHECK(bench.rich.rich->ActivateLink(0).Error() == ErrorCode::DependencyFailed);
}

// 태그 없는 글자의 run 스타일(SetBaseRun — 53.9.2절 5항): 태그는 그 안에 중첩된 것처럼 덮고, 링크
// 밑줄은 링크 규칙이 이긴다. 전체 글자 툴팁 사본은 색만 툴팁 글자색이고 나머지는 같다.
TEST(UiFramework_RichTextBaseRunActsAsOuterStyle) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    RichText& rich = *bench.rich;
    REQUIRE(rich.Styles().Set("upright", {.italic = false}));
    const ColorRef red = ColorRef::Specified({1, 0, 0, 1});
    rich.SetBaseRun({.typeface = Typeface::Bold, .italic = true, .color = red, .underline = true});
    REQUIRE(bench.Set("a<upright>b</><Code>c</><a href=\"https://example.com/\">d</>"));
    REQUIRE(bench.shaper->runs.Size() == 4);
    CHECK(bench.shaper->runs[0].font.typeface == Typeface::BoldItalic);
    CHECK(bench.shaper->runs[1].font.typeface == Typeface::Bold);
    CHECK(bench.shaper->runs[3].font.typeface == Typeface::BoldItalic);
    const auto decorations = rich.Label()->Decorations();
    REQUIRE(decorations.Size() == 4);
    CHECK(decorations[0].color == Optional<ColorRef>(red) && !decorations[0].highlight);
    CHECK(decorations[0].underline == LabelUnderline::Solid);
    CHECK(decorations[1].underline == LabelUnderline::Solid);
    CHECK(decorations[2].highlight == Optional<ColorRef>(ColorRef::FromTheme(ThemeSlot::Input)));
    CHECK(decorations[3].underline == LabelUnderline::Dotted);

    REQUIRE(rich.SetOverflow(TextOverflow::End));
    REQUIRE(bench.Layout({12, 20}));
    REQUIRE(rich.Label()->IsTruncated());
    // 드러내는 중에는 전체 글자 툴팁이 없다(53.9.4절).
    REQUIRE(rich.SetRevealedClusters(1));
    CHECK(rich.MakeToolTip().Error() == ErrorCode::NotFound);
    REQUIRE(rich.SetRevealedClusters({}));
    REQUIRE(rich.MakeToolTip());
    REQUIRE(bench.shaper->runs.Size() == 4);
    CHECK(bench.shaper->runs[0].font.typeface == Typeface::BoldItalic);
    CHECK(bench.shaper->runs[1].font.typeface == Typeface::Bold);
}

// 기본 글꼴 크기를 바꾸면 말줄임 표지도 새 크기로 다시 만든다.
TEST(UiFramework_RichTextFontSizeReshapesEllipsis) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(bench.rich->SetOverflow(TextOverflow::End));
    REQUIRE(bench.Set("abcdefghijklmnop"));
    REQUIRE(bench.rich->SetTextStyle({.font = {.size = RichTestFontSize / 2}}));
    // 글자와 표지가 모두 폭 2.5다: 폭 20에 글자 일곱과 표지가 들어간다(표지가 앞 크기 5면 여섯).
    REQUIRE(bench.Layout({20, 20}));
    REQUIRE(bench.rich->Label()->IsElided());
    REQUIRE(bench.rich->Label()->VisibleRuns().Size() == 1);
    CHECK(bench.rich->Label()->VisibleRuns()[0].count == 7);
}

} // namespace rocks::ui
