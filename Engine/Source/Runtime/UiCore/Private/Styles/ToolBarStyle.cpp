#include "CoreStyleBuilders.h"

#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/ToolBarStyle.h>

namespace rocks::ui {

namespace {

constexpr LinearColor TransparentColor{0.0f, 0.0f, 0.0f, 0.0f};

LinearColor SelectionColor() noexcept {
    return LinearColor::FromSRGB(Color::FromPackedRGBA(ToolBarSelectionRgba));
}

StyleBrush SelectionBrush(LinearColor color, float radius) noexcept {
    return StyleBrush::RoundedBox(color, radius, TransparentColor, 0.0f);
}

StyleBrush ExpandBrush() noexcept {
    return StyleBrush::Svg(icons::Menu, {ToolBarWrapIconSize, ToolBarWrapIconSize},
                           ThemeSlot::Foreground);
}

// 눌림 여백이다(위 +1·아래 -1 — ButtonPressOffset).
Vec4 Pressed(Vec4 normal) noexcept {
    return {normal.x, normal.y + ButtonPressOffset, normal.z, normal.w - ButtonPressOffset};
}

// 가로만 있는 여백이다.
Vec4 Horizontal(float value) noexcept {
    return {value, 0.0f, value, 0.0f};
}

} // namespace

namespace detail {

ToolBarStyle MakeToolBarStyle(const StyleMetrics& metrics) noexcept {
    // UE "ToolBar"(StarshipCoreStyle.cpp 2314–2362행). 여백 1·2·4는 단계 hairline·xxSmall·small,
    // 선택 강조 반경 4는 radius.control(UE RoundedSelection_16x 9분할 4/16).
    const StyleSpacing& space = metrics.spacing;
    const float radius = metrics.radius.control;
    ToolBarStyle bar;
    bar.background = StyleBrush::Color(ThemeSlot::Panel);
    bar.backgroundPadding = {0.0f, space.small, 0.0f, space.small};
    bar.comboButtonPadding = Horizontal(space.small);
    bar.buttonPadding = Horizontal(space.xxSmall);
    bar.checkBoxPadding = Horizontal(space.small);
    bar.separator = StyleBrush::Color(ThemeSlot::Background);
    bar.separatorPadding = Horizontal(space.hairline);
    bar.label = NormalTextStyle();
    bar.comboButton = MakeComboButtonStyle(metrics);
    bar.blockPadding = {space.xxSmall, space.xxSmall, space.small, space.small};
    bar.indentedBlockPadding = {ToolBarIndentedBlockLeft, space.xxSmall, space.small, space.small};

    // "ToolBar.ToggleButton": 해제는 바탕 없음, 올림 선택 색, 눌림·체크는 눌림 선택 색, 체크 중
    // 누름은 선택 색(UE 2333–2341행).
    CheckBoxStyle toggle;
    toggle.type = CheckBoxType::ToggleButton;
    toggle.uncheckedImage = StyleBrush::None();
    toggle.uncheckedPressedImage = SelectionBrush(ToolBarSelectionPressedColor, radius);
    toggle.uncheckedHoveredImage = SelectionBrush(SelectionColor(), radius);
    toggle.checkedImage = SelectionBrush(ToolBarSelectionPressedColor, radius);
    toggle.checkedHoveredImage = SelectionBrush(ToolBarSelectionPressedColor, radius);
    toggle.checkedPressedImage = SelectionBrush(SelectionColor(), radius);
    bar.toggleButton = toggle;

    // 버튼: 바탕 없음, 눌림 눌림 선택 색, 올림 선택 색, 여백 (2, 2, 2, 2)/(2, 3, 2, 1), 전경 상속
    // (UE 2345–2354행).
    ButtonStyle button;
    button.normal = StyleBrush::None();
    button.pressed = SelectionBrush(ToolBarSelectionPressedColor, radius);
    button.hovered = SelectionBrush(SelectionColor(), radius);
    button.disabled = StyleBrush::None();
    button.normalPadding = {space.xxSmall, space.xxSmall, space.xxSmall, space.xxSmall};
    button.pressedPadding = Pressed(button.normalPadding);
    button.normalForeground = ColorRef{ColorSource::Foreground};
    button.pressedForeground = ColorRef{ColorSource::Foreground};
    button.hoveredForeground = ColorRef{ColorSource::Foreground};
    button.disabledForeground = ColorRef{ColorSource::Foreground};
    bar.button = button;
    bar.iconSize = ToolBarIconSize;

    bar.wrapButton.includeSeparator = false;
    bar.wrapButton.expandBrush = ExpandBrush();
    return bar;
}

ToolBarStyle MakeSlimToolBarStyle(const StyleMetrics& metrics) noexcept {
    // UE "SlimToolBar"(2364–2440행). 여백 1·2·4·8은 단계 hairline·xxSmall·small·medium.
    const StyleSpacing& space = metrics.spacing;
    ToolBarStyle bar;
    bar.background = StyleBrush::Color(ThemeSlot::Panel);
    bar.backgroundPadding = {space.small, SlimToolBarBackgroundPaddingY, space.small,
                             SlimToolBarBackgroundPaddingY};
    bar.comboButtonPadding = {};
    bar.buttonPadding = Horizontal(space.small);
    bar.checkBoxPadding = Horizontal(space.medium);
    bar.separator = StyleBrush::Color(ThemeSlot::Recessed);
    bar.separatorPadding = {space.small, SlimToolBarSeparatorPaddingY, space.small,
                            SlimToolBarSeparatorPaddingY};
    bar.label = NormalTextStyle();
    bar.labelPadding = {space.small, 0.0f, 0.0f, 0.0f};

    // 콤보: SimpleComboButton + 아래 화살표 여백 (1, 0, 2, 0)(UE 2377–2378행).
    bar.comboButton = MakeSimpleComboButtonStyle(metrics);
    bar.comboButton.downArrowPadding = {space.hairline, 0.0f, space.xxSmall, 0.0f};

    // 버튼: SimpleButton + 전경 Foreground/ForegroundHover, 여백 (8, 4, 8, 4)/(8, 5, 8, 3)(UE
    // 2367–2374행).
    ButtonStyle button = MakeSimpleButtonStyle(metrics);
    button.normalForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    button.pressedForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    button.hoveredForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    button.disabledForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    button.normalPadding = {space.medium, space.small, space.medium, space.small};
    button.pressedPadding = Pressed(button.normalPadding);
    bar.button = button;

    // 토글: ToggleButtonCheckbox + 여백 (8, 4, 8, 4)(UE 2416–2417행).
    bar.toggleButton = MakeToggleButtonCheckBoxStyle(metrics);
    bar.toggleButton.padding = {space.medium, space.small, space.medium, space.small};
    bar.iconSize = SlimToolBarIconSize;

    // 넘침 버튼: 여백 (0, -6, -4, -6), 구분선 여백 0, 단색 콤보(UE 2393–2412행).
    bar.wrapButton.padding = SlimToolBarWrapPadding;
    bar.wrapButton.separatorPadding = Vec4{};
    ComboButtonStyle wrapCombo = bar.comboButton;
    wrapCombo.contentPadding = {space.small, 0.0f, 0.0f, 0.0f};
    wrapCombo.downArrowPadding = {space.small, 0.0f, 0.0f, 0.0f};
    ButtonStyle wrapButton;
    wrapButton.normal = StyleBrush::Color(ThemeSlot::Dropdown);
    wrapButton.hovered = StyleBrush::Color(ThemeSlot::Hover);
    wrapButton.pressed = StyleBrush::Color(ThemeSlot::Header);
    wrapButton.normalForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    wrapButton.hoveredForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    wrapButton.pressedForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    wrapButton.disabledForeground = ColorRef::FromTheme(ThemeSlot::Hover2);
    wrapButton.normalPadding = {SlimToolBarWrapButtonPaddingX, space.small,
                                SlimToolBarWrapButtonPaddingX, space.small};
    wrapButton.pressedPadding = wrapButton.normalPadding;
    wrapCombo.button = wrapButton;
    bar.wrapButton.comboButton = wrapCombo;
    bar.wrapButton.expandBrush = ExpandBrush();
    return bar;
}

} // namespace detail

const ToolBarStyle& DefaultToolBarStyle() noexcept {
    static const ToolBarStyle style = detail::MakeToolBarStyle(DefaultStyleMetrics());
    return style;
}

const ToolBarStyle& DefaultSlimToolBarStyle() noexcept {
    static const ToolBarStyle style = detail::MakeSlimToolBarStyle(DefaultStyleMetrics());
    return style;
}

} // namespace rocks::ui
