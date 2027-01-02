#include "AssistantStyle.h"

#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::editor {

namespace {

constexpr float PlainFade = 0.5f;
// 카드 버튼은 에디터 기본 버튼과 크기와 모양이 같다.
constexpr float CardButtonRadius = ui::ButtonCornerRadius;
constexpr Vec4 CardButtonPadding = ui::ButtonPadding;
constexpr float MenuRadius = 11.0f;
constexpr float MenuRowRadius = 6.0f;
constexpr float MenuIconSize = 18.0f;
constexpr Vec4 MenuPadding{6, 8, 6, 6};
constexpr Vec4 MenuRow{5, 5, 14, 5};
// 체크가 끝에 있으면 체크의 오른쪽 여백이 머리글의 왼쪽 여백과 같다.
constexpr float MenuCheckMargin = 6.0f;
constexpr Vec4 MenuIconPadding{2, 0, 3, 0};
constexpr float MenuDescriptionPadding = 1.0f;
constexpr Vec4 MenuHeading{8, 5, 8, 8};
constexpr float TableRowRadius = 8.0f;
constexpr float CodeRadius = 6.0f;
constexpr float InlineCodeRadius = 4.0f;
constexpr float TextBoxRadius = 6.0f;
constexpr Vec4 TextBoxPadding{10, 6, 10, 6};
constexpr float DoneShade = 0.6f;
// 테마의 Foreground(#C0C0C0)에서 #DEDEDE와 #A9A9A9가 되는 선형 배율이다.
constexpr float BrightShade = 1.4f;
constexpr float DimShade = 0.753f;
constexpr float GlassBlur = 8.0f;
constexpr float GlassEdge = 12.0f;
constexpr float GlassThickness = 13.0f;
constexpr float GlassSaturation = 1.4f;
constexpr float GlassTint = 0.45f;
constexpr float GlassRim = 0.5f;
constexpr float GlassRimBack = 0.2f;
constexpr float GlassRimWidth = 1.5f;
// 뒤가 이보다 밝아지지 않게 누른다. 흰 화면 위에서도 글이 읽히고, 어두운 뷰포트 위에서는 뒤가
// 그대로 비친다. 바탕이 밝은 메뉴는 더 누른다.
constexpr float PanelGlassLimit = 0.34f;
constexpr float MenuGlassLimit = 0.3f;

} // namespace

ui::ButtonStyle AssistantStyle::PlainButton(float radius) noexcept {
    ui::ButtonStyle style = ui::NoBorderButtonStyle();
    style.normal = ui::StyleBrush::None();
    style.hovered = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Dropdown, radius);
    style.pressed = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Hover, radius);
    style.disabled = ui::StyleBrush::None();
    style.normalPadding = {};
    style.pressedPadding = {};
    style.normalForeground = Dim();
    style.hoveredForeground = Slot(ui::ThemeSlot::White);
    style.pressedForeground = Slot(ui::ThemeSlot::White);
    return style;
}

ui::ButtonStyle AssistantStyle::RowButton(float radius) noexcept {
    ui::ButtonStyle style = PlainButton(radius);
    style.normalForeground = Slot(ui::ThemeSlot::Foreground);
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
    style.normalForeground = Bright();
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

ui::GlassStyle AssistantStyle::PanelGlass() noexcept {
    ui::GlassStyle style;
    style.blurStrength = GlassBlur;
    style.bezelWidth = GlassEdge;
    style.thickness = GlassThickness;
    style.dispersion = 0;
    style.saturation = GlassSaturation;
    style.brightness = 1;
    style.highlightLimit = PanelGlassLimit;
    style.tint = {0, 0, 0, GlassTint};
    // 외곽선의 둥근 모서리와 겹치도록 원호 그대로다.
    style.cornerSmoothing = 0;
    style.rimIntensity = GlassRim;
    style.rimBackIntensity = GlassRimBack;
    style.rimWidth = GlassRimWidth;
    return style;
}

ui::GlassStyle AssistantStyle::MenuGlass() noexcept {
    ui::GlassStyle style = PanelGlass();
    style.highlightLimit = MenuGlassLimit;
    return style;
}

ui::GlassStyle AssistantStyle::BarGlass() noexcept {
    ui::GlassStyle style = PanelGlass();
    style.bezelWidth = 0;
    style.thickness = 0;
    style.rimIntensity = 0;
    style.rimBackIntensity = 0;
    return style;
}

ui::MenuStyle AssistantStyle::Menu(bool checksAtEnd, bool glass) noexcept {
    ui::MenuStyle style = ui::DefaultMenuStyle();
    if (glass) {
        style.glass = MenuGlass();
    }

    style.background = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Dropdown, MenuRadius);
    style.background.shadow = ui::ShadowElevationHigh;
    style.outline.outlineColor = Slot(ui::ThemeSlot::DropdownOutline);
    style.outline.outlineWidth = Outline;
    style.outline.cornerRadii = {MenuRadius, MenuRadius, MenuRadius, MenuRadius};
    // 메뉴의 외곽선은 자리를 차지하지 않으므로 그 두께를 여백에 더한다.
    style.panelPadding = MenuPadding + Vec4{Outline, Outline, Outline, Outline};
    style.rowPadding = MenuRow;
    if (checksAtEnd) {
        style.rowPadding.z = MenuCheckMargin;
    }

    style.row.hovered = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Hover, MenuRowRadius);
    style.row.pressed = style.row.hovered;
    style.row.normalForeground = Bright();
    style.iconSize = MenuIconSize;
    style.iconPadding = MenuIconPadding;
    style.label.font.size = BodySize;
    style.description.font.size = CaptionSize;
    style.description.color = Dim();
    style.keybinding.color = Dim();
    style.descriptionPadding = MenuDescriptionPadding;
    style.heading.font = Caption();
    style.heading.color = Dim();
    style.headingPadding = MenuHeading;
    style.checkIcon = assistant_icons::Done;
    style.checksAtEnd = checksAtEnd;
    style.checkBox = ui::StyleBrush::None();
    style.checkSize = MenuIconSize;
    style.sharesIconColumn = true;
    return style;
}

ui::EditableTextBoxStyle AssistantStyle::TextBox() noexcept {
    ui::EditableTextBoxStyle style = ui::DefaultEditableTextBoxStyle();
    style.normal = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Input, TextBoxRadius,
                                              ui::ThemeSlot::Dropdown, Outline);
    style.hovered = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Input, TextBoxRadius,
                                               ui::ThemeSlot::Hover, Outline);
    style.focused = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Input, TextBoxRadius,
                                               ui::ThemeSlot::Hover2, Outline);
    style.readOnly = style.normal;
    style.padding = TextBoxPadding;
    return style;
}

ui::ColorRef AssistantStyle::Bright() noexcept {
    ui::ColorRef color = Slot(ui::ThemeSlot::Foreground);
    color.valueScale = BrightShade;
    return color;
}

ui::ColorRef AssistantStyle::Dim() noexcept {
    ui::ColorRef color = Slot(ui::ThemeSlot::Foreground);
    color.valueScale = DimShade;
    return color;
}

ui::ColorRef AssistantStyle::Done() noexcept {
    ui::ColorRef color = Slot(ui::ThemeSlot::Success);
    color.valueScale = DoneShade;
    return color;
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
    style.tableText = Slot(ui::ThemeSlot::White);
    style.cellPadding = {14, 14, 14, 14};
    style.tableRows = true;
    style.tableRowRadius = TableRowRadius;
    style.tableRowGap = 1.0f;
    return style;
}

} // namespace rocks::editor
