#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 디테일 행 값 칸의 최소·최대 폭이다(UE FDetailWidgetDecl MinDesiredWidth·MaxDesiredWidth —
// Docs/Design/UiToolkit 35.16절). 값 칸은 max(min, 내용 폭)으로 왼쪽에 붙고, max가 min보다 클
// 때만 max로 자른다(UE SConstrainedBox). 그래서 {125, 125}는 "적어도 125"이고 {0, 0}은 내용 폭
// 그대로다. 열이 더 좁으면 열 폭으로 준다. fills면 최대와 내용 폭에 상관없이 열을 채운다(UE
// HAlign_Fill). 넓을수록 좋은 칸(곡선 화면)에 쓴다.
//
// 사용 예(원본의 Describe):
//   out.valueWidth = PropertyGridTextValueWidth;      // 한 줄 글자: 내용 따라 125–600
//   out.valueWidth = PropertyGridVectorValueWidth(3); // Location: 적어도 375(최소 = 최대라 위
//                                                     // 제한 없음)
//   out.valueWidth = {.min = 200, .fills = true};     // 열을 채운다(적어도 200)
struct PropertyGridValueWidth {
    float min = 0;
    float max = 0;
    bool fills = false;
    bool operator==(const PropertyGridValueWidth&) const noexcept = default;
};

// 폭을 주지 않은 행이다(UE FDetailWidgetRow::DefaultValueMinWidth·MaxWidth).
inline constexpr PropertyGridValueWidth PropertyGridDefaultValueWidth{125.0f, 125.0f};
// 숫자다(UE SPropertyEditorNumeric).
inline constexpr PropertyGridValueWidth PropertyGridNumericValueWidth{125.0f, 125.0f};
// 열거가 아닌 uint8이다(UE SPropertyEditorNumeric의 byte).
inline constexpr PropertyGridValueWidth PropertyGridByteValueWidth{75.0f, 75.0f};
// 비트 마스크다(UE SPropertyEditorNumeric의 Bitmask).
inline constexpr PropertyGridValueWidth PropertyGridBitmaskValueWidth{125.0f, 400.0f};
// 한 줄 글자·이름·읽기 전용 글자다(UE SPropertyEditorText).
inline constexpr PropertyGridValueWidth PropertyGridTextValueWidth{125.0f, 600.0f};
// 여러 줄 글자다(UE SPropertyEditorText 여러 줄).
inline constexpr PropertyGridValueWidth PropertyGridMultiLineTextValueWidth{250.0f, 600.0f};
// 열거·콤보다(UE SPropertyEditorCombo).
inline constexpr PropertyGridValueWidth PropertyGridComboValueWidth{125.0f, 400.0f};
// bool이다 — 체크 상자 폭 그대로(UE SPropertyEditorBool).
inline constexpr PropertyGridValueWidth PropertyGridBoolValueWidth{0.0f, 0.0f};
// 자산·객체 참조다(UE SPropertyEditorAsset).
inline constexpr PropertyGridValueWidth PropertyGridAssetValueWidth{250.0f, 350.0f};
// 클래스 참조다(UE SPropertyEditorClass).
inline constexpr PropertyGridValueWidth PropertyGridClassValueWidth{200.0f, 400.0f};
// 구조체 형 고르기다(UE SPropertyEditorStruct — UScriptStruct* 고르기).
inline constexpr PropertyGridValueWidth PropertyGridStructPickerValueWidth{125.0f, 400.0f};
// InstancedStruct 형 콤보다(UE FInstancedStructDetails MinDesiredWidth 250 — 최대는 행 기본 125라
// 적어도 250, 35.17절 1).
inline constexpr PropertyGridValueWidth PropertyGridInstancedStructValueWidth{250.0f, 250.0f};
// 공장 없는 struct인 배열·Map 원소다(UE SPropertyEditorArrayItem — 35.17절 2).
inline constexpr PropertyGridValueWidth PropertyGridArrayItemValueWidth{130.0f, 500.0f};
// Guid다(UE FGuidStructCustomization — 35.17절 4).
inline constexpr PropertyGridValueWidth PropertyGridGuidValueWidth{325.0f, 325.0f};
// 값이 없는 구조체 머리다(UE SPropertyEditor의 struct).
inline constexpr PropertyGridValueWidth PropertyGridStructHeaderValueWidth{0.0f, 130.0f};
// 배열·Set·Map 머리와 빈 Optional이다(UE SPropertyEditorArray·Set·Map·Optional).
inline constexpr PropertyGridValueWidth PropertyGridContainerValueWidth{170.0f, 170.0f};
// 색이다(UE FColorStructCustomization — 최소 125, 최대는 행 기본 125).
inline constexpr PropertyGridValueWidth PropertyGridColorValueWidth{125.0f, 125.0f};
// 벡터 성분 하나의 폭이다(UE FMathStructCustomization 125 × 성분 수).
inline constexpr float PropertyGridVectorComponentWidth = 125.0f;

// 성분 componentCount개 벡터·회전·사원수다(UE FMathStructCustomization — Transform 행은 적어도
// 375).
constexpr PropertyGridValueWidth PropertyGridVectorValueWidth(uint32 componentCount) noexcept {
    const float width = PropertyGridVectorComponentWidth * static_cast<float>(componentCount);
    return {width, width};
}

} // namespace rocks::ui
