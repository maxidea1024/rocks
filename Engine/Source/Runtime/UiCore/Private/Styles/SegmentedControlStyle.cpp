#include "CoreStyleBuilders.h"

#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/SegmentedControlStyle.h>

namespace rocks::ui {

namespace detail {

// UE SegmentedControlMargins(8, 3)·UniformPadding(1)·InputFocusRadius 4다(1751·1775행) — 단계
// medium·xSmall·hairline·radius.control.
SegmentedControlStyle MakeSegmentedControlStyle(const StyleMetrics& metrics) noexcept {
    const float radius = metrics.radius.control;
    const float h = metrics.spacing.hairline;
    CheckBoxStyle box;
    box.type = CheckBoxType::ToggleButton;
    box.uncheckedImage = StyleBrush::None();
    box.uncheckedHoveredImage = StyleBrush::RoundedBox(ThemeSlot::Hover, radius);
    box.uncheckedPressedImage = StyleBrush::RoundedBox(ThemeSlot::Header, radius);
    box.checkedImage = StyleBrush::RoundedBox(ThemeSlot::Dropdown, radius);
    box.checkedHoveredImage = StyleBrush::RoundedBox(ThemeSlot::Hover, radius);
    box.checkedPressedImage = StyleBrush::RoundedBox(ThemeSlot::Header, radius);
    const ColorRef hover = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    box.foreground = ColorRef::FromTheme(ThemeSlot::Foreground);
    box.hoveredForeground = hover;
    box.pressedForeground = hover;
    box.checkedForeground = hover;
    box.checkedHoveredForeground = hover;
    box.checkedPressedForeground = hover;
    box.padding = {metrics.spacing.medium, metrics.spacing.xSmall, metrics.spacing.medium,
                   metrics.spacing.xSmall};
    SegmentedControlStyle segmented;
    segmented.control = box;
    segmented.first = box;
    segmented.last = box;
    segmented.background = StyleBrush::RoundedBox(ThemeSlot::Input, radius);
    segmented.uniformPadding = {h, h, h, h};
    segmented.text = ButtonTextStyle();
    return segmented;
}

} // namespace detail

const SegmentedControlStyle& DefaultSegmentedControlStyle() noexcept {
    static const SegmentedControlStyle style =
        detail::MakeSegmentedControlStyle(DefaultStyleMetrics());
    return style;
}

} // namespace rocks::ui
