#include <UiCore/Styles/ActionButtonStyle.h>
#include <ToolElements/Drawers/DrawerStyle.h>

namespace rocks::ui {

DrawerStyle DefaultDrawerStyle() noexcept {
    DrawerStyle style;
    style.background = StyleBrush::RoundedBox(ThemeSlot::Panel, DrawerCornerRadius);
    style.background.shadow =
        BoxShadow{.offset = {0.0f, DrawerShadowOffsetY},
                  .blur = DrawerShadowBlur,
                  .color = ColorRef::Specified({0.0f, 0.0f, 0.0f, DrawerShadowAlpha})};
    style.outline = StyleBrush::RoundedBox(ThemeSlot::Hover, DrawerCornerRadius, ThemeSlot::Hover,
                                           DrawerOutlineWidth);
    style.outline.fill = ColorRef::Specified({0.0f, 0.0f, 0.0f, 0.0f});
    style.handleHighlight = StyleBrush::Color(ThemeSlot::Hover);
    // 바탕 없는 단추에서 세로 여백을 뺀다(상태 표시줄이 한 줄이라 줄 높이가 그대로다).
    ButtonStyle button = DefaultActionButtonStyle(ActionButtonKind::Simple, true).button;
    button.normalPadding = Vec4{button.normalPadding.x, 0.0f, button.normalPadding.z, 0.0f};
    button.pressedPadding = Vec4{button.pressedPadding.x, 0.0f, button.pressedPadding.z, 0.0f};
    style.button = button;
    return style;
}

DrawerStyle DefaultSidebarDrawerStyle(DrawerEdge edge) noexcept {
    DrawerStyle style = DefaultDrawerStyle();
    const bool left = edge == DrawerEdge::Left;
    style.edge = edge;
    style.background.cornerRadii = left ? Vec4{0.0f, DrawerCornerRadius, DrawerCornerRadius, 0.0f}
                                        : Vec4{DrawerCornerRadius, 0.0f, 0.0f, DrawerCornerRadius};
    style.background.shadow.offset = {left ? -DrawerShadowOffsetY : DrawerShadowOffsetY, 0.0f};

    style.outline.cornerRadii = style.background.cornerRadii;
    style.sideInset = 0.0f;
    style.farInset = 0.0f;
    style.maxFraction = SidebarDrawerMaxFraction;
    return style;
}

} // namespace rocks::ui
