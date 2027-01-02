#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// LevelEditor 모듈 이름이다(호스트 기능 모듈 목록 — Docs/Design/RocksStrata 24장 STD63).
inline constexpr StringView LevelEditorModuleName = "LevelEditor";
// Outliner 패널 ID다(배치 저장·다른 패널의 PanelPlacement::relativeTo — 표시 이름과 분리).
inline constexpr StringView OutlinerPanelId = "Outliner";
// Modes 패널 ID다(활성 편집 모드의 설정 — Docs/Design/RocksStrata 51.7절).
inline constexpr StringView EditorModesPanelId = "EditorModes";
// Outliner 문맥 메뉴 이름이다(메뉴 등록부 — Docs/Design/RocksStrata 25장 STD82, UE
// LevelEditor.LevelEditorSceneOutliner.ContextMenu). 다른 모듈이 이 이름에 묶음·항목을 더한다.
inline constexpr StringView OutlinerContextMenuName = "LevelEditor.Outliner.ContextMenu";
// 레벨 viewport에서 오른쪽을 눌러 여는 메뉴 둘이다(Docs/Design/RocksStrata 42.13절 — UE
// LevelEditor.ActorContextMenu와 LevelEditor.EmptySelectionContextMenu). 앞의 것은 고른 Actor가
// 있을 때, 뒤의 것은 없을 때다. 다른 모듈이 이 이름에 묶음·항목을 더한다.
inline constexpr StringView LevelEditorActorMenuName = "LevelEditor.ActorContextMenu";
inline constexpr StringView LevelEditorEmptySelectionMenuName =
    "LevelEditor.EmptySelectionContextMenu";
// 주 메뉴 Select 이름이다(36장 36.3절 18 — UE LevelEditor.MainMenu.Select). LevelEditor가 등록해
// 셸 주 메뉴 막대 Help 앞에 단다.
inline constexpr StringView LevelEditorSelectMenuName = "LevelEditor.MainMenu.Select";
// 주 툴바 Sparks 콤보가 여는 메뉴 이름이다(41장 41.6절 1 — UE
// LevelEditor.LevelEditorToolBar.OpenBlueprint). 묶음은 Level Scripts(`LevelScripts` —
// Docs/Design/LevelScript 11.10절), Project Settings(`ProjectSettingsClasses` — 41.6절 3), World
// Override(`WorldSettingsClasses`) 순이다.
inline constexpr StringView LevelEditorSparksMenuName = "LevelEditor.MainToolBar.Sparks";
inline constexpr StringView LevelEditorLevelScriptSection = "LevelScripts";
inline constexpr StringView LevelEditorProjectSettingsSection = "ProjectSettingsClasses";
inline constexpr StringView LevelEditorWorldOverrideSection = "WorldSettingsClasses";

