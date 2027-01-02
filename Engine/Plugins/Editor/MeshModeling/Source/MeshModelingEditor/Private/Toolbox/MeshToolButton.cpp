#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshToolButton.h"

#include <Core/Move.h>
#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float ButtonRadius = 4.0f;
// 왼쪽 위부터 시계 방향이다.
constexpr Vec4 AllCorners{ButtonRadius, ButtonRadius, ButtonRadius, ButtonRadius};
constexpr Vec4 StartCorners{ButtonRadius, 0.0f, 0.0f, ButtonRadius};
constexpr Vec4 EndCorners{0.0f, ButtonRadius, ButtonRadius, 0.0f};

// UE FlatButton.Success의 색이다. 보통 0.8, 올리면 1, 누르면 0.6을 곱한다.
constexpr LinearColor SuccessColor(float scale) noexcept {
    return {0.10616f * scale, 0.48777f * scale, 0.10616f * scale, 1.0f};
}

ui::StyleBrush Box(ui::ThemeSlot color, Vec4 corners) noexcept {
    ui::StyleBrush brush = ui::StyleBrush::RoundedBox(color, ButtonRadius);
    brush.cornerRadii = corners;
    return brush;
}

ui::StyleBrush Box(LinearColor color, Vec4 corners) noexcept {
    ui::StyleBrush brush = ui::StyleBrush::RoundedBox(color, ButtonRadius, {}, 0.0f);
    brush.cornerRadii = corners;
    return brush;
}

ui::ButtonStyle ThemeStyle(ui::ThemeSlot normal, ui::ThemeSlot hovered, ui::ThemeSlot pressed,
                           Vec4 corners) noexcept {
    ui::ButtonStyle style = ui::DefaultButtonStyle();
    style.normal = Box(normal, corners);
    style.hovered = Box(hovered, corners);
    style.pressed = Box(pressed, corners);
    style.disabled = Box(ui::ThemeSlot::Dropdown, corners);
    return style;
}

ui::ButtonStyle SuccessStyle(Vec4 corners) noexcept {
    ui::ButtonStyle style = ui::DefaultButtonStyle();
    style.normal = Box(SuccessColor(0.8f), corners);
    style.hovered = Box(SuccessColor(1.0f), corners);
    style.pressed = Box(SuccessColor(0.6f), corners);
    style.disabled = Box(ui::ThemeSlot::Dropdown, corners);
    return style;
}

} // namespace

ui::ButtonStyle MeshToolButtonStyle(MeshToolButtonLook look) noexcept {
    switch (look) {
    case MeshToolButtonLook::Apply:
        return SuccessStyle(AllCorners);
    case MeshToolButtonLook::ApplySplit:
        return SuccessStyle(StartCorners);
    case MeshToolButtonLook::ExitSplit:
        return ThemeStyle(ui::ThemeSlot::Primary, ui::ThemeSlot::PrimaryHover,
                          ui::ThemeSlot::PrimaryPress, StartCorners);
    case MeshToolButtonLook::MoreSplit: {
        ui::ButtonStyle style = ThemeStyle(ui::ThemeSlot::Secondary, ui::ThemeSlot::Hover,
                                           ui::ThemeSlot::Header, EndCorners);
        style.normalPadding = {};
        style.pressedPadding = {};
        return style;
    }
    case MeshToolButtonLook::Plain:
        break;
    }

    return ThemeStyle(ui::ThemeSlot::Secondary, ui::ThemeSlot::Hover, ui::ThemeSlot::Header,
                      AllCorners);
}

Result<SharedPtr<ui::Button>> MakeMeshToolButton(Allocator& allocator,
                                                 const SharedPtr<ui::TextShaper>& shaper,
                                                 MeshToolButtonLook look, const Text& label,
                                                 const Text& toolTip,
                                                 Delegate<void()>&& onClicked) noexcept {
    using Made = Result<SharedPtr<ui::Button>>;
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto text = ui::MakePlainLabel(allocator, shaper, label, ui::NormalFontSize);
    if (!button || !text) {
        return Made::Failure(!button ? button.Error() : text.Error());
    }

    auto built = button.Value()->Construct({.content = text.Value(),
                                            .style = MeshToolButtonStyle(look),
                                            .horizontalAlignment = ui::StackAlignment::Center,
                                            .verticalAlignment = ui::StackAlignment::Center,
                                            .onClicked = Move(onClicked)});
    if (built) {
        built = ui::SetTextToolTip(*button.Value(), allocator, shaper, toolTip);
    }

    return built ? Move(button) : Made::Failure(built.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
