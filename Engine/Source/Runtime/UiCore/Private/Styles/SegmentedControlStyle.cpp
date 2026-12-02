#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/SegmentedControlStyle.h>

namespace rocks::ui {

namespace {

// UE SegmentedControlMargins(8, 3)·UniformPadding(1)이다(1751·1775행).
constexpr Vec4 SegmentPadding{8, 3, 8, 3};
constexpr Vec4 SegmentUniformPadding{1, 1, 1, 1};

} // namespace

const SegmentedControlStyle& DefaultSegmentedControlStyle() noexcept {
    static const SegmentedControlStyle style = [] {
        CheckBoxStyle box;
        box.type = CheckBoxType::ToggleButton;
        box.uncheckedImage = StyleBrush::None();
        box.uncheckedHoveredImage = StyleBrush::RoundedBox(ThemeSlot::Hover, FocusOutlineRadius);
        box.uncheckedPressedImage = StyleBrush::RoundedBox(ThemeSlot::Header, FocusOutlineRadius);
        box.checkedImage = StyleBrush::RoundedBox(ThemeSlot::Dropdown, FocusOutlineRadius);
        box.checkedHoveredImage = StyleBrush::RoundedBox(ThemeSlot::Hover, FocusOutlineRadius);
        box.checkedPressedImage = StyleBrush::RoundedBox(ThemeSlot::Header, FocusOutlineRadius);
        const ColorRef hover = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
        box.foreground = ColorRef::FromTheme(ThemeSlot::Foreground);
        box.hoveredForeground = hover;
        box.pressedForeground = hover;
        box.checkedForeground = hover;
        box.checkedHoveredForeground = hover;
        box.checkedPressedForeground = hover;
        box.padding = SegmentPadding;
        SegmentedControlStyle segmented;
        segmented.control = box;
        segmented.first = box;
        segmented.last = box;
        segmented.background = StyleBrush::RoundedBox(ThemeSlot::Input, FocusOutlineRadius);
        segmented.uniformPadding = SegmentUniformPadding;
        segmented.text = ButtonTextStyle();
        return segmented;
    }();
    return style;
}

} // namespace rocks::ui
