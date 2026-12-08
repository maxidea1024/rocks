#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/SectionHeader.h>
#include <UiFramework/Popups/DragDecorator.h>
#include <UiFramework/Popups/TextEntryPopup.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextLabel.h>

#include "BasicsBench.h"

// 팝업·표시 부품 테마 시험이다(Docs/Design/UiToolkit 42.7절 UWS2b): 머리글 내용 여백, 글자 입력
// 팝업 판 여백·레이블 뒤 간격, 끌기 장식 아이콘 칸·바탕("ComboButton" 메뉴 테두리), 툴팁 글자
// 크기(활성 "ToolTip"). 활성 집합에 값을 넣으면 다음 프레임에 따르고 없으면 기본 값이다.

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
    const float width = decorator.Value()->GetDesiredSize().x;
    // 아이콘 칸은 네 변 같은 여백이라 +2면 폭 +4다.
    REQUIRE(theme.core->Set<float>(DragDecoratorIconGapMetric.name,
                                   DefaultMetricValue(DragDecoratorIconGapMetric) + 2));
    REQUIRE(theme.bench.Frame());
    CHECK(decorator.Value()->GetDesiredSize().x == width + 4);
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

} // namespace rocks::ui
