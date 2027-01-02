#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>

namespace rocks::plant {

// 식물 그래프 편집기의 셸 등록 이름과 탭·명령 id다(Docs/Design/Foliage 21.3절). 사용자 배치 파일과
// 단축키 파일이 가리키므로 바꾸지 않는다. 다른 모듈이 이 편집기의 툴바에 항목을 더할 때 쓴다.
inline constexpr StringView PlantGraphEditorName = "PlantGraphEditor";
inline constexpr StringView PlantGraphEditorPreviewTab = "PlantGraphEditor.Preview";
inline constexpr StringView PlantGraphEditorGraphTab = "PlantGraphEditor.Graph";
inline constexpr StringView PlantGraphEditorDetailsTab = "PlantGraphEditor.Details";
inline constexpr StringView PlantGraphEditorPaletteTab = "PlantGraphEditor.Palette";
inline constexpr StringView PlantGraphEditorFindResultsTab = "PlantGraphEditor.FindResults";
inline constexpr StringView PlantGraphEditorMessagesTab = "PlantGraphEditor.Messages";
inline constexpr StringView PlantGraphEditorDataTableTab = "PlantGraphEditor.DataTable";
inline constexpr StringView PlantGraphEditorParametersTab = "PlantGraphEditor.Parameters";
inline constexpr StringView PlantGraphEditorPreviewSceneTab = "PlantGraphEditor.PreviewScene";

// 명령 셋이다(부모는 GraphEditor 셋).
inline constexpr StringView PlantGraphEditorCommandSetName = "Strata.PlantGraphEditor";
// 명령 id 영역이다("PLANTGRF").
inline constexpr uint64 PlantGraphEditorCommandDomain = 0x504C414E54475246ull;
// 기억한 결과와 읽은 메시를 버리고 처음부터 계산한다.
inline constexpr Guid PlantGraphEditorRegenerateCommand{PlantGraphEditorCommandDomain, 1};
// 도는 계산을 멈춘다.
inline constexpr Guid PlantGraphEditorStopCommand{PlantGraphEditorCommandDomain, 2};
inline constexpr Guid PlantGraphEditorFindCommand{PlantGraphEditorCommandDomain, 3};
// Export 노드를 보기 가운데에 두고 고른다. 없으면 원점이다.
inline constexpr Guid PlantGraphEditorHomeCommand{PlantGraphEditorCommandDomain, 4};
inline constexpr Guid PlantGraphEditorCurveWiresCommand{PlantGraphEditorCommandDomain, 5};
inline constexpr Guid PlantGraphEditorLineWiresCommand{PlantGraphEditorCommandDomain, 6};
// 다른 노드를 골라도 지금 보는 노드의 결과를 보인다.
inline constexpr Guid PlantGraphEditorLockPreviewCommand{PlantGraphEditorCommandDomain, 7};
// 미리보기에서 보일 것을 켜고 끈다.
inline constexpr Guid PlantGraphEditorShowTrunkCommand{PlantGraphEditorCommandDomain, 8};
inline constexpr Guid PlantGraphEditorShowLeavesCommand{PlantGraphEditorCommandDomain, 9};
inline constexpr Guid PlantGraphEditorShowSkeletonCommand{PlantGraphEditorCommandDomain, 10};
inline constexpr Guid PlantGraphEditorShowBonesCommand{PlantGraphEditorCommandDomain, 11};
inline constexpr Guid PlantGraphEditorShowBoundsCommand{PlantGraphEditorCommandDomain, 12};
// 자주 쓰는 조합으로 바꾼다.
inline constexpr Guid PlantGraphEditorViewFinalCommand{PlantGraphEditorCommandDomain, 13};
inline constexpr Guid PlantGraphEditorViewTrunkOnlyCommand{PlantGraphEditorCommandDomain, 14};
inline constexpr Guid PlantGraphEditorViewSkeletonCommand{PlantGraphEditorCommandDomain, 15};
inline constexpr Guid PlantGraphEditorViewBonesCommand{PlantGraphEditorCommandDomain, 16};
inline constexpr Guid PlantGraphEditorShowPersonCommand{PlantGraphEditorCommandDomain, 17};
inline constexpr Guid PlantGraphEditorShowRulerCommand{PlantGraphEditorCommandDomain, 18};
// 뼈대를 무엇으로 칠할지 고른다.
inline constexpr Guid PlantGraphEditorColorByNoneCommand{PlantGraphEditorCommandDomain, 19};
inline constexpr Guid PlantGraphEditorColorByRadiusCommand{PlantGraphEditorCommandDomain, 20};
inline constexpr Guid PlantGraphEditorColorByLengthFromRootCommand{PlantGraphEditorCommandDomain,
                                                                   21};
inline constexpr Guid PlantGraphEditorColorByGenerationCommand{PlantGraphEditorCommandDomain, 22};
inline constexpr Guid PlantGraphEditorColorByAgeCommand{PlantGraphEditorCommandDomain, 23};
inline constexpr Guid PlantGraphEditorColorByLightCommand{PlantGraphEditorCommandDomain, 24};
inline constexpr Guid PlantGraphEditorColorByEthyleneCommand{PlantGraphEditorCommandDomain, 25};
// 내보내기 창을 연다.
inline constexpr Guid PlantGraphEditorExportCommand{PlantGraphEditorCommandDomain, 26};
// 점의 값과 눈의 방향을 미리보기에 그린다.
inline constexpr Guid PlantGraphEditorShowValueTextCommand{PlantGraphEditorCommandDomain, 27};
inline constexpr Guid PlantGraphEditorShowValueSpheresCommand{PlantGraphEditorCommandDomain, 28};
inline constexpr Guid PlantGraphEditorDirectionNoneCommand{PlantGraphEditorCommandDomain, 29};
inline constexpr Guid PlantGraphEditorDirectionGrowthCommand{PlantGraphEditorCommandDomain, 30};
inline constexpr Guid PlantGraphEditorDirectionSideBudCommand{PlantGraphEditorCommandDomain, 31};
inline constexpr Guid PlantGraphEditorDirectionLightCommand{PlantGraphEditorCommandDomain, 32};
inline constexpr Guid PlantGraphEditorDirectionGuideCommand{PlantGraphEditorCommandDomain, 33};
inline constexpr Guid PlantGraphEditorAutomaticRangeCommand{PlantGraphEditorCommandDomain, 34};
// 인스턴스가 쓰는 그래프를 연다.
inline constexpr Guid PlantGraphEditorOpenGraphCommand{PlantGraphEditorCommandDomain, 35};

inline constexpr StringView PlantGraphEditorToolBarName = "AssetEditor.PlantGraphEditor.ToolBar";
inline constexpr StringView PlantGraphEditorPlantSection = "Plant";
inline constexpr StringView PlantGraphEditorGraphSection = "Graph";
inline constexpr StringView PlantGraphEditorWiresMenuName =
    "AssetEditor.PlantGraphEditor.ToolBar.Wires";
inline constexpr StringView PlantGraphEditorShowMenuName =
    "AssetEditor.PlantGraphEditor.ToolBar.Show";
inline constexpr StringView PlantGraphEditorShowViewsSection = "Views";
inline constexpr StringView PlantGraphEditorShowPartsSection = "Parts";
inline constexpr StringView PlantGraphEditorColorMenuName =
    "AssetEditor.PlantGraphEditor.ToolBar.Show.Color";
inline constexpr StringView PlantGraphEditorColorSection = "Color";
// 색의 범위다. 창이 채운다.
inline constexpr StringView PlantGraphEditorRangeSection = "Range";
inline constexpr StringView PlantGraphEditorShowValuesSection = "Values";
// 보는 노드의 출력이 여럿일 때만 차는 Show 메뉴의 절이다.
inline constexpr StringView PlantGraphEditorOutputSection = "Output";
inline constexpr StringView PlantGraphEditorDirectionMenuName =
    "AssetEditor.PlantGraphEditor.ToolBar.Show.Direction";
inline constexpr StringView PlantGraphEditorDirectionSection = "Direction";
inline constexpr StringView PlantGraphEditorWireShapeSection = "WireShape";

// 인스턴스 편집기다(21.9절). 명령과 Show 메뉴는 그래프 편집기의 것을 쓴다.
inline constexpr StringView PlantInstanceEditorName = "PlantGraphInstanceEditor";
inline constexpr StringView PlantInstanceEditorPreviewTab = "PlantGraphInstanceEditor.Preview";
inline constexpr StringView PlantInstanceEditorDetailsTab = "PlantGraphInstanceEditor.Details";
inline constexpr StringView PlantInstanceEditorMessagesTab = "PlantGraphInstanceEditor.Messages";
inline constexpr StringView PlantInstanceEditorPreviewSceneTab =
    "PlantGraphInstanceEditor.PreviewScene";
inline constexpr StringView PlantInstanceEditorToolBarName =
    "AssetEditor.PlantGraphInstanceEditor.ToolBar";

} // namespace rocks::plant
