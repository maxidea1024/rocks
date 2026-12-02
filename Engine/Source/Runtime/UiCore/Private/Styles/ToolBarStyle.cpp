#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/ToolBarStyle.h>

namespace rocks::ui {

namespace {

constexpr LinearColor TransparentColor{0.0f, 0.0f, 0.0f, 0.0f};

LinearColor SelectionColor() noexcept {
    return LinearColor::FromSRGB(Color::FromPackedRGBA(ToolBarSelectionRgba));
}

StyleBrush SelectionBrush(LinearColor color) noexcept {
    return StyleBrush::RoundedBox(color, ToolBarSelectionCornerRadius, TransparentColor, 0.0f);
}

StyleBrush ExpandBrush() noexcept {
    return StyleBrush::Svg(icons::Menu, {ToolBarWrapIconSize, ToolBarWrapIconSize},
                           ThemeSlot::Foreground);
}

} // namespace

const ToolBarStyle& DefaultToolBarStyle() noexcept {
    static const ToolBarStyle style = [] {
        ToolBarStyle bar;
        bar.background = StyleBrush::Color(ThemeSlot::Panel);
        bar.backgroundPadding = {0.0f, 4.0f, 0.0f, 4.0f};
        bar.comboButtonPadding = {4.0f, 0.0f, 4.0f, 0.0f};
        bar.buttonPadding = {2.0f, 0.0f, 2.0f, 0.0f};
        bar.checkBoxPadding = {4.0f, 0.0f, 4.0f, 0.0f};
        bar.separator = StyleBrush::Color(ThemeSlot::Background);
        bar.separatorPadding = {1.0f, 0.0f, 1.0f, 0.0f};
        bar.label = NormalTextStyle();
        bar.comboButton = DefaultComboButtonStyle();
        bar.blockPadding = {2.0f, 2.0f, 4.0f, 4.0f};
        bar.indentedBlockPadding = {18.0f, 2.0f, 4.0f, 4.0f};

        // "ToolBar.ToggleButton": 해제는 바탕 없음, 올림 선택 색, 눌림·체크는 눌림 선택 색, 체크 중
        // 누름은 선택 색(UE 2333–2341행).
        CheckBoxStyle toggle;
        toggle.type = CheckBoxType::ToggleButton;
        toggle.uncheckedImage = StyleBrush::None();
        toggle.uncheckedPressedImage = SelectionBrush(ToolBarSelectionPressedColor);
        toggle.uncheckedHoveredImage = SelectionBrush(SelectionColor());
        toggle.checkedImage = SelectionBrush(ToolBarSelectionPressedColor);
        toggle.checkedHoveredImage = SelectionBrush(ToolBarSelectionPressedColor);
        toggle.checkedPressedImage = SelectionBrush(SelectionColor());
        bar.toggleButton = toggle;

        // 버튼: 바탕 없음, 눌림 눌림 선택 색, 올림 선택 색, 여백 (2, 2, 2, 2)/(2, 3, 2, 1), 전경
        // 상속 (UE 2345–2354행).
        ButtonStyle button;
        button.normal = StyleBrush::None();
        button.pressed = SelectionBrush(ToolBarSelectionPressedColor);
        button.hovered = SelectionBrush(SelectionColor());
        button.disabled = StyleBrush::None();
        button.normalPadding = {2.0f, 2.0f, 2.0f, 2.0f};
        button.pressedPadding = {2.0f, 3.0f, 2.0f, 1.0f};
        button.normalForeground = ColorRef{ColorSource::Foreground};
        button.pressedForeground = ColorRef{ColorSource::Foreground};
        button.hoveredForeground = ColorRef{ColorSource::Foreground};
        button.disabledForeground = ColorRef{ColorSource::Foreground};
        bar.button = button;
        bar.iconSize = ToolBarIconSize;

        bar.wrapButton.includeSeparator = false;
        bar.wrapButton.expandBrush = ExpandBrush();
        return bar;
    }();
    return style;
}

const ToolBarStyle& DefaultSlimToolBarStyle() noexcept {
    static const ToolBarStyle style = [] {
        ToolBarStyle bar;
        bar.background = StyleBrush::Color(ThemeSlot::Panel);
        bar.backgroundPadding = {4.0f, 6.0f, 4.0f, 6.0f};
        bar.comboButtonPadding = {};
        bar.buttonPadding = {4.0f, 0.0f, 4.0f, 0.0f};
        bar.checkBoxPadding = {8.0f, 0.0f, 8.0f, 0.0f};
        bar.separator = StyleBrush::Color(ThemeSlot::Recessed);
        bar.separatorPadding = {4.0f, -5.0f, 4.0f, -5.0f};
        bar.label = NormalTextStyle();
        bar.labelPadding = {4.0f, 0.0f, 0.0f, 0.0f};

        // 콤보: SimpleComboButton + 아래 화살표 여백 (1, 0, 2, 0)(UE 2377–2378행).
        bar.comboButton = DefaultSimpleComboButtonStyle();
        bar.comboButton.downArrowPadding = {1.0f, 0.0f, 2.0f, 0.0f};

        // 버튼: SimpleButton + 전경 Foreground/ForegroundHover, 여백 (8, 4, 8, 4)/(8, 5, 8, 3)(UE
        // 2367–2374행).
        ButtonStyle button = SimpleButtonStyle();
        button.normalForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
        button.pressedForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
        button.hoveredForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
        button.disabledForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
        button.normalPadding = {8.0f, 4.0f, 8.0f, 4.0f};
        button.pressedPadding = {8.0f, 5.0f, 8.0f, 3.0f};
        bar.button = button;

        // 토글: ToggleButtonCheckbox + 여백 (8, 4, 8, 4)(UE 2416–2417행).
        bar.toggleButton = DefaultToggleButtonCheckBoxStyle();
        bar.toggleButton.padding = {8.0f, 4.0f, 8.0f, 4.0f};
        bar.iconSize = SlimToolBarIconSize;

        // 넘침 버튼: 여백 (0, -6, -4, -6), 구분선 여백 0, 단색 콤보(UE 2393–2412행).
        bar.wrapButton.padding = {0.0f, -6.0f, -4.0f, -6.0f};
        bar.wrapButton.separatorPadding = Vec4{};
        ComboButtonStyle wrapCombo = bar.comboButton;
        wrapCombo.contentPadding = {4.0f, 0.0f, 0.0f, 0.0f};
        wrapCombo.downArrowPadding = {4.0f, 0.0f, 0.0f, 0.0f};
        ButtonStyle wrapButton;
        wrapButton.normal = StyleBrush::Color(ThemeSlot::Dropdown);
        wrapButton.hovered = StyleBrush::Color(ThemeSlot::Hover);
        wrapButton.pressed = StyleBrush::Color(ThemeSlot::Header);
        wrapButton.normalForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
        wrapButton.hoveredForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
        wrapButton.pressedForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
        wrapButton.disabledForeground = ColorRef::FromTheme(ThemeSlot::Hover2);
        wrapButton.normalPadding = {6.0f, 4.0f, 6.0f, 4.0f};
        wrapButton.pressedPadding = {6.0f, 4.0f, 6.0f, 4.0f};
        wrapCombo.button = wrapButton;
        bar.wrapButton.comboButton = wrapCombo;
        bar.wrapButton.expandBrush = ExpandBrush();
        return bar;
    }();
    return style;
}

} // namespace rocks::ui
