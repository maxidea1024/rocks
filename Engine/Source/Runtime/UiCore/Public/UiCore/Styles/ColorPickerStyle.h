#pragma once

#include <Core/Text/StringView.h>
#include <UiCore/Styles/SpinBoxStyle.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

// 색 선택 부품 스타일의 등록 이름이다(UE "ColorPicker.*" 키 묶음 — CoreStyle).
inline constexpr StringView ColorPickerStyleName = "ColorPicker";
// 단계 밖 UE 배치 값이다(SColorPicker.cpp 177·185·214행 색 영역과 세로 막대·오른쪽 열 사이 20,
// 280행 모드 버튼과 스포이드 사이 10). 밀도를 바꿔도 그대로다(42.2절).
inline constexpr float ColorPickerColumnGap = 20.0f;
inline constexpr float ColorPickerToolButtonGap = 10.0f;
// 단계 밖 Rocks 팔레트 값이다(25.9·25.11절 — 묶음 사이 6, 콤보 견본·이름·화살표 사이 6).
inline constexpr float ColorPaletteSectionGap = 6.0f;
inline constexpr float ColorPaletteComboGap = 6.0f;
// 단계 밖 값이다(25.7절 테마 콤보 왼쪽 여백 6 — 아이콘·화살표를 칸 가운데쯤에, 25.8절 UE
// SEyeDropperButton 세로 여백 2.5).
inline constexpr float ColorThemeComboLeadingPadding = 6.0f;
inline constexpr float EyeDropperVerticalPadding = 2.5f;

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
    // 배치 여백이다(Docs/Design/UiToolkit 42.7절 UWS4a — UE SColorPicker.cpp, 괄호는 기본 단계 값).
    // 바탕 여백(1489행 16)이다(인라인 형태는 0).
    float padding = 16.0f;
    // 행 사이(321·428·449행 16)와 2행 두 열 사이(360행 16)다.
    float rowGap = 16.0f;
    // 색 영역과 세로 막대·오른쪽 열·알파 막대 사이다(20 — 사각형 모드의 사각형과 색상 막대 사이도).
    float columnGap = ColorPickerColumnGap;
    // 새·이전 견본 사이다(862행 2).
    float previewGap = 2.0f;
    // 오른쪽 열 항목 사이·sRGB 체크와 글자 사이·16진 모드와 상자 사이·확인과 취소 사이다(227·244·
    // 295행 8).
    float itemGap = 8.0f;
    // 모드 버튼과 스포이드 사이다(10).
    float toolButtonGap = ColorPickerToolButtonGap;
    // 2행 막대 사이다(338–388행 8).
    float sliderGap = 8.0f;
    // 인라인 형태의 색 영역과 세로 막대 사이다(539–555행 8).
    float inlineGap = 8.0f;
    // 테마 막대 바탕(Recessed) 여백이다(432행 8).
    float themePadding = 8.0f;
    // 가로 막대의 레이블·막대·숫자 칸 사이다(8).
    float sliderLabelGap = 8.0f;
    // 견본·막대 모서리 반경이다(4).
    float previewRadius = 4.0f;
    float sliderBarRadius = 4.0f;
    // 정해진 색 격자·콤보다(42.7절 UWS4b1 — Rocks 25.9·25.11절). 격자 바깥 여백(8)·견본 사이(4 —
    // 칸 = 견본 20 + 사이)·머리글 아래와 "More..." 왼쪽(4)·묶음 사이(6)다.
    float palettePadding = 8.0f;
    float paletteSwatchGap = 4.0f;
    float paletteHeaderGap = 4.0f;
    float paletteSectionGap = ColorPaletteSectionGap;
    // 콤보 버튼 안 견본·이름·화살표 사이(6)와 격자·콤보 견본 반경(2)이다.
    float paletteComboGap = ColorPaletteComboGap;
    float paletteSwatchRadius = 2.0f;
    // 테마 막대다(42.7절 UWS4b2 — UE SThemeColorBlocksBar·SThemeColorBlock). 칸 사이(2 — 칸 간격 =
    // 칸 24 + 사이)·견본 반경(4 — 끌기 장식 견본도)·"+" 안 여백(4)·콤보 안 여백(6, 4, 4, 4)이다.
    float themeSwatchGap = 2.0f;
    float themeSwatchRadius = 4.0f;
    float themeAddButtonPadding = 4.0f;
    Vec4 themeComboPadding{ColorThemeComboLeadingPadding, 4.0f, 4.0f, 4.0f};
    // 테마 견본 툴팁 칸 여백(2)과 수치 줄 여백(3)이다(UE 툴팁 Padding 2·3).
    float themeToolTipPadding = 2.0f;
    float themeToolTipLinePadding = 3.0f;
    // 색 선택기 버튼 테두리 안 여백(2 — 테두리 1 + 입력 바탕 띠 1)과 바깥 반경(4)이다(UE
    // ColorStructCustomization). 견본 반경은 동심(max(0, 반경 − 여백))이다.
    float pickerButtonPadding = 2.0f;
    float pickerButtonRadius = 4.0f;
    // 스포이드 버튼 내용 여백이다(UE SEyeDropperButton (2, 2.5)).
    Vec4 eyeDropperPadding{2.0f, EyeDropperVerticalPadding, 2.0f, EyeDropperVerticalPadding};
    bool operator==(const ColorPickerStyle&) const noexcept = default;
};

} // namespace rocks::ui
