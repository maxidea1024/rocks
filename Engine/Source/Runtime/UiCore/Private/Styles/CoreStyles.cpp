#include <UiCore/Styles/CoreStyles.h>

#include "CoreStyleBuilders.h"
#include <UiCore/Styles/CoreIcons.h>

// Element 스타일 형식과 UE 5.8 에디터 핵심 스타일 기본값이다(Docs/Design/UiToolkit 9.1절 UW3b,
// 14장). RB(채움, 반경, 외곽선, 두께)는 UE FSlateRoundedBoxBrush다. 여백·반경은 단계
// (StyleMetrics — 42장)로 만든다: detail::Make*Style(metrics)가 만들고 Default*Style()은 기본
// 단계로 한 번 만든 값이다. CoreStyles.h 상수는 기본 단계에서의 값(UE 값)이다.
namespace rocks::ui {

namespace {

// 눌림 여백이다 — 내용이 ButtonPressOffset만큼 내려간다(UE PressedButtonMargins 등은 보통 여백의
// 위 +1·아래 -1 — CoreStyle.cpp 54–59행).
Vec4 PressedPadding(Vec4 normal) noexcept {
    return {normal.x, normal.y + ButtonPressOffset, normal.z, normal.w - ButtonPressOffset};
}

// 네 변이 같은 여백이다.
Vec4 Uniform(float value) noexcept {
    return {value, value, value, value};
}

} // namespace

namespace detail {

ButtonStyle MakeButtonStyle(const StyleMetrics& metrics) noexcept {
    // 색은 UE "Button"(StarshipCoreStyle.cpp 1460–1470행 — Secondary·Hover·Header, 비활성
    // Dropdown)이고, 모양은 외곽선 없는 둥근 상자다(Docs/Design/UiToolkit 42.8절). 가로 여백은
    // large 단계다.
    const float radius = metrics.radius.control * ButtonCornerScale;
    const Vec4 padding{metrics.spacing.large, ButtonPadding.y, metrics.spacing.large,
                       ButtonPadding.w};
    return ButtonStyle{StyleBrush::RoundedBox(ThemeSlot::Secondary, radius),
                       StyleBrush::RoundedBox(ThemeSlot::Hover, radius),
                       StyleBrush::RoundedBox(ThemeSlot::Header, radius),
                       StyleBrush::RoundedBox(ThemeSlot::Dropdown, radius),
                       padding,
                       PressedPadding(padding),
                       ColorRef::FromTheme(ThemeSlot::ForegroundHover),
                       ColorRef::FromTheme(ThemeSlot::ForegroundHover),
                       ColorRef::FromTheme(ThemeSlot::ForegroundHover),
                       ColorRef::FromTheme(ThemeSlot::Foreground)};
}

ButtonStyle MakePrimaryButtonStyle(const StyleMetrics& metrics) noexcept {
    // 1445–1455행: Primary·PrimaryHover·PrimaryPress로 채우고 나머지는 Button과 같다.
    const float radius = metrics.radius.control * ButtonCornerScale;
    ButtonStyle primary = MakeButtonStyle(metrics);
    primary.normal = StyleBrush::RoundedBox(ThemeSlot::Primary, radius);
    primary.hovered = StyleBrush::RoundedBox(ThemeSlot::PrimaryHover, radius);
    primary.pressed = StyleBrush::RoundedBox(ThemeSlot::PrimaryPress, radius);
    return primary;
}

ButtonStyle MakeSimpleButtonStyle(const StyleMetrics& metrics) noexcept {
    // 1475–1495행: 보통·비활성 없음, 올림·눌림 RB(Dropdown, 4), 전경 Foreground·ForegroundHover,
    // 여백 (2,1,2,1)·(2,2,2,0).
    const float radius = metrics.radius.control;
    const Vec4 padding{metrics.spacing.xxSmall, metrics.spacing.hairline, metrics.spacing.xxSmall,
                       metrics.spacing.hairline};
    return ButtonStyle{StyleBrush::None(),
                       StyleBrush::RoundedBox(ThemeSlot::Dropdown, radius),
                       StyleBrush::RoundedBox(ThemeSlot::Dropdown, radius),
                       StyleBrush::None(),
                       padding,
                       PressedPadding(padding),
                       ColorRef::FromTheme(ThemeSlot::Foreground),
                       ColorRef::FromTheme(ThemeSlot::ForegroundHover),
                       ColorRef::FromTheme(ThemeSlot::ForegroundHover),
                       ColorRef::FromTheme(ThemeSlot::Foreground)};
}

ButtonStyle MakeSimpleLabelButtonStyle(const StyleMetrics& metrics) noexcept {
    ButtonStyle simple = MakeSimpleButtonStyle(metrics);
    simple.normalPadding = {metrics.spacing.medium, metrics.spacing.hairline,
                            metrics.spacing.medium, metrics.spacing.hairline};
    simple.pressedPadding = PressedPadding(simple.normalPadding);
    return simple;
}

ButtonStyle MakePrimaryIconButtonStyle(const StyleMetrics& metrics) noexcept {
    ButtonStyle primary = MakePrimaryButtonStyle(metrics);
    primary.normalPadding = {metrics.spacing.large, IconButtonPadding.y, metrics.spacing.large,
                             IconButtonPadding.w};
    primary.pressedPadding = PressedPadding(primary.normalPadding);
    return primary;
}

CheckBoxStyle MakeCheckBoxStyle(const StyleMetrics& metrics) noexcept {
    const float radius = metrics.radius.medium;
    const ColorRef hover = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    CheckBoxStyle check;
    check.background = StyleBrush::RoundedBox(ThemeSlot::Input, radius, ThemeSlot::Secondary,
                                              CheckBoxOutlineThickness);
    check.backgroundHovered = StyleBrush::RoundedBox(ThemeSlot::Input, radius, ThemeSlot::Hover,
                                                     CheckBoxOutlineThickness);
    check.backgroundPressed = check.backgroundHovered;
    // 표시는 SVG 16x16 Check·Indeterminate를 Primary·PrimaryHover·PrimaryPress로 tint한다
    // (1667-1691행).
    check.checkedImage = StyleBrush::Svg(icons::Check, icons::Icon16, ThemeSlot::Primary);
    check.checkedHoveredImage =
        StyleBrush::Svg(icons::Check, icons::Icon16, ThemeSlot::PrimaryHover);
    check.checkedPressedImage =
        StyleBrush::Svg(icons::Check, icons::Icon16, ThemeSlot::PrimaryPress);
    check.undeterminedImage =
        StyleBrush::Svg(icons::Indeterminate, icons::Icon16, ThemeSlot::Primary);
    check.undeterminedHoveredImage =
        StyleBrush::Svg(icons::Indeterminate, icons::Icon16, ThemeSlot::PrimaryHover);
    check.undeterminedPressedImage =
        StyleBrush::Svg(icons::Indeterminate, icons::Icon16, ThemeSlot::PrimaryPress);
    check.foreground = hover;
    check.hoveredForeground = hover;
    check.pressedForeground = hover;
    check.checkedForeground = hover;
    check.checkedHoveredForeground = hover;
    check.checkedPressedForeground = hover;
    check.undeterminedForeground = hover;
    // 상자와 글자 사이 간격(UE FCheckBoxStyle 기본 (2, 0, 0, 0))은 xxSmall이다.
    check.padding = {metrics.spacing.xxSmall, 0.0f, 0.0f, 0.0f};
    return check;
}

DockTabStyle MakeDockTabStyle(const StyleMetrics& metrics) noexcept {
    // 1876–1899행. HoveredBrush는 Panel을 80% 불투명도로(주석 "Panel + 20% Black") 쓴다.
    constexpr float HoveredTabOpacity = 0.8f;
    // 탭 여백 (4, 3, 10, 4) 중 오른쪽 10은 단계 밖 UE 값이다(닫기 단추 자리).
    constexpr float TabTrailingPadding = 10.0f;
    const float radius = metrics.radius.control;
    DockTabStyle tab;
    tab.foreground = StyleBrush::RoundedBox(ThemeSlot::Panel, radius);
    tab.foreground.cornerRadii = {radius, radius, 0, 0};
    tab.hovered = tab.foreground;
    tab.hovered.opacity = HoveredTabOpacity;
    // UE TabFlashColor = SelectionColor(Primary)로 물들인 ColorOverlayTabBrush(사각형)다.
    tab.flash = StyleBrush::Color(ThemeSlot::Primary);
    tab.contentArea = StyleBrush::Color(ThemeSlot::Panel);
    tab.tabWell = StyleBrush::Color(ThemeSlot::Background);
    tab.tabPadding = {metrics.spacing.small, metrics.spacing.xSmall, TabTrailingPadding,
                      metrics.spacing.small};
    tab.verticalPaddingScale = DockTabVerticalPaddingScale;
    // UE SetOverlapWidth(-2.0f) — 음수 겹침은 탭 사이 간격이다.
    tab.tabGap = metrics.spacing.xxSmall;
    // UE FDockTabStyle 기본값이다.
    tab.iconBorderPadding = 1.0f;
    tab.maxTabSize = PanelTabMaxSize;
    tab.normalForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    tab.hoveredForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    tab.foregroundForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    tab.activeForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    tab.currentIndicator = ColorRef::FromTheme(ThemeSlot::Primary);
    return tab;
}

DockTabStyle MakeMajorDockTabStyle(const StyleMetrics& metrics) noexcept {
    // 1902–1923행. 패널 탭과 다른 값만 바꾼다.
    DockTabStyle tab = MakeDockTabStyle(metrics);
    tab.contentArea = StyleBrush::Color(ThemeSlot::Background);
    tab.tabPadding.y = metrics.spacing.small;
    tab.iconBorderPadding = metrics.spacing.small;
    tab.maxTabSize = MajorTabMaxSize;
    tab.hoveredForeground = ColorRef::FromTheme(ThemeSlot::White);
    tab.foregroundForeground = ColorRef::FromTheme(ThemeSlot::White);
    tab.activeForeground = ColorRef::FromTheme(ThemeSlot::White);
    return tab;
}

} // namespace detail

const ButtonStyle& DefaultButtonStyle() noexcept {
    static const ButtonStyle style = detail::MakeButtonStyle(DefaultStyleMetrics());
    return style;
}

const ButtonStyle& PrimaryButtonStyle() noexcept {
    static const ButtonStyle style = detail::MakePrimaryButtonStyle(DefaultStyleMetrics());
    return style;
}

const ButtonStyle& SimpleButtonStyle() noexcept {
    static const ButtonStyle style = detail::MakeSimpleButtonStyle(DefaultStyleMetrics());
    return style;
}

const ButtonStyle& SimpleLabelButtonStyle() noexcept {
    static const ButtonStyle style = detail::MakeSimpleLabelButtonStyle(DefaultStyleMetrics());
    return style;
}

const ButtonStyle& PrimaryIconButtonStyle() noexcept {
    static const ButtonStyle style = detail::MakePrimaryIconButtonStyle(DefaultStyleMetrics());
    return style;
}

const CheckBoxStyle& DefaultCheckBoxStyle() noexcept {
    static const CheckBoxStyle style = detail::MakeCheckBoxStyle(DefaultStyleMetrics());
    return style;
}

const DockTabStyle& DefaultDockTabStyle() noexcept {
    static const DockTabStyle style = detail::MakeDockTabStyle(DefaultStyleMetrics());
    return style;
}

const DockTabStyle& DefaultMajorDockTabStyle() noexcept {
    static const DockTabStyle style = detail::MakeMajorDockTabStyle(DefaultStyleMetrics());
    return style;
}

const ButtonStyle& NoBorderButtonStyle() noexcept {
    static const ButtonStyle style = [] {
        ButtonStyle noBorder;
        noBorder.normalForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
        noBorder.hoveredForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
        noBorder.pressedForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
        return noBorder;
    }();
    return style;
}

const SliderStyle& DefaultSliderStyle() noexcept {
    constexpr float BarRadius = 2.0f;
    static const SliderStyle style = [] {
        SliderStyle slider;
        slider.bar = StyleBrush::RoundedBox(ThemeSlot::Input, BarRadius, ThemeSlot::Input,
                                            ControlOutlineThickness);
        slider.barHovered = slider.bar;
        slider.barDisabled = StyleBrush::RoundedBox(ThemeSlot::Input, BarRadius,
                                                    ThemeSlot::Recessed, ControlOutlineThickness);
        slider.thumb = StyleBrush::Pill(ThemeSlot::Foreground);
        slider.thumbHovered = StyleBrush::Pill(ThemeSlot::ForegroundHover);
        slider.thumbDisabled = slider.thumb;
        return slider;
    }();
    return style;
}

const ProgressBarStyle& DefaultProgressBarStyle() noexcept {
    static const ProgressBarStyle style{StyleBrush::Color(ThemeSlot::Foldout),
                                        StyleBrush::Color(ThemeSlot::PrimaryHover),
                                        StyleBrush::Color(ThemeSlot::PrimaryHover)};
    return style;
}

const ProgressBarStyle& RoundedProgressBarStyle() noexcept {
    static const ProgressBarStyle style{StyleBrush::Pill(ThemeSlot::Foldout),
                                        StyleBrush::Pill(ThemeSlot::PrimaryHover),
                                        StyleBrush::Pill(ThemeSlot::PrimaryHover)};
    return style;
}

const EditableTextStyle& DefaultEditableTextStyle() noexcept {
    static const EditableTextStyle style{
        NormalTextStyle(), ColorRef::FromTheme(ThemeSlot::Highlight),
        ColorRef::FromTheme(ThemeSlot::White), ColorRef{ColorSource::Foreground}, 0.35f};
    return style;
}

namespace {

// 상태별 전경색을 한 번에 정한다(보통만 따로).
void SetForegrounds(CheckBoxStyle& style, ColorRef normal, ColorRef others) noexcept {
    style.foreground = normal;
    style.hoveredForeground = others;
    style.pressedForeground = others;
    style.checkedForeground = others;
    style.checkedHoveredForeground = others;
    style.checkedPressedForeground = others;
    style.undeterminedForeground = others;
}

// 토글 버튼 여백(UE ToggleButtonMargins (16, 2))이다.
Vec4 ToggleButtonPadding(const StyleMetrics& metrics) noexcept {
    return {metrics.spacing.xLarge, metrics.spacing.xxSmall, metrics.spacing.xLarge,
            metrics.spacing.xxSmall};
}

} // namespace

namespace detail {

CheckBoxStyle MakeToggleButtonCheckBoxStyle(const StyleMetrics& metrics) noexcept {
    const float radius = metrics.radius.control;
    CheckBoxStyle toggle;
    toggle.type = CheckBoxType::ToggleButton;
    toggle.checkedImage = StyleBrush::RoundedBox(ThemeSlot::Primary, radius);
    toggle.checkedHoveredImage = StyleBrush::RoundedBox(ThemeSlot::PrimaryHover, radius);
    toggle.checkedPressedImage = StyleBrush::RoundedBox(ThemeSlot::Dropdown, radius);
    toggle.uncheckedImage = StyleBrush::None();
    toggle.uncheckedHoveredImage = StyleBrush::RoundedBox(ThemeSlot::Dropdown, radius);
    toggle.uncheckedPressedImage = toggle.uncheckedHoveredImage;
    SetForegrounds(toggle, ColorRef::FromTheme(ThemeSlot::Foreground),
                   ColorRef::FromTheme(ThemeSlot::ForegroundHover));
    // UE 토글은 미정 전경을 정하지 않는다(UseForeground).
    toggle.undeterminedForeground = ColorRef{ColorSource::Foreground};
    toggle.padding = ToggleButtonPadding(metrics);
    return toggle;
}

CheckBoxStyle MakeBasicFilterButtonStyle(const StyleMetrics& metrics) noexcept {
    const float radius = metrics.radius.control;
    const float outline = metrics.spacing.hairline;
    CheckBoxStyle button = MakeToggleButtonCheckBoxStyle(metrics);
    button.uncheckedImage =
        StyleBrush::RoundedBox(ThemeSlot::Header, radius, ThemeSlot::Input, outline);
    button.uncheckedHoveredImage =
        StyleBrush::RoundedBox(ThemeSlot::Hover, radius, ThemeSlot::Input, outline);
    button.uncheckedPressedImage = button.uncheckedHoveredImage;
    button.checkedImage =
        StyleBrush::RoundedBox(ThemeSlot::Primary, radius, ThemeSlot::Input, outline);
    button.checkedHoveredImage =
        StyleBrush::RoundedBox(ThemeSlot::PrimaryHover, radius, ThemeSlot::Input, outline);
    button.checkedPressedImage = button.checkedHoveredImage;
    button.padding = {metrics.spacing.xLarge, metrics.spacing.small, metrics.spacing.xLarge,
                      metrics.spacing.small};
    return button;
}

CheckBoxStyle MakeToggleButtonCheckBoxAltStyle(const StyleMetrics& metrics) noexcept {
    const float radius = metrics.radius.control;
    CheckBoxStyle toggle;
    toggle.type = CheckBoxType::ToggleButton;
    toggle.checkedImage = StyleBrush::RoundedBox(ThemeSlot::Input, radius);
    toggle.checkedHoveredImage = StyleBrush::RoundedBox(ThemeSlot::Hover, radius);
    toggle.checkedPressedImage = toggle.checkedImage;
    toggle.uncheckedImage = StyleBrush::None();
    toggle.uncheckedHoveredImage = toggle.checkedHoveredImage;
    toggle.uncheckedPressedImage = toggle.checkedImage;
    const ColorRef hover = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    toggle.foreground = ColorRef::FromTheme(ThemeSlot::Foreground);
    toggle.hoveredForeground = hover;
    toggle.pressedForeground = hover;
    toggle.checkedForeground = ColorRef::FromTheme(ThemeSlot::White);
    toggle.checkedHoveredForeground = ColorRef::FromTheme(ThemeSlot::White);
    // UE Alt는 체크 눌림·미정 전경을 정하지 않는다(UseForeground).
    toggle.checkedPressedForeground = ColorRef{ColorSource::Foreground};
    toggle.undeterminedForeground = ColorRef{ColorSource::Foreground};
    toggle.padding = ToggleButtonPadding(metrics);
    return toggle;
}

CheckBoxStyle MakeRadioButtonStyle(const StyleMetrics& metrics) noexcept {
    CheckBoxStyle radio;
    radio.type = CheckBoxType::CheckBox;
    radio.uncheckedImage = StyleBrush::Svg(icons::RadioOff, icons::Icon16, ThemeSlot::Dropdown);
    radio.uncheckedHoveredImage = StyleBrush::Svg(icons::RadioOff, icons::Icon16, ThemeSlot::Hover);
    radio.uncheckedPressedImage = radio.uncheckedImage;
    radio.checkedImage = StyleBrush::Svg(icons::RadioOn, icons::Icon16, ThemeSlot::Primary);
    radio.checkedHoveredImage =
        StyleBrush::Svg(icons::RadioOn, icons::Icon16, ThemeSlot::PrimaryHover);
    radio.checkedPressedImage = radio.checkedImage;
    radio.undeterminedImage = StyleBrush::Svg(icons::RadioOff, icons::Icon16, ThemeSlot::White25);
    radio.undeterminedHoveredImage =
        StyleBrush::Svg(icons::RadioOff, icons::Icon16, ThemeSlot::ForegroundHover);
    radio.undeterminedPressedImage = radio.undeterminedHoveredImage;
    const ColorRef white = ColorRef::FromTheme(ThemeSlot::White);
    SetForegrounds(radio, white, white);
    radio.boxSize = RadioButtonBoxSize;
    radio.padding = Uniform(metrics.spacing.small);
    return radio;
}

ComboButtonStyle MakeComboButtonStyle(const StyleMetrics& metrics) noexcept {
    const float radius = metrics.radius.control;
    const ColorRef foreground = ColorRef::FromTheme(ThemeSlot::Foreground);
    const ColorRef hover = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    ComboButtonStyle combo;
    ButtonStyle& button = combo.button;
    button.normal = StyleBrush::RoundedBox(ThemeSlot::Input, radius, ThemeSlot::InputOutline,
                                           ComboOutlineThickness);
    button.hovered =
        StyleBrush::RoundedBox(ThemeSlot::Input, radius, ThemeSlot::Hover, ComboOutlineThickness);
    button.pressed = button.hovered;
    button.disabled = StyleBrush::RoundedBox(ThemeSlot::Dropdown, radius,
                                             ThemeSlot::DropdownOutline, ComboOutlineThickness);
    button.normalForeground = foreground;
    button.hoveredForeground = hover;
    button.pressedForeground = hover;
    button.disabledForeground = hover;
    // UE ComboButtonMargin (8, 1)·눌림 (8, 2, 8, 0).
    button.normalPadding = {metrics.spacing.medium, metrics.spacing.hairline,
                            metrics.spacing.medium, metrics.spacing.hairline};
    button.pressedPadding = PressedPadding(button.normalPadding);
    combo.contentPadding = {};
    // 흰 이미지에 전경색을 곱해 그린다(UE ForegroundArrowImage UseForeground).
    combo.downArrow = StyleBrush::Svg(icons::WideChevronDown, icons::Icon16, ThemeSlot::White);
    combo.menuBorder =
        StyleBrush::RoundedBox(ThemeSlot::Dropdown, 0.0f, ThemeSlot::DropdownOutline, 1.0f);
    combo.menuBorderPadding = {};
    return combo;
}

ComboButtonStyle MakeSimpleComboButtonStyle(const StyleMetrics& metrics) noexcept {
    // 글자와 화살표가 있으므로 여백은 글자가 있는 단순 버튼과 같다(44.4.5절).
    ComboButtonStyle combo = MakeComboButtonStyle(metrics);
    combo.button = MakeSimpleLabelButtonStyle(metrics);
    return combo;
}

ComboBoxStyle MakeComboBoxStyle(const StyleMetrics& metrics) noexcept {
    // UE "ComboBox" 행 여백 (8, 3).
    ComboBoxStyle combo;
    combo.comboButton = MakeComboButtonStyle(metrics);
    combo.contentPadding = {};
    combo.menuRowPadding = {metrics.spacing.medium, metrics.spacing.xSmall, metrics.spacing.medium,
                            metrics.spacing.xSmall};
    return combo;
}

ComboBoxStyle MakeSimpleComboBoxStyle(const StyleMetrics& metrics) noexcept {
    // UE "SimpleComboBox" 행 여백 (8, 2).
    ComboBoxStyle combo;
    combo.comboButton = MakeSimpleComboButtonStyle(metrics);
    combo.contentPadding = {};
    combo.menuRowPadding = {metrics.spacing.medium, metrics.spacing.xxSmall, metrics.spacing.medium,
                            metrics.spacing.xxSmall};
    return combo;
}

} // namespace detail

const CheckBoxStyle& DefaultToggleButtonCheckBoxStyle() noexcept {
    static const CheckBoxStyle style = detail::MakeToggleButtonCheckBoxStyle(DefaultStyleMetrics());
    return style;
}

const CheckBoxStyle& DefaultBasicFilterButtonStyle() noexcept {
    static const CheckBoxStyle style = detail::MakeBasicFilterButtonStyle(DefaultStyleMetrics());
    return style;
}

const CheckBoxStyle& DefaultToggleButtonCheckBoxAltStyle() noexcept {
    static const CheckBoxStyle style =
        detail::MakeToggleButtonCheckBoxAltStyle(DefaultStyleMetrics());
    return style;
}

const CheckBoxStyle& DefaultRadioButtonStyle() noexcept {
    static const CheckBoxStyle style = detail::MakeRadioButtonStyle(DefaultStyleMetrics());
    return style;
}

const ComboButtonStyle& DefaultComboButtonStyle() noexcept {
    static const ComboButtonStyle style = detail::MakeComboButtonStyle(DefaultStyleMetrics());
    return style;
}

const ComboButtonStyle& DefaultSimpleComboButtonStyle() noexcept {
    static const ComboButtonStyle style = detail::MakeSimpleComboButtonStyle(DefaultStyleMetrics());
    return style;
}

const ComboBoxStyle& DefaultComboBoxStyle() noexcept {
    static const ComboBoxStyle style = detail::MakeComboBoxStyle(DefaultStyleMetrics());
    return style;
}

const ComboBoxStyle& DefaultSimpleComboBoxStyle() noexcept {
    static const ComboBoxStyle style = detail::MakeSimpleComboBoxStyle(DefaultStyleMetrics());
    return style;
}

namespace detail {

CheckBoxStyle MakeTransparentCheckBoxStyle(const StyleMetrics& metrics) noexcept {
    CheckBoxStyle toggle;
    toggle.type = CheckBoxType::ToggleButton;
    SetForegrounds(toggle, ColorRef::FromTheme(ThemeSlot::Foreground),
                   ColorRef::FromTheme(ThemeSlot::ForegroundHover));
    toggle.undeterminedForeground = ColorRef{ColorSource::Foreground};
    // UE "TransparentCheckBox"는 여백을 정하지 않아 FCheckBoxStyle 기본 (2, 0, 0, 0)이다.
    toggle.padding = {metrics.spacing.xxSmall, 0.0f, 0.0f, 0.0f};
    return toggle;
}

} // namespace detail

const CheckBoxStyle& DefaultTransparentCheckBoxStyle() noexcept {
    static const CheckBoxStyle style = detail::MakeTransparentCheckBoxStyle(DefaultStyleMetrics());
    return style;
}

namespace {

// 숫자 칸 채움 brush다(UE FSlateRoundedBoxBrush(색, 4, Transparent, 1) — 투명 외곽선 띠가 채움을
// 1 px 안으로 줄여, InsetPadding 1과 함께 바탕 테두리에서 띄운다).
StyleBrush SpinFillBrush(ThemeSlot fill, float radius) noexcept {
    StyleBrush brush = StyleBrush::RoundedBox(fill, radius);
    brush.outlineColor = ColorRef::Specified({0, 0, 0, 0});
    brush.outlineWidth = ComboOutlineThickness;
    return brush;
}

} // namespace

namespace detail {

SpinBoxStyle MakeSpinBoxStyle(const StyleMetrics& metrics) noexcept {
    // 글자 여백 (7, 2.5)는 단계 밖 UE 값, 안쪽 여백 1은 투명 외곽선 띠와 맞춘 모양 값이다.
    const float radius = metrics.radius.control;
    SpinBoxStyle spin;
    spin.background = StyleBrush::RoundedBox(ThemeSlot::Input, radius, ThemeSlot::InputOutline,
                                             ComboOutlineThickness);
    spin.hoveredBackground =
        StyleBrush::RoundedBox(ThemeSlot::Input, radius, ThemeSlot::Hover, ComboOutlineThickness);
    spin.activeBackground =
        StyleBrush::RoundedBox(ThemeSlot::Input, radius, ThemeSlot::Primary, ComboOutlineThickness);
    // 채움은 투명 1 px 외곽선의 둥근 상자다(UE FLinearColor::Transparent, 1 — 24.5절).
    spin.activeFill = SpinFillBrush(ThemeSlot::Primary, radius);
    spin.hoveredFill = SpinFillBrush(ThemeSlot::Hover, radius);
    spin.inactiveFill = SpinFillBrush(ThemeSlot::Dropdown, radius);
    spin.arrowsImage = StyleBrush::None();
    spin.foreground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    spin.textPadding = SpinBoxTextPadding;
    spin.insetPadding = SpinBoxInsetPadding;
    // UE SSpinBox ContentPadding (2, 1) — xxSmall·hairline.
    spin.contentPadding = {metrics.spacing.xxSmall, metrics.spacing.hairline,
                           metrics.spacing.xxSmall, metrics.spacing.hairline};
    return spin;
}

ColorPickerStyle MakeColorPickerStyle(const StyleMetrics& metrics) noexcept {
    const float radius = metrics.radius.control;
    const ColorRef transparent = ColorRef::Specified({0, 0, 0, 0});
    // 채움이 투명한 테두리 상자다.
    const auto border = [&transparent, radius](ThemeSlot outline) noexcept {
        StyleBrush brush =
            StyleBrush::RoundedBox(ThemeSlot::Input, radius, outline, ColorPickerOutlineThickness);
        brush.fill = transparent;
        return brush;
    };
    ColorPickerStyle picker;
    picker.background = StyleBrush::Color(ThemeSlot::Panel);
    picker.inputBorder = border(ThemeSlot::InputOutline);
    picker.inputBorderActive = border(ThemeSlot::Primary);
    picker.inputBorderHovered = border(ThemeSlot::Hover);
    picker.multipleValuesBackground = StyleBrush::RoundedBox(ThemeSlot::Input, radius);
    picker.recessedBackground = StyleBrush::RoundedBox(ThemeSlot::Recessed, metrics.radius.large);
    picker.previewButtonOverlay =
        StyleBrush::RoundedBox(ColorPreviewOverlay, radius, LinearColor{0, 0, 0, 0}, 0.0f);
    picker.addButton = border(ThemeSlot::DropdownOutline);
    picker.addButtonHovered = border(ThemeSlot::Hover2);
    picker.deleteButton = StyleBrush::None();
    picker.deleteButtonHovered = border(ThemeSlot::DropdownOutline);
    picker.themesComboButton = StyleBrush::RoundedBox(ThemeSlot::Dropdown, radius, ThemeSlot::Input,
                                                      ColorPickerOutlineThickness);
    picker.hexModeButton = StyleBrush::RoundedBox(ThemeSlot::Panel, radius, ThemeSlot::Panel,
                                                  ColorPickerOutlineThickness);
    // 선택자 원의 반경은 지름의 반이다(모양 값).
    picker.selector = StyleBrush::RoundedBox(ThemeSlot::White, ColorPickerSelectorSize.x * 0.5f,
                                             ThemeSlot::Black, ColorPickerOutlineThickness);
    picker.selectorSize = ColorPickerSelectorSize;
    picker.sliderSelector = StyleBrush::Color(ThemeSlot::White);
    SpinBoxStyle spin = MakeSpinBoxStyle(metrics);
    const StyleBrush input = StyleBrush::RoundedBox(ThemeSlot::Input, radius);
    spin.background = input;
    spin.hoveredBackground = input;
    spin.activeBackground = input;
    spin.activeFill = StyleBrush::None();
    spin.hoveredFill = StyleBrush::None();
    spin.inactiveFill = StyleBrush::None();
    picker.sliderSpinBox = spin;
    // 배치 여백(42.7절 UWS4a): 16 xLarge, 8 medium, 2 xxSmall, 반경 4 control. 20·10은 단계 밖 UE
    // 값이다.
    picker.padding = metrics.spacing.xLarge;
    picker.rowGap = metrics.spacing.xLarge;
    picker.columnGap = ColorPickerColumnGap;
    picker.previewGap = metrics.spacing.xxSmall;
    picker.itemGap = metrics.spacing.medium;
    picker.toolButtonGap = ColorPickerToolButtonGap;
    picker.sliderGap = metrics.spacing.medium;
    picker.inlineGap = metrics.spacing.medium;
    picker.themePadding = metrics.spacing.medium;
    picker.sliderLabelGap = metrics.spacing.medium;
    picker.previewRadius = radius;
    picker.sliderBarRadius = radius;
    // 정해진 색 격자·콤보(42.7절 UWS4b1): 8 medium, 4 small, 반경 2 radius.small. 6은 단계 밖
    // 값이다.
    picker.palettePadding = metrics.spacing.medium;
    picker.paletteSwatchGap = metrics.spacing.small;
    picker.paletteHeaderGap = metrics.spacing.small;
    picker.paletteSectionGap = ColorPaletteSectionGap;
    picker.paletteComboGap = ColorPaletteComboGap;
    picker.paletteSwatchRadius = metrics.radius.small;
    // 테마 막대·작은 단추(42.7절 UWS4b2): 2 xxSmall, 3 xSmall, 4 small, 반경 4 control. 6·2.5는
    // 단계 밖 값이다.
    const float small = metrics.spacing.small;
    const float xxSmall = metrics.spacing.xxSmall;
    picker.themeSwatchGap = xxSmall;
    picker.themeSwatchRadius = radius;
    picker.themeAddButtonPadding = small;
    picker.themeComboPadding = {ColorThemeComboLeadingPadding, small, small, small};
    picker.themeToolTipPadding = xxSmall;
    picker.themeToolTipLinePadding = metrics.spacing.xSmall;
    picker.pickerButtonPadding = xxSmall;
    picker.pickerButtonRadius = radius;
    picker.eyeDropperPadding = {xxSmall, EyeDropperVerticalPadding, xxSmall,
                                EyeDropperVerticalPadding};
    return picker;
}

ChartStyle MakeChartStyle(const StyleMetrics& metrics) noexcept {
    // 4 small, 8 medium, 2 xxSmall. 바깥 칸·범례 사이 10·판독 가로 6은 단계 밖 값이다.
    ChartStyle chart;
    chart.axisLabelGap = metrics.spacing.small;
    chart.legendSwatchGap = metrics.spacing.small;
    chart.readoutPadding = {ChartReadoutPaddingX, metrics.spacing.small, ChartReadoutPaddingX,
                            metrics.spacing.small};
    chart.readoutGap = metrics.spacing.medium;
    chart.flameTextIndent = metrics.spacing.xxSmall;
    return chart;
}

SpinBoxStyle MakeDarkNumericEntrySpinBoxStyle(const StyleMetrics& metrics) noexcept {
    const float radius = metrics.radius.control;
    SpinBoxStyle spin = MakeSpinBoxStyle(metrics);
    spin.activeBackground = StyleBrush::None();
    spin.activeFill = SpinFillBrush(ThemeSlot::Hover, radius);
    spin.hoveredFill = StyleBrush::None();
    spin.inactiveFill = SpinFillBrush(ThemeSlot::Secondary, radius);
    spin.textPadding = {};
    spin.insetPadding = {};
    return spin;
}

TableRowStyle MakeTableRowStyle() noexcept {
    TableRowStyle row;
    row.evenRow = StyleBrush::Color(ThemeSlot::Recessed);
    row.evenRowHovered = StyleBrush::Color(ThemeSlot::SelectHover);
    row.oddRow = row.evenRow;
    row.oddRowHovered = row.evenRowHovered;
    row.active = StyleBrush::Color(ThemeSlot::Select);
    row.activeHovered = row.active;
    row.inactive = StyleBrush::Color(ThemeSlot::SelectInactive);
    row.inactiveHovered = row.inactive;
    row.highlighted = StyleBrush::Color(ThemeSlot::SelectParent);
    row.selectorFocused = StyleBrush::None();
    row.text = ColorRef::FromTheme(ThemeSlot::Foreground);
    row.selectedText = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    return row;
}

TableRowStyle MakeAlternatingTableRowStyle() noexcept {
    TableRowStyle row = MakeTableRowStyle();
    row.oddRow = StyleBrush::Color(ThemeSlot::Background);
    return row;
}

TableRowStyle MakeSimpleTableRowStyle() noexcept {
    TableRowStyle row = MakeTableRowStyle();
    row.evenRow = StyleBrush::None();
    row.oddRow = StyleBrush::None();
    row.selectedText = ColorRef::FromTheme(ThemeSlot::ForegroundInverted);
    return row;
}

TableRowStyle MakeComboBoxRowStyle(const StyleMetrics& metrics) noexcept {
    const float radius = metrics.radius.control;
    TableRowStyle row;
    const StyleBrush primary = StyleBrush::Color(ThemeSlot::Primary);
    row.evenRow = StyleBrush::None();
    row.evenRowHovered = primary;
    row.oddRow = StyleBrush::None();
    row.oddRowHovered = primary;
    row.active = StyleBrush::None();
    row.activeHovered = primary;
    row.inactive = StyleBrush::None();
    row.inactiveHovered = primary;
    row.highlighted = primary;
    // 투명 채움에 Select 외곽선이다(UE FSlateRoundedBoxBrush(Transparent, 4, Select, 1)).
    row.selectorFocused =
        StyleBrush::RoundedBox(ThemeSlot::Select, radius, ThemeSlot::Select, ComboOutlineThickness);
    row.selectorFocused.fill = ColorRef::Specified({0.0f, 0.0f, 0.0f, 0.0f});
    row.text = ColorRef::FromTheme(ThemeSlot::White);
    row.selectedText = ColorRef::FromTheme(ThemeSlot::White);
    return row;
}

EditableTextBoxStyle MakeEditableTextBoxStyle(const StyleMetrics& metrics) noexcept {
    // UE Padding (8, 3, 8, 4) — medium·xSmall·medium·small.
    const float radius = metrics.radius.control;
    EditableTextBoxStyle box;
    box.normal = StyleBrush::RoundedBox(ThemeSlot::Input, radius, ThemeSlot::InputOutline,
                                        ControlOutlineThickness);
    box.hovered =
        StyleBrush::RoundedBox(ThemeSlot::Input, radius, ThemeSlot::Hover, ControlOutlineThickness);
    box.focused = StyleBrush::RoundedBox(ThemeSlot::Input, radius, ThemeSlot::Primary,
                                         ControlOutlineThickness);
    box.readOnly = StyleBrush::RoundedBox(ThemeSlot::Header, radius, ThemeSlot::InputOutline,
                                          ControlOutlineThickness);
    box.padding = {metrics.spacing.medium, metrics.spacing.xSmall, metrics.spacing.medium,
                   metrics.spacing.small};
    box.foreground = ColorRef{ColorSource::Foreground};
    box.focusedForeground = ColorRef::FromTheme(ThemeSlot::White);
    box.readOnlyForeground = ColorRef{ColorSource::Foreground};
    box.text = DefaultEditableTextStyle();
    box.errorMarker = StyleBrush::RoundedBox(ThemeSlot::Error, radius);
    box.errorText = NormalTextStyle();
    return box;
}

// 외곽선이 있는 알약 모양이다.
static StyleBrush PillOutline(ThemeSlot fill, ThemeSlot outline) noexcept {
    StyleBrush brush = StyleBrush::RoundedBox(fill, 0.0f, outline, ControlOutlineThickness);
    brush.rounding = BrushRounding::HalfHeight;
    return brush;
}

SearchBoxStyle MakeSearchBoxStyle(const StyleMetrics& metrics) noexcept {
    SearchBoxStyle search;
    search.textBox = MakeEditableTextBoxStyle(metrics);
    // 네 상태 모두 높이의 절반이 반경인 알약 모양이다(UE는 반경을 주지 않은
    // FSlateRoundedBoxBrush다 — StarshipCoreStyle 1383–1389행).
    search.textBox.normal = PillOutline(ThemeSlot::Input, ThemeSlot::Secondary);
    search.textBox.hovered = PillOutline(ThemeSlot::Input, ThemeSlot::Hover);
    search.textBox.focused = PillOutline(ThemeSlot::Input, ThemeSlot::Primary);
    search.textBox.readOnly = PillOutline(ThemeSlot::Header, ThemeSlot::InputOutline);
    // UE StarshipCoreStyle 1397행 SetImagePadding(4, 0, 0, 0).
    search.imagePadding = {metrics.spacing.small, 0.0f, 0.0f, 0.0f};
    return search;
}

ButtonStyle MakeBreadcrumbButtonStyle(const StyleMetrics& metrics) noexcept {
    const float radius = metrics.radius.control;
    ButtonStyle button;
    button.normal = StyleBrush::None();
    button.hovered = StyleBrush::RoundedBox(
        LinearColor::FromSRGB(Color::FromPackedRGBA(BreadcrumbSelectionRgba)), radius,
        LinearColor{0, 0, 0, 0}, 0.0f);
    button.pressed =
        StyleBrush::RoundedBox(BreadcrumbPressedColor, radius, LinearColor{0, 0, 0, 0}, 0.0f);
    button.disabled = StyleBrush::None();
    return button;
}

} // namespace detail

const SpinBoxStyle& DefaultSpinBoxStyle() noexcept {
    static const SpinBoxStyle style = detail::MakeSpinBoxStyle(DefaultStyleMetrics());
    return style;
}

const ColorPickerStyle& DefaultColorPickerStyle() noexcept {
    static const ColorPickerStyle style = detail::MakeColorPickerStyle(DefaultStyleMetrics());
    return style;
}

const ChartStyle& DefaultChartStyle() noexcept {
    static const ChartStyle style = detail::MakeChartStyle(DefaultStyleMetrics());
    return style;
}

const SpinBoxStyle& DefaultDarkNumericEntrySpinBoxStyle() noexcept {
    static const SpinBoxStyle style =
        detail::MakeDarkNumericEntrySpinBoxStyle(DefaultStyleMetrics());
    return style;
}

const TableRowStyle& DefaultTableRowStyle() noexcept {
    static const TableRowStyle style = detail::MakeTableRowStyle();
    return style;
}

const TableRowStyle& DefaultAlternatingTableRowStyle() noexcept {
    static const TableRowStyle style = detail::MakeAlternatingTableRowStyle();
    return style;
}

const TableRowStyle& DefaultSimpleTableRowStyle() noexcept {
    static const TableRowStyle style = detail::MakeSimpleTableRowStyle();
    return style;
}

const TableRowStyle& DefaultComboBoxRowStyle() noexcept {
    static const TableRowStyle style = detail::MakeComboBoxRowStyle(DefaultStyleMetrics());
    return style;
}

const EditableTextBoxStyle& DefaultEditableTextBoxStyle() noexcept {
    static const EditableTextBoxStyle style =
        detail::MakeEditableTextBoxStyle(DefaultStyleMetrics());
    return style;
}

const SearchBoxStyle& DefaultSearchBoxStyle() noexcept {
    static const SearchBoxStyle style = detail::MakeSearchBoxStyle(DefaultStyleMetrics());
    return style;
}

const ButtonStyle& DefaultBreadcrumbButtonStyle() noexcept {
    static const ButtonStyle style = detail::MakeBreadcrumbButtonStyle(DefaultStyleMetrics());
    return style;
}

const SplitterStyle& DefaultSplitterStyle() noexcept {
    // UE StarshipCoreStyle 651–654행.
    static const SplitterStyle style{StyleBrush::Color(ThemeSlot::Background),
                                     StyleBrush::Color(ThemeSlot::Secondary)};
    return style;
}

namespace detail {

HeaderRowStyle MakeHeaderRowStyle(const StyleMetrics& metrics) noexcept {
    // 칸 가로 여백 4·정렬 화살표 앞 4는 small이다. 행 높이·구분선 두께·화살표 크기는 모양 값이다.
    HeaderRowStyle header;
    header.background = StyleBrush::Color(ThemeSlot::Recessed);
    header.column = StyleBrush::Color(ThemeSlot::Header);
    header.columnHovered = StyleBrush::Color(ThemeSlot::Dropdown);
    header.sortAscending = icons::SortUp;
    header.sortDescending = icons::SortDown;
    header.sortIconGap = metrics.spacing.small;
    header.splitter = {StyleBrush::Color(ThemeSlot::Recessed),
                       StyleBrush::Color(ThemeSlot::Recessed), HeaderColumnBoundarySize,
                       HeaderColumnHitSize};
    header.separator = StyleBrush::Color(ThemeSlot::Recessed);
    header.contentPadding = metrics.spacing.small;
    header.foreground = ColorRef::FromTheme(ThemeSlot::Foreground);
    return header;
}

} // namespace detail

const HeaderRowStyle& DefaultHeaderRowStyle() noexcept {
    static const HeaderRowStyle style = detail::MakeHeaderRowStyle(DefaultStyleMetrics());
    return style;
}

const SplitterStyle& DefaultSplitterPanelStyle() noexcept {
    // UE StarshipCoreStyle 655–658행 — 올림은 FColor(96, 96, 96)(sRGB 바이트).
    static const SplitterStyle style{
        StyleBrush::Color(ThemeSlot::Panel),
        StyleBrush::Color(LinearColor::FromSRGB(Color(
            SplitterPanelHighlightByte, SplitterPanelHighlightByte, SplitterPanelHighlightByte)))};
    return style;
}

const HyperlinkStyle& DefaultHyperlinkStyle() noexcept {
    // 버튼은 바탕 없음·여백 0·전경 상속(UE "Hyperlink" UnderlineStyle — ButtonStyle 기본값과 같다).
    static const HyperlinkStyle style{};
    return style;
}

namespace {

// 제목·단축키·설명 툴팁 값이다. 제목은 굵은 Normal, 설명은 툴팁 글꼴, 단축키는 표지 위 흰 굵은
// 글자다. 단축키 여백 (4, 2)는 small·xxSmall이고 제목과의 간격 9·설명 줄 간격 5는 단계 밖 UE
// 값이다.
void AddToolTipParts(ToolTipStyle& tip, const StyleMetrics& metrics, ColorRef title,
                     ColorRef description) noexcept {
    tip.title = {{Typeface::Bold, NormalFontSize}, title};
    tip.description = {{Typeface::Regular, ToolTipFontSize}, description};
    tip.shortcut = {{Typeface::Bold, ToolTipShortcutFontSize},
                    ColorRef::FromTheme(ThemeSlot::White)};
    tip.shortcutBackground = StyleBrush::RoundedBox(ThemeSlot::Hover2, metrics.radius.control);
    tip.shortcutPadding = {metrics.spacing.small, metrics.spacing.xxSmall, metrics.spacing.small,
                           metrics.spacing.xxSmall};
    tip.shortcutGap = ToolTipShortcutGap;
    tip.lineGap = ToolTipLineGap;
}

} // namespace

namespace detail {

ScrollBarStyle MakeScrollBarStyle(const StyleMetrics& metrics) noexcept {
    const float radius = metrics.radius.control;
    return ScrollBarStyle{StyleBrush::None(), StyleBrush::RoundedBox(ThemeSlot::Hover, radius),
                          StyleBrush::RoundedBox(ThemeSlot::Hover2, radius),
                          StyleBrush::RoundedBox(ThemeSlot::Hover2, radius)};
}

ExpandableAreaStyle MakeExpandableAreaStyle(const StyleMetrics& metrics) noexcept {
    // 머리 여백 (4, 2)는 small·xxSmall, 화살표 뒤 3은 xSmall이다. 본문 여백 1은 테두리와 맞춘 모양
    // 값이라 단계로 두지 않는다.
    ExpandableAreaStyle area;
    area.headerPadding = {metrics.spacing.small, metrics.spacing.xxSmall, metrics.spacing.small,
                          metrics.spacing.xxSmall};
    area.arrowGap = metrics.spacing.xSmall;
    area.border = StyleBrush::RoundedBox(ThemeSlot::Panel, metrics.radius.control);
    return area;
}

NoticeBoxStyle MakeNoticeBoxStyle(const StyleMetrics& metrics) noexcept {
    NoticeBoxStyle notice;
    notice.padding = metrics.spacing.xLarge;
    notice.iconGap = metrics.spacing.xLarge;
    notice.cornerRadius = metrics.radius.control;
    return notice;
}

DropTargetStyle MakeDropTargetStyle(const StyleMetrics& metrics) noexcept {
    // 색은 UE SDropTarget의 AccentBlue·Error, 불투명도·외곽선 두께는 Rocks가 정한 값이다(UE는
    // WideDash 이미지와 DropTarget.Background brush를 쓴다).
    DropTargetStyle drop;
    const Vec4 radii = Uniform(metrics.radius.control);
    drop.candidate.cornerRadii = radii;
    drop.active.cornerRadii = radii;
    drop.rejected.cornerRadii = radii;
    return drop;
}

OutputLogStyle MakeOutputLogStyle(const StyleMetrics& metrics) noexcept {
    OutputLogStyle log;
    log.background = StyleBrush::RoundedBox(ThemeSlot::Recessed, metrics.radius.control);
    log.outerPadding = metrics.spacing.xSmall;
    log.barGap = metrics.spacing.small;
    log.filterLabelGap = metrics.spacing.xxSmall;
    return log;
}

MarkdownStyle MakeMarkdownStyle(const StyleMetrics& metrics) noexcept {
    // 블록 사이 8·제목 위 12·항목 사이 4·제목 선 간격 4·코드 여백 8·인용 들여쓰기 12·셀 세로 4가
    // 단계다. 표지 간격 6·셀 가로 6은 단계 밖 값(GitHub 모양)이다.
    MarkdownStyle markdown;
    markdown.blockSpacing = metrics.spacing.medium;
    markdown.headingSpacing = metrics.spacing.large;
    markdown.itemSpacing = metrics.spacing.small;
    markdown.headingRule = metrics.spacing.small;
    markdown.codePadding = metrics.spacing.medium;
    markdown.quoteIndent = metrics.spacing.large;
    markdown.cellPadding.y = metrics.spacing.small;
    markdown.cellPadding.w = metrics.spacing.small;
    return markdown;
}

ToolTipStyle MakeToolTipStyle(const StyleMetrics& metrics) noexcept {
    ToolTipStyle tip;
    tip.background = StyleBrush::RoundedBox(ThemeSlot::Dropdown, metrics.radius.control,
                                            ThemeSlot::DropdownOutline, ControlOutlineThickness);
    tip.padding = Uniform(metrics.spacing.medium);
    tip.text = {{Typeface::Regular, ToolTipFontSize}, {ColorSource::Foreground}};
    tip.wrapWidth = ToolTipWrapWidth;
    AddToolTipParts(tip, metrics, ColorRef::FromTheme(ThemeSlot::ForegroundHover),
                    ColorRef::FromTheme(ThemeSlot::Foreground));
    return tip;
}

MenuStyle MakeMenuStyle(const StyleMetrics& metrics) noexcept {
    // 단계 밖 UE 값: 패널 위아래 8, 항목 칸 오른쪽 5, 아이콘·라벨 오른쪽 6, 체크 칸 오른쪽 10,
    // 구분선· 묶음 제목 세로 6, 단축키 앞 25, 하위 메뉴 앞 7. 스크롤 막대 반경 2는 폭 4의 반(모양
    // 값)이다.
    const StyleSpacing& space = metrics.spacing;
    MenuStyle menu;
    menu.background = StyleBrush::Color(ThemeSlot::Dropdown);
    menu.outline = StyleBrush::RoundedBox(ThemeSlot::Dropdown, 0.0f, ThemeSlot::DropdownOutline,
                                          ControlOutlineThickness);
    menu.outline.fill = ColorRef::Specified({0, 0, 0, 0});
    menu.panelPadding = MenuPanelPadding;
    // 항목 버튼은 바탕 없이 올림·눌림만 각진 Primary 단색이다(UE "Menu.Button").
    menu.row = NoBorderButtonStyle();
    menu.row.hovered = StyleBrush::Color(ThemeSlot::Primary);
    menu.row.pressed = menu.row.hovered;
    menu.row.normalPadding = {0.0f, space.xxSmall, 0.0f, space.xxSmall};
    menu.row.pressedPadding = PressedPadding(menu.row.normalPadding);
    menu.rowPadding = {space.large, space.hairline, MenuRowPadding.z, space.hairline};
    menu.iconSize = MenuIconSize;
    menu.iconPadding = {space.xxSmall, 0.0f, MenuIconPadding.z, 0.0f};
    menu.checkPadding = MenuCheckPadding;
    menu.labelPadding = {space.xxSmall, 0.0f, MenuLabelPadding.z, 0.0f};
    menu.keybindingGap = MenuKeybindingGap;
    menu.keybindingPadding = {space.xLarge, 0.0f, space.small, 0.0f};
    menu.subMenuGap = MenuSubMenuGap;
    menu.subMenuIconSize = MenuSubMenuIconSize;
    menu.separator = StyleBrush::Color(ThemeSlot::White25);
    menu.separatorThickness = MenuSeparatorThickness;
    menu.separatorPadding = {space.large, MenuSeparatorPadding.y, space.large,
                             MenuSeparatorPadding.w};
    menu.label = NormalTextStyle();
    menu.description = {{Typeface::Regular, SmallFontSize}, {ColorSource::SubduedForeground}};
    menu.descriptionPadding = MenuDescriptionPadding;
    menu.keybinding = {{Typeface::Regular, SmallFontSize}, {ColorSource::SubduedForeground}};
    menu.heading = {{Typeface::Bold, MenuHeadingFontSize, MenuHeadingLetterSpacing},
                    ColorRef::FromTheme(ThemeSlot::White25)};
    menu.headingPadding = {space.large, MenuHeadingPadding.y, space.large, MenuHeadingPadding.w};
    menu.checkIcon = icons::MenuCheck;
    menu.checkSize = MenuCheckSize;
    menu.checkBox = StyleBrush::RoundedBox(ThemeSlot::Panel, MenuCheckBoxCornerRadius,
                                           ThemeSlot::Hover, CheckBoxOutlineThickness);
    menu.checkBoxSize = MenuCheckBoxSize;
    menu.checkBoxIcon = icons::Check;
    menu.checkGap = MenuCheckGap;
    menu.subMenuIcon = icons::ChevronRight;
    menu.radioOff = StyleBrush::Pill(ThemeSlot::Input);
    menu.radioPressed = StyleBrush::Pill(ThemeSlot::Hover2);
    menu.radioOn = StyleBrush::Pill(ThemeSlot::White);
    menu.radioSize = MenuRadioSize;
    menu.scrollThumb = StyleBrush::RoundedBox(ThemeSlot::Hover2, MenuScrollThumbRadius);
    menu.scrollThumbWidth = MenuScrollThumbWidth;
    return menu;
}

MenuBarStyle MakeMenuBarStyle(const StyleMetrics& metrics) noexcept {
    // 버튼 여백 (12, 4)는 large·small이다.
    MenuBarStyle bar;
    // UE "WindowMenuBar.Button" = Menu.Button에 올림 Hover, 전경 Foreground·올림
    // ForegroundHover.
    bar.button = NoBorderButtonStyle();
    bar.button.hovered = StyleBrush::Color(ThemeSlot::Hover);
    bar.button.normalForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    bar.button.hoveredForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    bar.button.pressedForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    bar.button.normalPadding = {metrics.spacing.large, metrics.spacing.small, metrics.spacing.large,
                                metrics.spacing.small};
    bar.button.pressedPadding = bar.button.normalPadding;
    bar.openBrush = StyleBrush::Color(ThemeSlot::Primary);
    bar.label = NormalTextStyle();
    return bar;
}

WindowStyle MakeWindowStyle(const StyleMetrics& metrics) noexcept {
    // 단계: 틀 반경 2(small), 틀 여백 3(xSmall), 내용 여백 (4, 2, 4, 4), 아이콘 여백 (8, 4), 제목
    // 세로 2. 제목 가로 5는 단계 밖 UE 값, 외곽선 안쪽 2는 틀 두께와 맞춘 모양 값이다.
    const StyleSpacing& space = metrics.spacing;
    WindowStyle window;
    // 창 버튼은 바탕 없음, 올림만 반투명 바탕이다. 아이콘 색은 전경 Foreground·올림
    // ForegroundHover다(UE 버튼 이미지 tint).
    window.controlButton.hovered = StyleBrush::Color(ThemeSlot::White);
    window.controlButton.hovered.fill = ColorRef::Specified(WindowButtonHoverFill);
    window.controlButton.pressed = window.controlButton.hovered;
    window.controlButton.normalForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    window.controlButton.hoveredForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    window.controlButton.pressedForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    window.controlButton.disabledForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    window.closeButton = window.controlButton;
    window.closeButton.hovered.fill = ColorRef::Specified(WindowCloseHoverFill);
    window.closeButton.pressed = window.closeButton.hovered;
    window.minimizeIcon = icons::WindowMinimize;
    window.maximizeIcon = icons::WindowMaximize;
    window.restoreIcon = icons::WindowRestore;
    window.closeIcon = icons::WindowClose;
    window.exitFullscreenIcon = icons::WindowExitFullscreen;
    window.buttonSize = WindowButtonSize;
    window.title = NormalTextStyle();
    window.titlePadding = {WindowTitlePadding.x, space.xxSmall, WindowTitlePadding.z,
                           space.xxSmall};
    window.appIcon = icons::RocksLogo;
    window.appIconSize = WindowAppIconSize;
    window.appIconPadding = {space.medium, space.small, space.medium, space.small};
    window.largeAppIconSize = WindowLargeAppIconSize;
    window.largeAppIconPadding = WindowLargeAppIconPadding;
    window.largeIconBarHeight = WindowLargeIconBarHeight;
    window.background = StyleBrush::Color(ThemeSlot::Recessed);
    window.border = StyleBrush::RoundedBox(ThemeSlot::Recessed, metrics.radius.small,
                                           ThemeSlot::WindowBorder, WindowBorderThickness);
    window.outline = StyleBrush::RoundedBox(ThemeSlot::Recessed, metrics.radius.small,
                                            ThemeSlot::InputOutline, ControlOutlineThickness);
    window.outlineInset = WindowOutlineInset;
    window.borderPadding = Uniform(space.xSmall);
    return window;
}

} // namespace detail

const ExpandableAreaStyle& DefaultExpandableAreaStyle() noexcept {
    static const ExpandableAreaStyle style = detail::MakeExpandableAreaStyle(DefaultStyleMetrics());
    return style;
}

const NoticeBoxStyle& DefaultNoticeBoxStyle() noexcept {
    static const NoticeBoxStyle style = detail::MakeNoticeBoxStyle(DefaultStyleMetrics());
    return style;
}

const DropTargetStyle& DefaultDropTargetStyle() noexcept {
    static const DropTargetStyle style = detail::MakeDropTargetStyle(DefaultStyleMetrics());
    return style;
}

const OutputLogStyle& DefaultOutputLogStyle() noexcept {
    static const OutputLogStyle style = detail::MakeOutputLogStyle(DefaultStyleMetrics());
    return style;
}

const ScrollBarStyle& DefaultScrollBarStyle() noexcept {
    static const ScrollBarStyle style = detail::MakeScrollBarStyle(DefaultStyleMetrics());
    return style;
}

const MarkdownStyle& DefaultMarkdownStyle() noexcept {
    static const MarkdownStyle style = detail::MakeMarkdownStyle(DefaultStyleMetrics());
    return style;
}

const ToolTipStyle& DefaultToolTipStyle() noexcept {
    static const ToolTipStyle style = detail::MakeToolTipStyle(DefaultStyleMetrics());
    return style;
}

const MenuStyle& DefaultMenuStyle() noexcept {
    static const MenuStyle style = detail::MakeMenuStyle(DefaultStyleMetrics());
    return style;
}

const MenuBarStyle& DefaultMenuBarStyle() noexcept {
    static const MenuBarStyle style = detail::MakeMenuBarStyle(DefaultStyleMetrics());
    return style;
}

const WindowStyle& DefaultWindowStyle() noexcept {
    static const WindowStyle style = detail::MakeWindowStyle(DefaultStyleMetrics());
    return style;
}

const ToolTipStyle& BareToolTipStyle() noexcept {
    static const ToolTipStyle style = [] {
        ToolTipStyle tip = DefaultToolTipStyle();
        tip.background = StyleBrush::None();
        tip.padding = {};
        return tip;
    }();
    return style;
}

const StyleBrush& FocusOutlineStyle() noexcept {
    static const StyleBrush style = [] {
        StyleBrush brush = StyleBrush::RoundedBox(ThemeSlot::Primary, FocusOutlineRadius,
                                                  ThemeSlot::Primary, ControlOutlineThickness);
        brush.fill = ColorRef::Specified({0, 0, 0, 0});
        return brush;
    }();
    return style;
}

const StyleBrush& FocusOutlineOnAccentStyle() noexcept {
    static const StyleBrush style = [] {
        StyleBrush brush = FocusOutlineStyle();
        brush.outlineColor = ColorRef::FromTheme(ThemeSlot::White);
        return brush;
    }();
    return style;
}

const TextStyle& NormalTextStyle() noexcept {
    static const TextStyle style{{Typeface::Regular, NormalFontSize}, {ColorSource::Foreground}};
    return style;
}

const TextStyle& ButtonTextStyle() noexcept {
    return NormalTextStyle();
}

const TextStyle& PrimaryButtonTextStyle() noexcept {
    static const TextStyle style{{Typeface::Bold, NormalFontSize}, {ColorSource::Foreground}};
    return style;
}

} // namespace rocks::ui
