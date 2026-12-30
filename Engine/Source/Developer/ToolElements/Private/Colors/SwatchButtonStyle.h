#pragma once

#include <ToolElements/Colors/ColorPickerButton.h>
#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/ColorPickerStyle.h>

namespace rocks::ui {

// 견본 테두리 버튼이다(UE ColorStructCustomization 170–191행의 테두리 색 — 평소 InputOutline·올림
// Hover, 541–546행): 입력 바탕 둥근 칸에 테두리 1을 두르고 여백(기본 2) 안에 견본을 둔다(테두리와
// 견본 사이 1 px 입력 바탕 띠 — Rocks, UE는 1이라 견본이 테두리에 붙어 답답하다, 35.11).
inline ButtonStyle SwatchButtonStyle(const ColorPickerStyle& look) noexcept {
    const StyleBrush outline =
        StyleBrush::RoundedBox(ThemeSlot::Input, look.pickerButtonRadius, ThemeSlot::InputOutline,
                               ColorPickerButtonOutlineWidth);
    const StyleBrush hover = StyleBrush::RoundedBox(
        ThemeSlot::Input, look.pickerButtonRadius, ThemeSlot::Hover, ColorPickerButtonOutlineWidth);
    const float padding = look.pickerButtonPadding;
    return {.normal = outline,
            .hovered = hover,
            .pressed = hover,
            .disabled = outline,
            .normalPadding = {padding, padding, padding, padding},
            .pressedPadding = {padding, padding, padding, padding}};
}

} // namespace rocks::ui
