#pragma once

#include <UiCore/Styles/SpinBoxStyle.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

// 색 선택 부품 모양이다(Docs/Design/UiToolkit 25.2절 — UE StarshipCoreStyle SetupColorPickerStyles
// 2040–2159행의 "ColorPicker.*"·"ColorSlider.SpinBox" 키를 한 묶음으로).
struct ColorPickerStyle {
    // 선택기 바탕이다(UE "Brushes.Panel").
    StyleBrush background{};
    // 입력 테두리(보통·끄는 중·올림 — UE RoundedInputBorder·Active·Hovered)다.
    StyleBrush inputBorder{};
    StyleBrush inputBorderActive{};
    StyleBrush inputBorderHovered{};
    // 테마 견본 테두리 바탕·테마 막대 바탕이다(UE MultipleValuesBackground·RecessedBackground).
    StyleBrush multipleValuesBackground{};
    StyleBrush recessedBackground{};
    // 견본 버튼 올림·눌림 덮개다(UE ColorPreviewButton).
    StyleBrush previewButtonOverlay{};
    // "+"·삭제 버튼(보통·올림)이다(UE AddButton·DeleteButton).
    StyleBrush addButton{};
    StyleBrush addButtonHovered{};
    StyleBrush deleteButton{};
    StyleBrush deleteButtonHovered{};
    // 테마 콤보·16진 모드 콤보 버튼이다(UE ThemesComboButton·HexMode).
    StyleBrush themesComboButton{};
    StyleBrush hexModeButton{};
    // 색 영역 선택자(원)와 막대 선택자다(UE ColorWheel.Selector·SpinBoxSelector*).
    StyleBrush selector{};
    Vec2 selectorSize{};
    StyleBrush sliderSelector{};
    // 막대 옆 숫자 칸이다(UE "ColorSlider.SpinBox").
    SpinBoxStyle sliderSpinBox{};
    bool operator==(const ColorPickerStyle&) const noexcept = default;
};

} // namespace rocks::ui