// 레벨 편집 명령 셋 이름이다(36.3절 18 — UE binding context "LevelEditor"). 부모는
// Strata.Generic이다.
inline constexpr StringView LevelEditorCommandSetName = "LevelEditor";
// 명령 id 영역이다("LVLEDITR" — 사용자 단축키 파일이 id로 가리키므로 바꾸지 않는다).
inline constexpr uint64 LevelEditorCommandDomain = 0x4C564C4544495452ull;
// 선택 명령이다(UE FLevelEditorCommands SelectNone·InvertSelection·SelectImmediateChildren·
// SelectAllDescendants·SelectAllActorsOfSameClass).
inline constexpr Guid LevelEditorSelectNoneCommand{LevelEditorCommandDomain, 1};
inline constexpr Guid LevelEditorInvertSelectionCommand{LevelEditorCommandDomain, 2};
inline constexpr Guid LevelEditorSelectImmediateChildrenCommand{LevelEditorCommandDomain, 3};
inline constexpr Guid LevelEditorSelectAllDescendantsCommand{LevelEditorCommandDomain, 4};
inline constexpr Guid LevelEditorSelectAllOfSameClassCommand{LevelEditorCommandDomain, 5};
// 고른 Actor를 부모에서 뗀다(36.3절 19 — UE FLevelEditorCommands::DetachFromParent).
inline constexpr Guid LevelEditorDetachCommand{LevelEditorCommandDomain, 6};
// 고른 Actor가 참조하는 에셋을 Asset Browser에서 고른다(36.3절 20 — UE
// FGlobalEditorCommonCommands::FindInContentBrowser).
inline constexpr Guid LevelEditorBrowseToAssetCommand{LevelEditorCommandDomain, 7};
// 그 에셋을 연다(여럿이면 먼저 묻는다 — UE FLevelEditorCommands::EditAsset).
inline constexpr Guid LevelEditorEditAssetCommand{LevelEditorCommandDomain, 8};
// 그 에셋을 묻지 않고 모두 연다(UE FLevelEditorCommands::EditAssetNoConfirmMultiple).
inline constexpr Guid LevelEditorEditAssetsCommand{LevelEditorCommandDomain, 9};
// 보이기 명령이다(Docs/Design/RocksStrata 44.4.2절 5 — UE FLevelEditorCommands
// ToggleSelectedVisibility·HideSelected·ShowSelected·ToggleSelectedHierarchyVisibility·
// HideSelectedHierarchy·ShowSelectedHierarchy·ShowSelectedOnly·ShowAll).
inline constexpr Guid LevelEditorToggleSelectedVisibilityCommand{LevelEditorCommandDomain, 10};
inline constexpr Guid LevelEditorHideSelectedCommand{LevelEditorCommandDomain, 11};
inline constexpr Guid LevelEditorShowSelectedCommand{LevelEditorCommandDomain, 12};
inline constexpr Guid LevelEditorToggleSelectedHierarchyVisibilityCommand{LevelEditorCommandDomain,
                                                                          13};
inline constexpr Guid LevelEditorHideSelectedHierarchyCommand{LevelEditorCommandDomain, 14};
inline constexpr Guid LevelEditorShowSelectedHierarchyCommand{LevelEditorCommandDomain, 15};
inline constexpr Guid LevelEditorShowOnlySelectedCommand{LevelEditorCommandDomain, 16};
inline constexpr Guid LevelEditorShowAllCommand{LevelEditorCommandDomain, 17};
// 레벨 viewport의 navmesh 표시를 뒤집는다(Docs/Design/RocksStrata 37.19절 — UE show flag
// Navigation).
inline constexpr Guid LevelEditorToggleNavigationCommand{LevelEditorCommandDomain, 18};
// 도는 게임에서 고른 Actor의 값을 편집 레벨에 남긴다(Docs/Design/RocksStrata 54.7절 — UE
// FLevelEditorCommands::KeepSimulationChanges).
inline constexpr Guid LevelEditorKeepSimulationChangesCommand{LevelEditorCommandDomain, 19};
// viewport 메뉴의 View Options 명령이다(Docs/Design/RocksStrata 42.13절 — UE FLevelEditorCommands
// GoHere·SnapCameraToObject·SnapObjectToCamera).
inline constexpr Guid LevelEditorGoHereCommand{LevelEditorCommandDomain, 20};
inline constexpr Guid LevelEditorMoveCameraToObjectCommand{LevelEditorCommandDomain, 21};
inline constexpr Guid LevelEditorMoveObjectToCameraCommand{LevelEditorCommandDomain, 22};

// 편집 모드를 켜는 명령 셋이다(51.6절 — UE FLevelEditorModesCommands). 명령 id는 모드를 등록하는
// 쪽이 준다(EditorModeDesc::command). 부모는 Strata.Generic이다.
inline constexpr StringView LevelEditorModesCommandSetName = "LevelEditor.Modes";
// 주 툴바의 모드 콤보가 여는 메뉴와 모드 목록 묶음이다(UE EditorModes 절).
inline constexpr StringView LevelEditorModesMenuName = "LevelEditor.ModesMenu";
inline constexpr StringView LevelEditorModesMenuSection = "EditorModes";

// 레벨 viewport의 View Modes 메뉴 끝에 채우는 메뉴다. 다른 모듈이 자기 보기 항목을 더한다(예: 지형
// 편집기의 Visualizers — Docs/Design/Terrain 7.9.7절).
inline constexpr StringView LevelViewportViewModesMenuName = "LevelEditor.Viewport.ViewModes";

} // namespace rocks::editor
