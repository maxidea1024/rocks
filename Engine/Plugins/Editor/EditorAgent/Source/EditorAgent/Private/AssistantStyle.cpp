#include "AssistantStyle.h"

#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::editor {

namespace {

constexpr float PlainFade = 0.5f;
constexpr float CardButtonRadius = 6.0f;
constexpr Vec4 CardButtonPadding{12, 5, 12, 5};
constexpr float MenuRadius = 11.0f;
constexpr float MenuRowRadius = 6.0f;
constexpr Vec4 MenuPadding{6, 8, 6, 8};
constexpr Vec4 MenuRow{8, 5, 10, 5};
constexpr Vec4 MenuHeading{12, 5, 12, 5};
constexpr float TableRowRadius = 6.0f;
constexpr float CodeRadius = 6.0f;
constexpr float InlineCodeRadius = 4.0f;

} // namespace

ui::ButtonStyle AssistantStyle::PlainButton(float radius) noexcept {
    ui::ButtonStyle style = ui::NoBorderButtonStyle();
    style.normal = ui::StyleBrush::None();
    style.hovered = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Dropdown, radius);
    style.pressed = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Hover, radius);
    style.disabled = ui::StyleBrush::None();
    style.normalPadding = {};
    style.pressedPadding = {};
    style.hoveredForeground = Slot(ui::ThemeSlot::White);
    style.pressedForeground = Slot(ui::ThemeSlot::White);
    return style;
}

ui::ButtonStyle AssistantStyle::FilledButton(ui::ThemeSlot fill, ui::ThemeSlot hover,
                                             float radius) noexcept {
    ui::ButtonStyle style = PlainButton(radius);
    style.normal = ui::StyleBrush::RoundedBox(fill, radius);
    style.hovered = ui::StyleBrush::RoundedBox(hover, radius);
    style.pressed = style.hovered;
    style.disabled = style.normal;
    style.disabled.opacity = PlainFade;
    return style;
}

ui::ButtonStyle AssistantStyle::CardButton(bool primary) noexcept {
    ui::ButtonStyle style =
        primary
            ? FilledButton(ui::ThemeSlot::Primary, ui::ThemeSlot::PrimaryHover, CardButtonRadius)
            : FilledButton(ui::ThemeSlot::Dropdown, ui::ThemeSlot::Hover, CardButtonRadius);
    if (primary) {
        style.pressed = ui::StyleBrush::RoundedBox(ui::ThemeSlot::PrimaryPress, CardButtonRadius);
        style.normalForeground = Slot(ui::ThemeSlot::White);
    }

    style.normalPadding = CardButtonPadding;
    style.pressedPadding = CardButtonPadding;
    return style;
}

ui::MenuStyle AssistantStyle::Menu(bool checksAtEnd) noexcept {
    ui::MenuStyle style = ui::DefaultMenuStyle();
    style.background = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Dropdown, MenuRadius);
    style.background.shadow = ui::ShadowElevationHigh;
    style.outline.outlineColor = Slot(ui::ThemeSlot::DropdownOutline);
    style.outline.outlineWidth = Outline;
    style.outline.cornerRadii = {MenuRadius, MenuRadius, MenuRadius, MenuRadius};
    style.panelPadding = MenuPadding;
    style.rowPadding = MenuRow;
    style.row.hovered = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Hover, MenuRowRadius);
    style.row.pressed = style.row.hovered;
    style.iconSize = IconSize;
    style.label.font.size = BodySize;
    style.heading.font = Caption();
    style.headingPadding = MenuHeading;
    style.checkIcon = assistant_icons::Done;
    style.checksAtEnd = checksAtEnd;
    return style;
}

ui::MarkdownStyle AssistantStyle::Markdown() noexcept {
    ui::MarkdownStyle style;
    style.lineHeightScale = LineHeight;
    style.blockSpacing = 12.0f;
    style.headingSpacing = 18.0f;
    style.itemSpacing = 6.0f;
    // 좁은 창이라 제목이 본문보다 지나치게 크지 않게 한다.
    constexpr float Scales[ui::MarkdownStyle::HeadingLevels] = {1.35f, 1.2f, 1.1f, 1, 1, 1};
    for (usize level = 0; level < ui::MarkdownStyle::HeadingLevels; ++level) {
        style.headingScale[level] = Scales[level];
    }

    style.codePadding = 12.0f;
    style.codeRadius = CodeRadius;
    style.inlineCode = Slot(ui::ThemeSlot::Header);
    style.inlineCodeRadius = InlineCodeRadius;
    style.tableHeaderBold = false;
    style.tableHeaderText = Dim();
    style.cellPadding = {14, 14, 14, 14};
    style.tableRows = true;
    style.tableRowRadius = TableRowRadius;
    style.tableRowGap = 1.0f;
    return style;
}

} // namespace rocks::editor
