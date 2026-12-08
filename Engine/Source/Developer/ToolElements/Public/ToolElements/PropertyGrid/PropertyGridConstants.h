#pragma once

#include <Core/Math/Vector4.h>
#include <Core/Text/StringView.h>

// 디테일 격자 모양 값이다(Docs/Design/UiToolkit 35.3절 표 — UE 5.8 PropertyEditor·StarshipStyle).
namespace rocks::ui {

// 값 열 기본 비율·오른쪽(되돌리기) 열 최소 폭이다(이름 열 = 나머지).
inline constexpr float PropertyGridValueColumnRatio = 0.6f;
inline constexpr float PropertyGridRightColumnMinWidth = 22.0f;
// 범주·속성·고급 행 최소 높이와 행 아래 구분선(GridLine)이다.
inline constexpr float PropertyGridRowMinHeight = 26.0f;
inline constexpr float PropertyGridRowSeparator = 1.0f;
// 깊이 한 단계 들여쓰기(범주 바로 아래는 0)와 들여쓰기 띠 그림자 높이다.
inline constexpr float PropertyGridIndentWidth = 16.0f;
inline constexpr float PropertyGridIndentShadow = 2.0f;
// 행 바탕을 깊이마다 밝히는 sRGB 단계(0→3→0 왕복)다.
inline constexpr uint8 PropertyGridDepthTints[] = {0, 4, 6, 10};
// 펼침 화살표 최소 폭·왼쪽 여백, 이름 왼쪽 여백, 값 칸 여백(왼쪽 12, 오른쪽 2)이다.
inline constexpr float PropertyGridExpanderWidth = 12.0f;
inline constexpr float PropertyGridExpanderPadding = 2.0f;
inline constexpr float PropertyGridNamePadding = 2.0f;
inline constexpr Vec4 PropertyGridValuePadding{12, 0, 2, 0};
// 이름 뒤 확장(변환 배율 잠금 등) 왼쪽 여백이다(UE ComponentTransformDetails 253행).
inline constexpr float PropertyGridNameExtensionPadding = 4.0f;
// 오른쪽(되돌리기) 열 단추 여백이다(UE DetailsView.ExtensionToolBar.Button NormalPadding 2).
inline constexpr Vec4 PropertyGridRightPadding{2, 0, 2, 0};
// 분할선 손잡이 두께·판정 폭이다(보통·올림 모두 Recessed).
inline constexpr float PropertyGridSplitterThickness = 1.0f;
inline constexpr float PropertyGridSplitterHitSize = 5.0f;
// 범주 행: 화살표 왼쪽 2, 이름 왼쪽 4, 아래 여백 1이다.
inline constexpr float PropertyGridCategoryNamePadding = 4.0f;
inline constexpr float PropertyGridCategoryBottomPadding = 1.0f;
// 범주 색 띠 폭이다.
inline constexpr float PropertyGridCategoryStripe = 2.0f;
// 강조 테두리(HighlightItem) 두께다.
inline constexpr float PropertyGridHighlightBorder = 1.0f;
// 복사·붙여넣기 맥박 시간(초)이다.
inline constexpr double PropertyGridPulseSeconds = 0.5;
// 검색 줄 여백과 배열 값 칸 폭이다.
inline constexpr float PropertyGridSearchPadding = 6.0f;
inline constexpr float PropertyGridArrayValueWidth = 170.0f;
// 스크롤 막대 칸 폭(UE SDetailsView SBox WidthOverride 16 — DetailsViewStyle.h 306–311행)과 표
// 여백이다. 칸은 목록 막대 Reserve이고 막대(스타일 두께)는 칸 가운데다(38장·35.13).
inline constexpr float PropertyGridScrollBarWidth = 16.0f;
inline constexpr Vec4 PropertyGridTablePadding{0, 0, 0, 1};
// 검색 테두리(UE Searching.SearchActiveBorder — Primary 1 px) 두께다.
inline constexpr float PropertyGridSearchBorder = 1.0f;
// 빈 결과 문구 여백이다(UE SDetailsView.cpp 490행).
inline constexpr Vec4 PropertyGridEmptyMessagePadding{2, 24, 2, 2};
// 원소 이름 "Index" 와 "[n]" 사이 간격이다.
inline constexpr float PropertyGridIndexGap = 3.0f;
// 글자 크기다(UE PropertyWindow.NormalFont·BoldFont = FStyleFonts Small·SmallBold 8 — 96 DPI
// 포인트, 다른 글꼴 상수와 같은 단위: 화면에서는 약 10.7 px).
inline constexpr float PropertyGridFontSize = 8.0f;

// 문구다(UE 그대로).
inline constexpr StringView PropertyGridSearchHint = "Search";
inline constexpr StringView PropertyGridAdvancedLabel = "Advanced";
inline constexpr StringView PropertyGridShowAdvancedToolTip = "Show Advanced";
inline constexpr StringView PropertyGridHideAdvancedToolTip = "Hide Advanced";
inline constexpr StringView PropertyGridNoResults =
    "All results have been filtered.\nTry changing your active filters above.";
inline constexpr StringView PropertyGridMultipleValues = "Multiple Values";
inline constexpr StringView PropertyGridAddElementToolTip = "Add Element";
inline constexpr StringView PropertyGridClearElementsToolTip = "Remove All Elements";
inline constexpr StringView PropertyGridIndexLabel = "Index";

} // namespace rocks::ui
