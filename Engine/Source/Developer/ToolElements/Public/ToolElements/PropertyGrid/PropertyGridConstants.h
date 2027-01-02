#pragma once

#include <Core/Math/Vector4.h>
#include <Localization/Loc.h>

// 디테일 격자 모양 값이다(Docs/Design/UiToolkit 35.3절 표 — UE 5.8 PropertyEditor·StarshipStyle).
namespace rocks::ui {

// 값 열 기본 비율·오른쪽(되돌리기) 열 최소 폭이다(이름 열 = 나머지).
inline constexpr float PropertyGridValueColumnRatio = 0.6f;
inline constexpr float PropertyGridRightColumnMinWidth = 22.0f;
// 범주·속성·고급 행의 칸 최소 높이와 그 아래에 더하는 구분선(GridLine)이다. 행 간격은 둘의 합
// 27이다.
inline constexpr float PropertyGridRowMinHeight = 26.0f;
inline constexpr float PropertyGridRowSeparator = 1.0f;
// 깊이 한 단계 들여쓰기(범주 바로 아래는 0)와 들여쓰기 띠 그림자 높이다.
inline constexpr float PropertyGridIndentWidth = 16.0f;
inline constexpr float PropertyGridIndentShadow = 2.0f;
// 행 바탕을 깊이마다 밝히는 sRGB 단계(0→3→0 왕복)다.
inline constexpr uint8 PropertyGridDepthTints[] = {0, 4, 6, 10};
// 펼침 화살표 최소 폭이다. 여백은 테마 키다(PropertyGridSpacing — 42.7절 UWS3b2).
inline constexpr float PropertyGridExpanderWidth = 12.0f;
// 분할선 손잡이 두께·판정 폭이다(보통·올림 모두 Recessed).
inline constexpr float PropertyGridSplitterThickness = 1.0f;
inline constexpr float PropertyGridSplitterHitSize = 5.0f;
// 범주 색 띠 폭이다.
inline constexpr float PropertyGridCategoryStripe = 2.0f;
// 강조 테두리(HighlightItem) 두께다.
inline constexpr float PropertyGridHighlightBorder = 1.0f;
// 복사·붙여넣기 맥박 시간(초)이다.
inline constexpr double PropertyGridPulseSeconds = 0.5;
// 스크롤 막대 칸 폭이다(UE SDetailsView SBox WidthOverride 16 — DetailsViewStyle.h 306–311행). 칸은
// 목록 막대 Reserve이고 막대(스타일 두께)는 칸 가운데다(38장·35.13).
inline constexpr float PropertyGridScrollBarWidth = 16.0f;
// 검색 테두리(UE Searching.SearchActiveBorder — Primary 1 px) 두께다.
inline constexpr float PropertyGridSearchBorder = 1.0f;
// 글자 크기다(UE PropertyWindow.NormalFont·BoldFont = FStyleFonts Small·SmallBold 8 — 96 DPI
// 포인트, 다른 글꼴 상수와 같은 단위: 화면에서는 약 10.7 px).
inline constexpr float PropertyGridFontSize = 8.0f;

// 표시 문구다(UE 원문 그대로 — 창 언어를 따른다, Docs/Design/Localization 9.2c절 LZ2c3c2).
inline constexpr TextLiteral PropertyGridAdvancedLabel =
    Loc("ToolElements.PropertyGrid.Advanced", "Advanced");
inline constexpr TextLiteral PropertyGridShowAdvancedToolTip =
    Loc("ToolElements.PropertyGrid.ShowAdvanced", "Show Advanced");
inline constexpr TextLiteral PropertyGridHideAdvancedToolTip =
    Loc("ToolElements.PropertyGrid.HideAdvanced", "Hide Advanced");
inline constexpr TextLiteral PropertyGridNoResults =
    Loc("ToolElements.PropertyGrid.NoResults",
        "All results have been filtered.\nTry changing your active filters above.");
inline constexpr TextLiteral PropertyGridMultipleValues =
    Loc("ToolElements.PropertyGrid.MultipleValues", "Multiple Values");
inline constexpr TextLiteral PropertyGridAddElementToolTip =
    Loc("ToolElements.PropertyGrid.AddElement", "Add Element");
inline constexpr TextLiteral PropertyGridClearElementsToolTip =
    Loc("ToolElements.PropertyGrid.ClearElements", "Remove All Elements");
// 원소 메뉴의 끼워 넣기다(지우기·복제는 ui::CommonText).
inline constexpr TextLiteral PropertyGridInsertElementLabel =
    Loc("ToolElements.PropertyGrid.Insert", "Insert");
inline constexpr TextLiteral PropertyGridIndexLabel =
    Loc("ToolElements.PropertyGrid.Index", "Index");
// 컨테이너 머리의 원소 수다(UE SPropertyEditorArray "{0} Array element(s)" — Count는 원소 수).
inline constexpr TextLiteral PropertyGridArrayCount =
    Loc("ToolElements.PropertyGrid.ArrayCount",
        "{Count, plural, one {# Array element} other {# Array elements}}",
        {.note = "Count is the number of elements in an array property."});
inline constexpr TextLiteral PropertyGridSetCount =
    Loc("ToolElements.PropertyGrid.SetCount",
        "{Count, plural, one {# Set element} other {# Set elements}}",
        {.note = "Count is the number of elements in a set property."});
inline constexpr TextLiteral PropertyGridMapCount =
    Loc("ToolElements.PropertyGrid.MapCount",
        "{Count, plural, one {# Map element} other {# Map elements}}",
        {.note = "Count is the number of elements in a map property."});
// 줄어든 이름의 툴팁이다(Name은 행 이름 전체, ToolTip은 행 툴팁).
inline constexpr TextLiteral PropertyGridNameWithToolTip =
    Loc("ToolElements.PropertyGrid.NameWithToolTip", "{Name}\n\n{ToolTip}",
        {.note = "Name is the full property name, shown because the row had to shorten it; ToolTip "
                 "is the property help text."});
// 행 툴팁에 안내 한 줄을 붙인 글이다(PropertyGridItem::toolTipNote — ToolTip은 필드 도움말, Note는
// 원본 안내).
inline constexpr TextLiteral PropertyGridToolTipWithNote =
    Loc("ToolElements.PropertyGrid.ToolTipWithNote", "{ToolTip}\n\n{Note}",
        {.note = "ToolTip is the property help text; Note is a short remark such as why the row "
                 "is read-only."});

} // namespace rocks::ui
