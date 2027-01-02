#pragma once

#include <UiCore/Styles/ActionButtonStyle.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/SegmentedControlStyle.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiCore/Styles/ToolBarStyle.h>

// 단계(StyleMetrics)로 핵심 스타일을 만드는 함수다(Docs/Design/UiToolkit 42.2절). Default*Style()은
// 기본 단계로 한 번 만든 값이고, AddCoreStyles(styles, metrics)는 받은 단계로 만들어 등록한다.
// 여백·반경 중 단계와 같은 값은 단계로 적고, UE에서 온 단계 밖 값(버튼 세로 1.5 등)과 모양
// 값(두께·도형 크기·막대 반 폭 반경)은 상수 그대로다.
namespace rocks::ui::detail {

ButtonStyle MakeButtonStyle(const StyleMetrics& metrics) noexcept;
ButtonStyle MakePrimaryButtonStyle(const StyleMetrics& metrics) noexcept;
ButtonStyle MakeSimpleButtonStyle(const StyleMetrics& metrics) noexcept;
ButtonStyle MakeSimpleLabelButtonStyle(const StyleMetrics& metrics) noexcept;
ButtonStyle MakePrimaryIconButtonStyle(const StyleMetrics& metrics) noexcept;
CheckBoxStyle MakeCheckBoxStyle(const StyleMetrics& metrics) noexcept;
CheckBoxStyle MakeTransparentCheckBoxStyle(const StyleMetrics& metrics) noexcept;
CheckBoxStyle MakeToggleButtonCheckBoxStyle(const StyleMetrics& metrics) noexcept;
CheckBoxStyle MakeBasicFilterButtonStyle(const StyleMetrics& metrics) noexcept;
CheckBoxStyle MakeToggleButtonCheckBoxAltStyle(const StyleMetrics& metrics) noexcept;
CheckBoxStyle MakeRadioButtonStyle(const StyleMetrics& metrics) noexcept;
DockTabStyle MakeDockTabStyle(const StyleMetrics& metrics) noexcept;
DockTabStyle MakeMajorDockTabStyle(const StyleMetrics& metrics) noexcept;
ComboButtonStyle MakeComboButtonStyle(const StyleMetrics& metrics) noexcept;
ComboButtonStyle MakeSimpleComboButtonStyle(const StyleMetrics& metrics) noexcept;
ComboBoxStyle MakeComboBoxStyle(const StyleMetrics& metrics) noexcept;
ComboBoxStyle MakeSimpleComboBoxStyle(const StyleMetrics& metrics) noexcept;
SpinBoxStyle MakeSpinBoxStyle(const StyleMetrics& metrics) noexcept;
SpinBoxStyle MakeDarkNumericEntrySpinBoxStyle(const StyleMetrics& metrics) noexcept;
ColorPickerStyle MakeColorPickerStyle(const StyleMetrics& metrics) noexcept;
ChartStyle MakeChartStyle(const StyleMetrics& metrics) noexcept;
CodeEditorStyle MakeCodeEditorStyle(const StyleMetrics& metrics) noexcept;
TableRowStyle MakeComboBoxRowStyle(const StyleMetrics& metrics) noexcept;
TableRowStyle MakeTableRowStyle() noexcept;
TableRowStyle MakeAlternatingTableRowStyle() noexcept;
TableRowStyle MakeSimpleTableRowStyle() noexcept;
EditableTextBoxStyle MakeEditableTextBoxStyle(const StyleMetrics& metrics) noexcept;
SearchBoxStyle MakeSearchBoxStyle(const StyleMetrics& metrics) noexcept;
SegmentedControlStyle MakeSegmentedControlStyle(const StyleMetrics& metrics) noexcept;
CheckBoxStyle MakeSegmentedComboSoloStyle(const StyleMetrics& metrics) noexcept;
CheckBoxStyle MakeSegmentedComboLeftStyle(const StyleMetrics& metrics) noexcept;
ComboBoxStyle MakeSegmentedComboRightStyle(const StyleMetrics& metrics) noexcept;
ButtonStyle MakeBreadcrumbButtonStyle(const StyleMetrics& metrics) noexcept;
HeaderRowStyle MakeHeaderRowStyle(const StyleMetrics& metrics) noexcept;
ScrollBarStyle MakeScrollBarStyle(const StyleMetrics& metrics) noexcept;
ExpandableAreaStyle MakeExpandableAreaStyle(const StyleMetrics& metrics) noexcept;
NoticeBoxStyle MakeNoticeBoxStyle(const StyleMetrics& metrics) noexcept;
DropTargetStyle MakeDropTargetStyle(const StyleMetrics& metrics) noexcept;
OutputLogStyle MakeOutputLogStyle(const StyleMetrics& metrics) noexcept;
MarkdownStyle MakeMarkdownStyle(const StyleMetrics& metrics) noexcept;
ToolTipStyle MakeToolTipStyle(const StyleMetrics& metrics) noexcept;
MenuStyle MakeMenuStyle(const StyleMetrics& metrics) noexcept;
MenuBarStyle MakeMenuBarStyle(const StyleMetrics& metrics) noexcept;
WindowStyle MakeWindowStyle(const StyleMetrics& metrics) noexcept;
ActionButtonStyle MakeActionButtonStyle(const StyleMetrics& metrics, ActionButtonKind kind,
                                        bool combo) noexcept;
ToolBarStyle MakeToolBarStyle(const StyleMetrics& metrics) noexcept;
ToolBarStyle MakeSlimToolBarStyle(const StyleMetrics& metrics) noexcept;
// "StatusBarToolBar"(StarshipCoreStyle.cpp 1982–1989행).
ToolBarStyle MakeStatusBarToolBarStyle(const StyleMetrics& metrics) noexcept;

// backplate 칸 종류다(UE BackplateLeft·LeftPlay·Center·CenterStop·Right·RightCombo).
enum class BackplateToolBarKind : uint8 {
    Left,
    LeftPlay,
    Center,
    CenterStop,
    Right,
    RightCombo
};

// 플레이 묶음 backplate 칸 스타일이다(Docs/Design/RocksStrata 44.4.1 3 — UE StarshipStyle.cpp
// 6173–6282행, 바탕은 라벨을 끈 SlimToolBar = UE AssetEditorToolbar).
ToolBarStyle MakeBackplateToolBarStyle(const StyleMetrics& metrics,
                                       BackplateToolBarKind kind) noexcept;

// 편집 모드 콤보 칸 스타일이다(EditorModesToolBarStyleName).
ToolBarStyle MakeEditorModesToolBarStyle(const StyleMetrics& metrics) noexcept;

// 뷰포트 툴바 스타일 종류다(UE "ViewportToolbar"와 변형 — Docs/Design/RocksStrata 44.4.7절).
enum class ViewportToolBarKind : uint8 {
    Normal,
    Raised,
    TransformTools,
    TransformToolsRaised,
    WarningRaised
};

ToolBarStyle MakeViewportToolBarStyle(const StyleMetrics& metrics,
                                      ViewportToolBarKind kind) noexcept;

} // namespace rocks::ui::detail
