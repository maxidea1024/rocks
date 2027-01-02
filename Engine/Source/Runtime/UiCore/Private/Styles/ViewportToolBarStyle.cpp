#include "CoreStyleBuilders.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiCore/ThemeColors.h>

namespace rocks::ui::detail {

namespace {

// 뷰포트 툴바 값이다(UE StarshipStyle.cpp 2619–2995행 SetupNewViewportToolbarStyles — 고정값이라
// 밀도 단계를 쓰지 않는다. Docs/Design/RocksStrata 44.4.7절).
constexpr float CornerRadius = 5.0f;
constexpr float IconSize = 16.0f;
constexpr float SeparatorThickness = 1.0f;
constexpr float WrapSeparatorThickness = 2.0f;
constexpr Vec4 BackgroundPadding{4.0f, 4.0f, 4.0f, 4.0f};
constexpr Vec4 ButtonContentPadding{6.0f, 4.0f, 6.0f, 4.0f};
constexpr Vec4 BlockPadding{4.0f, 0.0f, 4.0f, 0.0f};
constexpr Vec4 ArrowPadding{4.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 WrapPadding{4.0f, -4.0f, -4.0f, -4.0f};
constexpr float RaisedRightPadding = 16.0f;
constexpr float TransformRaisedRightPadding = 20.0f;
// 펼친 단추다(2735–2818행).
constexpr Vec4 RaisedContentPadding{4.0f, 4.0f, 4.0f, 4.0f};
constexpr Vec4 RaisedArrowPadding{2.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 RaisedBlockPadding{2.0f, 0.0f, 4.0f, 0.0f};
constexpr Vec4 RaisedSettingsPadding{2.0f, 0.0f, 2.0f, 0.0f};
constexpr Vec4 SettingsArrowPadding{1.0f, 0.0f, 1.0f, 0.0f};
constexpr Vec2 SettingsArrowSize{6.0f, 20.0f};
// 경고 바탕의 올림 배율과 누름 불투명도다(2860–2869행).
constexpr float WarningHoverScale = 1.5f;
constexpr float WarningPressedAlpha = 0.5f;

// 블록의 둥근 쪽이다(UE Start·End).
constexpr Vec4 AllCorners{CornerRadius, CornerRadius, CornerRadius, CornerRadius};
constexpr Vec4 StartCorners{CornerRadius, 0.0f, 0.0f, CornerRadius};
constexpr Vec4 EndCorners{0.0f, CornerRadius, CornerRadius, 0.0f};

StyleBrush Plate(ThemeSlot fill, Vec4 corners) noexcept {
    StyleBrush brush = StyleBrush::RoundedBox(fill, 0.0f);
    brush.cornerRadii = corners;
    return brush;
}

ButtonStyle PlateButton(Vec4 corners) noexcept {
    ButtonStyle button;
    button.normal = Plate(ThemeSlot::Dropdown, corners);
    button.hovered = Plate(ThemeSlot::Hover, corners);
    button.pressed = Plate(ThemeSlot::Header, corners);
    button.disabled = StyleBrush::None();
    button.normalForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHeader);
    button.hoveredForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    button.pressedForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    button.disabledForeground = ColorRef::FromTheme(ThemeSlot::Hover2);
    button.normalPadding = ButtonContentPadding;
    button.pressedPadding = ButtonContentPadding;
    return button;
}

// 막대 전체에 둥근 토글이다. 해제 상태의 올림 그림은 SlimToolBar의 것이 그대로 남는다(UE가 덮지
// 않는다).
CheckBoxStyle PlateToggle(const CheckBoxStyle& slim) noexcept {
    CheckBoxStyle toggle = slim;
    toggle.checkedImage = Plate(ThemeSlot::Dropdown, AllCorners);
    toggle.uncheckedImage = toggle.checkedImage;
    toggle.checkedHoveredImage = Plate(ThemeSlot::Hover, AllCorners);
    toggle.checkedPressedImage = Plate(ThemeSlot::Header, AllCorners);
    toggle.uncheckedPressedImage = toggle.checkedPressedImage;
    toggle.checkedForeground = ColorRef::FromTheme(ThemeSlot::AccentBlue);
    toggle.checkedHoveredForeground = toggle.checkedForeground;
    toggle.checkedPressedForeground = toggle.checkedForeground;
    toggle.padding = ButtonContentPadding;
    return toggle;
}

// 한쪽만 둥근 토글이다.
CheckBoxStyle SideToggle(const CheckBoxStyle& whole, Vec4 corners) noexcept {
    CheckBoxStyle toggle = whole;
    toggle.checkedImage = Plate(ThemeSlot::Dropdown, corners);
    toggle.uncheckedImage = toggle.checkedImage;
    toggle.checkedHoveredImage = Plate(ThemeSlot::Hover, corners);
    toggle.uncheckedHoveredImage = toggle.checkedHoveredImage;
    toggle.checkedPressedImage = Plate(ThemeSlot::Header, corners);
    toggle.uncheckedPressedImage = toggle.checkedPressedImage;
    return toggle;
}

ButtonStyle RaisedButton(ButtonStyle button) noexcept {
    button.normal = StyleBrush::None();
    button.normalForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    button.normalPadding = RaisedContentPadding;
    button.pressedPadding = RaisedContentPadding;
    return button;
}

CheckBoxStyle RaisedToggle(CheckBoxStyle toggle) noexcept {
    toggle.padding = RaisedContentPadding;
    toggle.foreground = ColorRef::FromTheme(ThemeSlot::Foreground);
    toggle.uncheckedImage = StyleBrush::None();
    toggle.checkedImage = StyleBrush::None();
    return toggle;
}

ToolBarStyle MakeBase(const StyleMetrics& metrics) noexcept {
    const ToolBarStyle slim = MakeSlimToolBarStyle(metrics);
    ToolBarStyle bar = slim;
    bar.iconSize = IconSize;
    bar.button = PlateButton(AllCorners);
    bar.toggleButton = PlateToggle(slim.toggleButton);
    bar.buttonPadding = BlockPadding;
    bar.comboButtonPadding = BlockPadding;
    bar.backgroundPadding = BackgroundPadding;
    // UE 콤보 블록은 콤보 스타일의 단추 대신 툴바의 단추 스타일을 쓴다(SToolBarComboButtonBlock
    // 253행) — 여백도 그것이다.
    bar.comboButton.button = bar.button;
    bar.comboButton.contentPadding = {};
    bar.comboButton.downArrow =
        StyleBrush::SvgForeground(icons::SmallChevronDown, icons::SmallChevronDownSize);
    bar.comboButton.downArrowPadding = ArrowPadding;
    bar.separator = StyleBrush::Color(ThemeSlot::Hover);
    bar.separatorThickness = SeparatorThickness;
    bar.separatorPadding = BlockPadding;
    bar.raisedChildrenRightPadding = RaisedRightPadding;

    // 앞 단추의 선택지를 여는 세로 말줄임이다(SlimToolBar 값 — StarshipCoreStyle.cpp 2433–2446행).
    ComboButtonStyle& settings = bar.settingsComboButton;
    settings.downArrow =
        StyleBrush::SvgForeground(icons::EllipsisVerticalNarrow, SettingsArrowSize);
    settings.downArrowPadding = SettingsArrowPadding;
    settings.button.normal = StyleBrush::None();
    settings.button.hovered = StyleBrush::None();
    settings.button.pressed = StyleBrush::None();
    settings.button.disabled = StyleBrush::None();
    settings.button.normalForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    settings.button.hoveredForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    settings.button.pressedForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    settings.button.disabledForeground = ColorRef::FromTheme(ThemeSlot::Foreground);

    // 넘침 단추는 막대 높이를 꽉 채운 단색 상자다(2698–2726행).
    ComboButtonStyle wrapCombo = bar.comboButton;
    ButtonStyle& wrapButton = wrapCombo.button;
    wrapButton.normal = StyleBrush::Color(ThemeSlot::Dropdown);
    wrapButton.hovered = StyleBrush::Color(ThemeSlot::Hover);
    wrapButton.pressed = StyleBrush::Color(ThemeSlot::Header);
    wrapButton.normalForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    bar.wrapButton.comboButton = wrapCombo;
    bar.wrapButton.padding = WrapPadding;
    bar.wrapButton.includeSeparator = true;
    bar.wrapButton.separatorBrush = slim.separator;
    bar.wrapButton.separatorThickness = WrapSeparatorThickness;
    bar.wrapButton.separatorPadding = Vec4{};

    bar.splitToggleButton = SideToggle(bar.toggleButton, StartCorners);
    ComboButtonStyle split = bar.comboButton;
    split.button = PlateButton(EndCorners);
    bar.splitComboButton = split;
    return bar;
}

ToolBarStyle MakeRaised(const ToolBarStyle& base) noexcept {
    ToolBarStyle bar = base;
    bar.button = RaisedButton(base.button);
    bar.toggleButton = RaisedToggle(base.toggleButton);
    bar.comboButton.button = bar.button;
    bar.comboButton.downArrowPadding = RaisedArrowPadding;
    bar.blockHovered = Plate(ThemeSlot::Dropdown, AllCorners);
    bar.buttonPadding = RaisedBlockPadding;
    bar.comboButtonPadding = RaisedBlockPadding;

    ButtonStyle& settings = bar.settingsComboButton.button;
    settings.normalPadding = RaisedSettingsPadding;
    settings.pressedPadding = RaisedSettingsPadding;
    settings.hovered = Plate(ThemeSlot::Hover, AllCorners);

    bar.splitToggleButton = RaisedToggle(SideToggle(base.toggleButton, StartCorners));
    ComboButtonStyle split = bar.comboButton;
    split.button = RaisedButton(PlateButton(EndCorners));
    bar.splitComboButton = split;
    return bar;
}

StyleBrush WarningPlate(LinearColor color) noexcept {
    return StyleBrush::RoundedBox(color, CornerRadius, color, 0.0f);
}

ToolBarStyle MakeWarningRaised(const ToolBarStyle& base) noexcept {
    ToolBarStyle bar = MakeRaised(base);
    // UE도 만들 때의 경고 색을 굳혀 쓴다(GetSpecifiedColor).
    const LinearColor color = DefaultThemeColors().Get(ThemeSlot::Warning);
    LinearColor hoveredColor = color;
    hoveredColor.r = math::Min(1.0f, color.r * WarningHoverScale);
    hoveredColor.g = math::Min(1.0f, color.g * WarningHoverScale);
    hoveredColor.b = math::Min(1.0f, color.b * WarningHoverScale);
    LinearColor pressedColor = color;
    pressedColor.a = WarningPressedAlpha;
    const StyleBrush normal = WarningPlate(color);
    const StyleBrush hovered = WarningPlate(hoveredColor);
    const StyleBrush pressed = WarningPlate(pressedColor);
    const ColorRef inverted = ColorRef::FromTheme(ThemeSlot::ForegroundInverted);

    CheckBoxStyle& toggle = bar.toggleButton;
    toggle.background = normal;
    toggle.backgroundHovered = hovered;
    toggle.uncheckedImage = normal;
    toggle.uncheckedHoveredImage = hovered;
    toggle.uncheckedPressedImage = pressed;
    toggle.checkedImage = normal;
    toggle.checkedHoveredImage = hovered;
    toggle.checkedPressedImage = pressed;
    toggle.foreground = inverted;
    toggle.hoveredForeground = inverted;
    toggle.undeterminedForeground = inverted;
    toggle.pressedForeground = inverted;

    ButtonStyle& button = bar.button;
    button.normal = normal;
    button.hovered = hovered;
    button.pressed = pressed;
    button.normalForeground = inverted;
    button.hoveredForeground = inverted;
    button.pressedForeground = inverted;
    return bar;
}

} // namespace

ToolBarStyle MakeViewportToolBarStyle(const StyleMetrics& metrics,
                                      ViewportToolBarKind kind) noexcept {
    ToolBarStyle base = MakeBase(metrics);
    switch (kind) {
    case ViewportToolBarKind::Normal:
        break;
    case ViewportToolBarKind::Raised:
        return MakeRaised(base);
    case ViewportToolBarKind::TransformTools:
        base.raisedChildrenRightPadding = TransformRaisedRightPadding;
        break;
    case ViewportToolBarKind::TransformToolsRaised: {
        ToolBarStyle raised = MakeRaised(base);
        raised.buttonPadding = {};
        raised.comboButtonPadding = {};
        return raised;
    }
    case ViewportToolBarKind::WarningRaised:
        return MakeWarningRaised(base);
    }

    return base;
}

} // namespace rocks::ui::detail
