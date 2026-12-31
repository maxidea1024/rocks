#include "CoreStyleBuilders.h"

#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>

namespace rocks::ui {

namespace detail {

namespace {

// 한쪽만 둥근 상자다(UE "SegmentedBox/left"·"SegmentedBox/right" 그림의 모양). 반경 차례는 왼쪽
// 위부터 시계 방향이다.
StyleBrush HalfBox(ThemeSlot fill, const Vec4& radii) noexcept {
    StyleBrush brush = StyleBrush::RoundedBox(fill, 0.0f);
    brush.cornerRadii = radii;
    return brush;
}

// 두 토글이 함께 쓰는 형식·전경색·여백이다. 여백은 내용이 정하므로 0이다(UE는 쓰는 곳에서
// Padding(0)을 준다).
CheckBoxStyle MakeSegmentToggle() noexcept {
    const ColorRef hover = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    CheckBoxStyle toggle;
    toggle.type = CheckBoxType::ToggleButton;
    toggle.foreground = ColorRef::FromTheme(ThemeSlot::Foreground);
    toggle.hoveredForeground = hover;
    toggle.pressedForeground = hover;
    toggle.checkedForeground = hover;
    toggle.checkedHoveredForeground = hover;
    toggle.checkedPressedForeground = hover;
    toggle.padding = {};
    return toggle;
}

} // namespace

CheckBoxStyle MakeSegmentedComboSoloStyle(const StyleMetrics& metrics) noexcept {
    const float radius = metrics.radius.control;
    CheckBoxStyle toggle = MakeSegmentToggle();
    toggle.uncheckedImage = StyleBrush::RoundedBox(ThemeSlot::Dropdown, radius);
    toggle.uncheckedHoveredImage = StyleBrush::RoundedBox(ThemeSlot::Hover, radius);
    toggle.uncheckedPressedImage = StyleBrush::RoundedBox(ThemeSlot::Header, radius);
    toggle.checkedImage = StyleBrush::RoundedBox(ThemeSlot::Primary, radius);
    toggle.checkedHoveredImage = StyleBrush::RoundedBox(ThemeSlot::PrimaryHover, radius);
    // UE는 토글 단추의 Dropdown을 그대로 물려받아, 켜진 것을 누르면 꺼진 것처럼 보인다. 왼쪽 칸과
    // 같은 눌림 색을 쓴다.
    toggle.checkedPressedImage = StyleBrush::RoundedBox(ThemeSlot::PrimaryPress, radius);
    return toggle;
}

CheckBoxStyle MakeSegmentedComboLeftStyle(const StyleMetrics& metrics) noexcept {
    const float radius = metrics.radius.control;
    const Vec4 radii{radius, 0.0f, 0.0f, radius};
    CheckBoxStyle toggle = MakeSegmentToggle();
    toggle.uncheckedImage = HalfBox(ThemeSlot::Dropdown, radii);
    toggle.uncheckedHoveredImage = HalfBox(ThemeSlot::Hover, radii);
    toggle.uncheckedPressedImage = HalfBox(ThemeSlot::Secondary, radii);
    toggle.checkedImage = HalfBox(ThemeSlot::Primary, radii);
    toggle.checkedHoveredImage = HalfBox(ThemeSlot::PrimaryHover, radii);
    toggle.checkedPressedImage = HalfBox(ThemeSlot::PrimaryPress, radii);
    return toggle;
}

ComboBoxStyle MakeSegmentedComboRightStyle(const StyleMetrics& metrics) noexcept {
    const float radius = metrics.radius.control;
    const Vec4 radii{0.0f, radius, radius, 0.0f};
    ComboBoxStyle combo;
    combo.comboButton = MakeComboButtonStyle(metrics);
    ButtonStyle& button = combo.comboButton.button;
    button.normal = HalfBox(ThemeSlot::Secondary, radii);
    button.hovered = HalfBox(ThemeSlot::Hover, radii);
    button.pressed = button.normal;
    button.disabled = button.normal;
    button.normalForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    button.hoveredForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    button.pressedForeground = ColorRef::FromTheme(ThemeSlot::Primary);
    button.disabledForeground = button.normalForeground;
    button.normalPadding = {};
    button.pressedPadding = {};
    combo.comboButton.downArrow = StyleBrush::Svg(
        icons::EllipsisVerticalNarrow, icons::EllipsisVerticalNarrowSize, ThemeSlot::White);
    // 세로 여백이 없어야 왼쪽 칸(아이콘 16 + 위아래 4)과 높이가 같다.
    combo.comboButton.downArrowPadding = {metrics.spacing.xxSmall, 0.0f, metrics.spacing.xxSmall,
                                          0.0f};
    combo.contentPadding = {SegmentedComboArrowInset, 0.0f, SegmentedComboArrowInset, 0.0f};
    return combo;
}

} // namespace detail

const CheckBoxStyle& DefaultSegmentedComboSoloStyle() noexcept {
    static const CheckBoxStyle style = detail::MakeSegmentedComboSoloStyle(DefaultStyleMetrics());
    return style;
}

const CheckBoxStyle& DefaultSegmentedComboLeftStyle() noexcept {
    static const CheckBoxStyle style = detail::MakeSegmentedComboLeftStyle(DefaultStyleMetrics());
    return style;
}

const ComboBoxStyle& DefaultSegmentedComboRightStyle() noexcept {
    static const ComboBoxStyle style = detail::MakeSegmentedComboRightStyle(DefaultStyleMetrics());
    return style;
}

} // namespace rocks::ui
