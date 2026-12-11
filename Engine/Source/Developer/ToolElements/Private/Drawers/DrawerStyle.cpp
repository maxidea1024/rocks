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
    // 위 여백은 크기 조절 띠 자리다(내용 커서·누름과 겹치지 않게).
    style.padding = Vec4{0.0f, DrawerResizeHandle, 0.0f, 0.0f};
    style.handleHighlight = StyleBrush::Color(ThemeSlot::Hover);
    // 바탕 없는 단추에서 세로 여백을 뺀다(상태 표시줄이 한 줄이라 줄 높이가 그대로다).
    ButtonStyle button = DefaultActionButtonStyle(ActionButtonKind::Simple, true).button;
    button.normalPadding = Vec4{button.normalPadding.x, 0.0f, button.normalPadding.z, 0.0f};
    button.pressedPadding = Vec4{button.pressedPadding.x, 0.0f, button.pressedPadding.z, 0.0f};
    style.button = button;
    return style;
}

} // namespace rocks::ui
