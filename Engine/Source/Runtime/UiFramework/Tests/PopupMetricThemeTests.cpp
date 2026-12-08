#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/SectionHeader.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Popups/DragDecorator.h>
#include <UiFramework/Popups/TextEntryPopup.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/TextLabel.h>

#include "BasicsBench.h"

// 팝업·표시 부품 테마 시험이다(Docs/Design/UiToolkit 42.7절 UWS2b): 머리글 내용 여백, 글자 입력
// 팝업 판 여백·레이블 뒤 간격, 끌기 장식 아이콘 칸·바탕("ComboButton" 메뉴 테두리), 툴팁 글자
// 크기(활성 "ToolTip"), 툴팁 상자 스타일·스크롤 막대 둘레 여백·펼침 화살표 들여쓰기(UWS2c1 —
// 명시 값이 이긴다).
// 활성 집합에 값을 넣으면 다음 프레임에 따르고 없으면 기본 값이다.

namespace rocks::ui {

namespace {

constexpr float ThemeTestFontSize = 8;

// 표준 등록부를 붙인 시험대다. core는 활성 CoreStyle 집합이다.
struct ThemeBench {
    BasicsBench bench;
    SharedPtr<StyleRegistry> registry;
    StyleSet* core = nullptr;

    bool Attach() noexcept {
        bench.shaper = MakeShaper(bench.allocator);
        auto made = CreateStandardStyleRegistry(bench.allocator);
        if (!bench.shaper || !made) {
            return false;
        }

        registry = made.Value();
        core = registry->FindSet(CoreStyleName).Get();
        bench.app.SetStyleRegistry(registry);
        return core != nullptr;
    }
};

} // namespace

TEST(UiFramework_SectionHeaderPaddingFollowsTheme) {
    ThemeBench theme;
    REQUIRE(theme.Attach());
    Allocator& allocator = theme.bench.allocator;
    auto header = SharedPtr<SectionHeader>::TryMake(allocator, allocator);
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    REQUIRE(header && label);
    Text text = Text::FromValue("Title");
    REQUIRE(text.IsValid() && theme.bench.shaper->Shape(*label.Value(), text, ThemeTestFontSize));
    REQUIRE(header.Value()->Initialize(label.Value()));
    REQUIRE(theme.bench.Make(header.Value()));
    const float content = label.Value()->GetDesiredSize().x;
    CHECK(header.Value()->GetDesiredSize().x == content + SectionHeaderContentPadding * 2);
    REQUIRE(theme.core->Set<float>(SectionHeaderContentPaddingMetric.name, 9.0f));
    REQUIRE(theme.bench.Frame());
    CHECK(header.Value()->GetDesiredSize().x == content + 18.0f);
}

TEST(UiFramework_TextEntryPopupPaddingFollowsTheme) {
    ThemeBench theme;
    REQUIRE(theme.Attach());
    Allocator& allocator = theme.bench.allocator;
    auto popup =
        SharedPtr<TextEntryPopup>::TryMake(allocator, allocator, theme.bench.shaper, Platform{});
    REQUIRE(popup && popup.Value()->Initialize({.label = "Name", .fontSize = ThemeTestFontSize}));
    REQUIRE(theme.bench.Make(popup.Value()));
    const Vec2 before = popup.Value()->GetDesiredSize();
    const float padding = DefaultMetricValue(TextEntryPopupPaddingMetric);
    const float gap = DefaultMetricValue(TextEntryPopupLabelGapMetric);
    CHECK(padding == TextEntryPopupPadding);
    // 판 여백 +2는 폭·높이 +4, 레이블 뒤 간격 +3은 높이 +3이다.
    REQUIRE(theme.core->Set<float>(TextEntryPopupPaddingMetric.name, padding + 2));
    REQUIRE(theme.core->Set<float>(TextEntryPopupLabelGapMetric.name, gap + 3));
    REQUIRE(theme.bench.Frame());
    const Vec2 after = popup.Value()->GetDesiredSize();
    CHECK(after.x == before.x + 4);
    CHECK(after.y == before.y + 7);
}

TEST(UiFramework_DragDecoratorFollowsTheme) {
    ThemeBench theme;
    REQUIRE(theme.Attach());
    Allocator& allocator = theme.bench.allocator;
    auto decorator = SharedPtr<DragDecorator>::TryMake(allocator, allocator, theme.bench.shaper);
    REQUIRE(decorator &&
            decorator.Value()->Initialize(
                {.text = "Move", .icon = icons::MenuCheck, .fontSize = ThemeTestFontSize}));
    REQUIRE(theme.bench.Make(decorator.Value()));
    CHECK(decorator.Value()->GetPadding() == DefaultComboButtonStyle().menuBorderPadding);
    const Vec2 size = decorator.Value()->GetDesiredSize();
    // 아이콘 칸은 오른쪽만 띄우므로(UE Padding(0, 0, 3, 0)) +2면 폭 +2, 높이는 그대로다.
    REQUIRE(theme.core->Set<float>(DragDecoratorIconGapMetric.name,
                                   DefaultMetricValue(DragDecoratorIconGapMetric) + 2));
    REQUIRE(theme.bench.Frame());
    CHECK(decorator.Value()->GetDesiredSize() == Vec2(size.x + 2, size.y));
    // 바탕은 활성 "ComboButton"의 메뉴 테두리·여백이다.
    ComboButtonStyle combo = DefaultComboButtonStyle();
    combo.menuBorderPadding = {6, 6, 6, 6};
    REQUIRE(theme.core->Set<ComboButtonStyle>(ComboButtonStyleName, combo));
    REQUIRE(theme.bench.Frame());
    CHECK(decorator.Value()->GetPadding() == Vec4(6, 6, 6, 6));
}

TEST(UiFramework_ToolTipTextSizeFollowsTheme) {
    ThemeBench theme;
    REQUIRE(theme.Attach());
    Allocator& allocator = theme.bench.allocator;
    auto box = SharedPtr<EditableTextBox>::TryMake(allocator, allocator, theme.bench.shaper,
                                                   Platform{}, false);
    auto loose = SharedPtr<EditableTextBox>::TryMake(allocator, allocator, theme.bench.shaper,
                                                     Platform{}, false);
    REQUIRE(box && box.Value()->Initialize("", ThemeTestFontSize));
    REQUIRE(loose);
    REQUIRE(theme.bench.Make(box.Value()));
    CHECK(ToolTipTextSize(*box.Value()) == DefaultToolTipStyle().text.font.size);
    ToolTipStyle big = DefaultToolTipStyle();
    big.text.font.size = DefaultToolTipStyle().text.font.size + 5;
    REQUIRE(theme.core->Set<ToolTipStyle>(ToolTipStyleName, big));
    REQUIRE(theme.bench.Frame());
    CHECK(ToolTipTextSize(*box.Value()) == big.text.font.size);
    // 붙지 않은 요소는 기본 값이다.
    CHECK(ToolTipTextSize(*loose.Value()) == DefaultToolTipStyle().text.font.size);
}

TEST(UiFramework_ToolTipStyleFollowsThemeUnlessExplicit) {
    ThemeBench theme;
    REQUIRE(theme.Attach());
    Allocator& allocator = theme.bench.allocator;
    auto label = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto fixedLabel = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    auto tip = SharedPtr<ToolTip>::TryMake(allocator, allocator);
    auto fixed = SharedPtr<ToolTip>::TryMake(allocator, allocator);
    REQUIRE(label && fixedLabel && tip && fixed);
    Text text = Text::FromValue("Tip");
    REQUIRE(theme.bench.shaper->Shape(*label.Value(), text, ThemeTestFontSize));
    REQUIRE(theme.bench.shaper->Shape(*fixedLabel.Value(), text, ThemeTestFontSize));
    REQUIRE(tip.Value()->Construct({.text = label.Value()}));
    ToolTipStyle mine = DefaultToolTipStyle();
    mine.padding = {1, 1, 1, 1};
    REQUIRE(fixed.Value()->Construct({.text = fixedLabel.Value(), .style = &mine}));
    REQUIRE(theme.bench.Make(tip.Value()));
    REQUIRE(theme.bench.host->TryAddChild(fixed.Value()));
    REQUIRE(theme.bench.Frame());
    CHECK(tip.Value()->GetStyle() == DefaultToolTipStyle());
    // 스타일을 정하지 않은 툴팁은 활성 "ToolTip"을 따르고, 정한 툴팁은 그대로다.
    ToolTipStyle wide = DefaultToolTipStyle();
    wide.padding = {12, 6, 12, 6};
    REQUIRE(theme.core->Set<ToolTipStyle>(ToolTipStyleName, wide));
    REQUIRE(theme.bench.Frame());
    CHECK(tip.Value()->GetStyle() == wide);
    CHECK(tip.Value()->GetPadding() == Vec4(12, 6, 12, 6));
    CHECK(fixed.Value()->GetStyle() == mine);
}

TEST(UiFramework_ScrollBarPaddingFollowsThemeUnlessExplicit) {
    ThemeBench theme;
    REQUIRE(theme.Attach());
    Allocator& allocator = theme.bench.allocator;
    auto view = SharedPtr<ScrollView>::TryMake(allocator, allocator);
    auto body = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(view && body);
    body.Value()->SetDesiredSize({50, 400});
    view.Value()->SetScrollBarVisibility(ScrollBarVisibility::Always);
    REQUIRE(view.Value()->TryAddChild(body.Value()));
    REQUIRE(theme.bench.Make(view.Value()));
    // 막대 칸 = 두께 + 왼·오른 여백이라 내용 폭은 창 폭에서 그만큼 준다.
    const auto contentWidth = [&]() noexcept { return body.Value()->GetGeometry().size.x; };
    const float bar = EditorBasicsViewport.x - DefaultScrollBarStyle().thickness;
    CHECK(contentWidth() == bar - 2 * DefaultMetricValue(ScrollBarPaddingMetric));
    REQUIRE(theme.core->Set<float>(ScrollBarPaddingMetric.name, 5.0f));
    REQUIRE(theme.bench.Frame());
    CHECK(contentWidth() == bar - 10);
    // 명시 여백은 테마가 덮지 않고, 비우면 다시 테마 값이다.
    REQUIRE(view.Value()->SetScrollbarPadding(Vec4(1, 1, 1, 1)));
    REQUIRE(theme.core->Set<float>(ScrollBarPaddingMetric.name, 6.0f));
    REQUIRE(theme.bench.Frame());
    CHECK(contentWidth() == bar - 2);
    REQUIRE(view.Value()->SetScrollbarPadding({}));
    REQUIRE(theme.bench.Frame());
    CHECK(contentWidth() == bar - 12);
    CHECK(view.Value()->SetScrollbarPadding(Vec4(-1, 0, 0, 0)).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(UiFramework_ExpanderIndentFollowsThemeUnlessExplicit) {
    ThemeBench theme;
    REQUIRE(theme.Attach());
    Allocator& allocator = theme.bench.allocator;
    auto arrow = SharedPtr<ExpanderArrow>::TryMake(allocator, allocator);
    REQUIRE(arrow);
    REQUIRE(theme.bench.Make(arrow.Value()));
    CHECK(arrow.Value()->IndentAmount() == ExpanderDefaultIndent);
    REQUIRE(theme.core->Set<float>(ExpanderArrowIndentMetric.name, 14.0f));
    REQUIRE(theme.bench.Frame());
    CHECK(arrow.Value()->IndentAmount() == 14.0f);
    // 명시 값은 테마가 덮지 않고, 비우면 다시 테마 값이다.
    REQUIRE(arrow.Value()->SetIndentAmount(6.0f));
    REQUIRE(theme.core->Set<float>(ExpanderArrowIndentMetric.name, 16.0f));
    REQUIRE(theme.bench.Frame());
    CHECK(arrow.Value()->IndentAmount() == 6.0f);
    REQUIRE(arrow.Value()->SetIndentAmount({}));
    CHECK(arrow.Value()->IndentAmount() == 16.0f);
    CHECK(arrow.Value()->SetIndentAmount(-1.0f).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::ui
