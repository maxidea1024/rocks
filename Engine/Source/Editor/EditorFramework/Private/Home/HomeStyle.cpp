#include "HomeStyle.h"

#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>

namespace rocks::editor {

namespace {

// UE 단추 반경(HomeScreen 단추 4, See all projects 8)과 테두리 두께다.
constexpr float HomeButtonRadius = 4.0f;
constexpr float HomeSeeAllRadius = 8.0f;
constexpr float HomeSeeAllOutlineWidth = 1.0f;
// UE 단추 스타일 여백(SetNormalPadding·SetPressedPadding (0,4))이다.
constexpr Vec4 HomeButtonStylePadding{0, 4, 0, 4};
// 고정 색(sRGB RGBA)이다.
constexpr uint32 HomeBackgroundRgba = 0x101014FF;
constexpr uint32 HomeTilePanelRgba = 0xFFFFFF0D;
constexpr uint32 HomeSeeAllOutlineRgba = 0x565659FF;
constexpr uint32 HomeSeeAllHoverRgba = 0x404044FF;
constexpr uint32 HomeSeeAllForegroundRgba = 0xEDEDEDFF;
// "Load on Startup" 콤보 바탕·테두리 색, 반경, 단추 여백, 위젯 내용 여백이다(StarshipStyle
// LoadOnStartupStyle, SHomeScreen 383행).
constexpr uint32 HomeComboFillRgba = 0xFFFFFF0D;
constexpr uint32 HomeComboOutlineRgba = 0xFFFFFF59;
constexpr float HomeComboRadius = 6.0f;
constexpr float HomeComboOutlineWidth = 1.0f;
constexpr Vec4 HomeComboButtonPadding{12, 4, 12, 4};
constexpr Vec4 HomeComboContentPadding{0, 2, 0, 2};

LinearColor FromRgba(uint32 rgba) noexcept {
    return LinearColor::FromSRGB(Color::FromPackedRGBA(rgba));
}

ui::ButtonStyle MakeCreateNewProjectStyle() noexcept {
    ui::ButtonStyle style;
    style.normal = ui::StyleBrush::RoundedBox(ui::ThemeSlot::AccentBlue, HomeButtonRadius);
    style.hovered = style.normal;
    style.pressed = style.normal;
    // 꺼진 전용 brush를 두지 않는다 — 보통 바탕과 내용이 함께 엔진 꺼짐
    // 효과(DisabledEffectOpacity)를 받는다(43.4.1절 3).
    style.disabled = ui::StyleBrush{};
    style.normalPadding = HomeButtonStylePadding;
    style.pressedPadding = HomeButtonStylePadding;
    style.normalForeground = ui::ColorRef::FromTheme(ui::ThemeSlot::Black);
    style.hoveredForeground = style.normalForeground;
    style.pressedForeground = style.normalForeground;
    style.disabledForeground = style.normalForeground;
    return style;
}

ui::ButtonStyle MakeMyFolderStyle() noexcept {
    ui::ButtonStyle style;
    style.normal = ui::StyleBrush::RoundedBox(ui::ThemeSlot::DropdownOutline, HomeButtonRadius);
    style.hovered = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Hover, HomeButtonRadius);
    style.pressed = style.normal;
    style.disabled = style.normal;
    style.normalPadding = HomeButtonStylePadding;
    style.pressedPadding = HomeButtonStylePadding;
    style.normalForeground = ui::ColorRef::FromTheme(ui::ThemeSlot::White);
    style.hoveredForeground = style.normalForeground;
    style.pressedForeground = style.normalForeground;
    style.disabledForeground = style.normalForeground;
    return style;
}

ui::ButtonStyle MakeSeeAllProjectsStyle() noexcept {
    const LinearColor white{1.0f, 1.0f, 1.0f, 1.0f};
    ui::ButtonStyle style;
    style.normal =
        ui::StyleBrush::RoundedBox(LinearColor{0.0f, 0.0f, 0.0f, 0.0f}, HomeSeeAllRadius,
                                   FromRgba(HomeSeeAllOutlineRgba), HomeSeeAllOutlineWidth);
    style.hovered = ui::StyleBrush::RoundedBox(FromRgba(HomeSeeAllHoverRgba), HomeSeeAllRadius,
                                               white, HomeSeeAllOutlineWidth);
    style.pressed = style.hovered;
    style.disabled = style.normal;
    style.normalPadding = HomeButtonStylePadding;
    style.pressedPadding = HomeButtonStylePadding;
    style.normalForeground = ui::ColorRef::Specified(FromRgba(HomeSeeAllForegroundRgba));
    style.hoveredForeground = ui::ColorRef::Specified(white);
    style.pressedForeground = style.hoveredForeground;
    style.disabledForeground = style.normalForeground;
    return style;
}

ui::ComboBoxStyle MakeHomeComboStyle() noexcept {
    ui::ComboBoxStyle style = ui::DefaultComboBoxStyle();
    ui::ButtonStyle button;
    button.normal =
        ui::StyleBrush::RoundedBox(FromRgba(HomeComboFillRgba), HomeComboRadius,
                                   FromRgba(HomeComboOutlineRgba), HomeComboOutlineWidth);
    button.hovered = button.normal;
    button.pressed = button.normal;
    button.disabled = button.normal;
    button.normalPadding = HomeComboButtonPadding;
    button.pressedPadding = HomeComboButtonPadding;
    button.hoveredForeground = ui::ColorRef::FromTheme(ui::ThemeSlot::White);
    style.comboButton.button = button;
    style.comboButton.menuBorder = ui::StyleBrush::RoundedBox(
        ui::ThemeSlot::Panel, 0.0f, ui::ThemeSlot::White25, HomeComboOutlineWidth);
    style.comboButton.menuBorderPadding = {};
    style.contentPadding = HomeComboContentPadding;
    return style;
}

} // namespace

LinearColor HomeBackgroundColor() noexcept {
    return FromRgba(HomeBackgroundRgba);
}

LinearColor HomeTilePanelColor() noexcept {
    return FromRgba(HomeTilePanelRgba);
}

const ui::ButtonStyle& HomeCreateNewProjectButtonStyle() noexcept {
    static const ui::ButtonStyle style = MakeCreateNewProjectStyle();
    return style;
}

const ui::ButtonStyle& HomeMyFolderButtonStyle() noexcept {
    static const ui::ButtonStyle style = MakeMyFolderStyle();
    return style;
}

const ui::ButtonStyle& HomeSeeAllProjectsButtonStyle() noexcept {
    static const ui::ButtonStyle style = MakeSeeAllProjectsStyle();
    return style;
}

const ui::ComboBoxStyle& HomeComboButtonStyle() noexcept {
    static const ui::ComboBoxStyle style = MakeHomeComboStyle();
    return style;
}

Result<void> AddHomeScreenStyles(ui::StyleSet& styles) noexcept {
    if (auto set =
            styles.Set(HomeStyleKeys::CreateNewProjectButton, HomeCreateNewProjectButtonStyle());
        !set) {
        return set;
    }

    if (auto set = styles.Set(HomeStyleKeys::MyFolderButton, HomeMyFolderButtonStyle()); !set) {
        return set;
    }

    if (auto set = styles.Set(HomeStyleKeys::SeeAllProjectsButton, HomeSeeAllProjectsButtonStyle());
        !set) {
        return set;
    }

    return styles.Set(HomeStyleKeys::ComboButton, HomeComboButtonStyle());
}

} // namespace rocks::editor
