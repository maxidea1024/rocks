#pragma once

#include "LevelSelection.h"
#include "LevelVisibility.h"

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <UiCore/KeyChord.h>

namespace rocks::ui {
class CommandSet;
} // namespace rocks::ui

// 레벨 편집 명령 셋 "LevelEditor"의 정의다(Docs/Design/RocksStrata
// 36.3절 18 — UE FLevelEditorCommands, LevelEditorActions.cpp 4597–4602행). 모듈이 셋을 정의해
// 등록하고 주 메뉴 Select·Outliner 키가 같은 명령을 쓴다.
namespace rocks::editor {

// 단축키 표 범주다.
inline constexpr TextLiteral LevelEditorCommandsCategoryText =
    Loc("LevelEditor.Commands.Category", "Level Editor");

// 선택 명령 한 줄이다(정의와 선택 종류).
struct LevelEditorSelectionCommand {
    Guid id;
    TextLiteral label;
    TextLiteral description;
    ui::KeyChord chord;
    LevelSelectionKind kind;
};

// 선택 명령 전부다(UE와 같은 글·설명·기본 단축키).
inline constexpr LevelEditorSelectionCommand LevelEditorSelectionCommands[] = {
    {LevelEditorSelectNoneCommand,
     Loc("LevelEditor.Commands.SelectNone", "Unselect All"),
     Loc("LevelEditor.Commands.SelectNoneToolTip", "Unselects all actors"),
     {.key = input::Key::Escape},
     LevelSelectionKind::None},
    {LevelEditorInvertSelectionCommand,
     Loc("LevelEditor.Commands.InvertSelection", "Invert Selection"),
     Loc("LevelEditor.Commands.InvertSelectionToolTip", "Inverts the current selection"),
     {},
     LevelSelectionKind::Invert},
    {LevelEditorSelectImmediateChildrenCommand,
     Loc("LevelEditor.Commands.SelectImmediateChildren", "Select Immediate Children"),
     Loc("LevelEditor.Commands.SelectImmediateChildrenToolTip",
         "Selects immediate children of the current selection"),
     {.key = input::Key::D, .control = true, .alt = true},
     LevelSelectionKind::ImmediateChildren},
    {LevelEditorSelectAllDescendantsCommand,
     Loc("LevelEditor.Commands.SelectAllDescendants", "Select All Descendants"),
     Loc("LevelEditor.Commands.SelectAllDescendantsToolTip",
         "Selects all descendants of the current selection"),
     {.key = input::Key::D, .shift = true, .control = true},
     LevelSelectionKind::AllDescendants},
    {LevelEditorSelectAllOfSameClassCommand,
     Loc("LevelEditor.Commands.SelectAllOfSameClass", "Select All Actors of Same Class"),
     Loc("LevelEditor.Commands.SelectAllOfSameClassToolTip",
         "Selects all the actors that have the same class"),
     {.key = input::Key::A, .shift = true, .control = true},
     LevelSelectionKind::SameClass},
};

// 보이기 명령 한 줄이다(정의와 종류).
struct LevelEditorVisibilityCommand {
    Guid id;
    TextLiteral label;
    TextLiteral description;
    ui::KeyChord chord;
    LevelVisibilityKind kind;
};

// 보이기 명령 전부다(44.4.2절 5 — UE와 같은 글·설명·기본 단축키, 문맥 메뉴 Visibility 차례).
inline constexpr LevelEditorVisibilityCommand LevelEditorVisibilityCommands[] = {
    {LevelEditorToggleSelectedVisibilityCommand,
     Loc("LevelEditor.Commands.ToggleSelectedVisibility", "Toggle Selected Visibility"),
     Loc("LevelEditor.Commands.ToggleSelectedVisibilityToolTip",
         "Hides or shows the selected items"),
     {},
     LevelVisibilityKind::ToggleSelected},
    {LevelEditorHideSelectedCommand,
     Loc("LevelEditor.Commands.HideSelected", "Hide Selected"),
     Loc("LevelEditor.Commands.HideSelectedToolTip", "Hides the selected items"),
     {},
     LevelVisibilityKind::HideSelected},
    {LevelEditorShowSelectedCommand,
     Loc("LevelEditor.Commands.ShowSelected", "Show Selected"),
     Loc("LevelEditor.Commands.ShowSelectedToolTip", "Shows the selected items"),
     {},
     LevelVisibilityKind::ShowSelected},
    {LevelEditorToggleSelectedHierarchyVisibilityCommand,
     Loc("LevelEditor.Commands.ToggleSelectedHierarchyVisibility",
         "Toggle Selected Hierarchy Visibility"),
     Loc("LevelEditor.Commands.ToggleSelectedHierarchyVisibilityToolTip",
         "Hides or shows the selected items and their children"),
     {.key = input::Key::H},
     LevelVisibilityKind::ToggleSelectedHierarchy},
    {LevelEditorHideSelectedHierarchyCommand,
     Loc("LevelEditor.Commands.HideSelectedHierarchy", "Hide Selected Hierarchy"),
     Loc("LevelEditor.Commands.HideSelectedHierarchyToolTip",
         "Hides the selected items and their children"),
     {},
     LevelVisibilityKind::HideSelectedHierarchy},
    {LevelEditorShowSelectedHierarchyCommand,
     Loc("LevelEditor.Commands.ShowSelectedHierarchy", "Show Selected Hierarchy"),
     Loc("LevelEditor.Commands.ShowSelectedHierarchyToolTip",
         "Shows the selected items and their children"),
     {.key = input::Key::H, .shift = true},
     LevelVisibilityKind::ShowSelectedHierarchy},
    {LevelEditorShowOnlySelectedCommand,
     Loc("LevelEditor.Commands.ShowOnlySelected", "Show Only Selected"),
     Loc("LevelEditor.Commands.ShowOnlySelectedToolTip", "Shows only the selected items"),
     {},
     LevelVisibilityKind::ShowOnlySelected},
    {LevelEditorShowAllCommand,
     Loc("LevelEditor.Commands.ShowAll", "Show All"),
     Loc("LevelEditor.Commands.ShowAllToolTip", "Shows all items"),
     {.key = input::Key::H, .control = true},
     LevelVisibilityKind::ShowAll},
};

// Actor 메뉴 명령 한 줄이다(정의만 — 실행은 Outliner와 레벨 viewport의 명령 목록이 매핑한다).
struct LevelEditorActorCommand {
    Guid id;
    TextLiteral label;
    TextLiteral description;
    ui::KeyChord chord;
};

// Detach 명령 글·설명이다(36.3절 19 — UE LevelEditorActions.cpp 4539행, 단축키 없음).
inline constexpr TextLiteral LevelEditorDetachLabelText =
    Loc("LevelEditor.Commands.DetachFromParent", "Detach");
inline constexpr TextLiteral LevelEditorDetachDescriptionText =
    Loc("LevelEditor.Commands.DetachFromParentToolTip", "Detach the actor from its parent");

// Actor 메뉴 명령 전부다(UE와 같은 글·설명·기본 단축키 — Asset Options는 36.3절 20, UE
// GlobalEditorCommonCommands.cpp 56행·LevelEditorActions.cpp 4466–4467행. Content Browser는
// Asset Browser로 바꾼다. Keep Simulation Changes는 54.7절, UE 4647행).
inline constexpr LevelEditorActorCommand LevelEditorActorCommands[] = {
    {LevelEditorDetachCommand, LevelEditorDetachLabelText, LevelEditorDetachDescriptionText, {}},
    {LevelEditorBrowseToAssetCommand,
     Loc("LevelEditor.Commands.FindInContentBrowser", "Browse to Asset(s)"),
     Loc("LevelEditor.Commands.FindInContentBrowserToolTip",
         "Browses and selects the associated asset(s) in the most recently used Asset Browser "
         "(summoning one if necessary)"),
     {.key = input::Key::B, .control = true}},
    {LevelEditorEditAssetCommand,
     Loc("LevelEditor.Commands.EditAsset", "Edit Asset"),
     Loc("LevelEditor.Commands.EditAssetToolTip",
         "Edits the asset associated with the selected actor"),
     {.key = input::Key::E, .control = true}},
    {LevelEditorEditAssetsCommand,
     Loc("LevelEditor.Commands.EditAssetNoConfirmMultiple", "Edit Multiple Assets"),
     Loc("LevelEditor.Commands.EditAssetNoConfirmMultipleToolTip",
         "Edits multiple assets associated with the selected actor without a confirmation "
         "prompt"),
     {.key = input::Key::E, .shift = true, .control = true}},
    {LevelEditorKeepSimulationChangesCommand,
     Loc("LevelEditor.Commands.KeepSimulationChanges", "Keep Simulation Changes"),
     Loc("LevelEditor.Commands.KeepSimulationChangesToolTip",
         "Saves the changes made to this actor in Simulate mode to the actor's default state."),
     {.key = input::Key::K}},
    {LevelEditorGoHereCommand,
     Loc("LevelEditor.Commands.GoHere", "Go Here"),
     Loc("LevelEditor.Commands.GoHereToolTip", "Moves the camera to the current mouse position"),
     {}},
    {LevelEditorMoveCameraToObjectCommand,
     Loc("LevelEditor.Commands.SnapCameraToObject", "Move Camera to Object"),
     Loc("LevelEditor.Commands.SnapCameraToObjectToolTip",
         "Move the current camera to match the location and rotation of the selected object."),
     {}},
    {LevelEditorMoveObjectToCameraCommand,
     Loc("LevelEditor.Commands.SnapObjectToCamera", "Move Object to Camera"),
     Loc("LevelEditor.Commands.SnapObjectToCameraToolTip",
         "Move the selected object to match the location and rotation of the current camera."),
     {}},
};

// Show 메뉴의 표시 명령 한 줄이다(정의만 — 실행은 레벨 viewport 패널이 묶는다).
struct LevelEditorShowFlagCommand {
    Guid id;
    TextLiteral label;
    TextLiteral description;
    ui::KeyChord chord;
};

// 표시 명령 전부다(37.19절 STD378 — UE show flag "Navigation"과 기본 단축키 P).
inline constexpr LevelEditorShowFlagCommand LevelEditorShowFlagCommands[] = {
    {LevelEditorToggleNavigationCommand,
     Loc("LevelEditor.Commands.ShowNavigation", "Navigation"),
     Loc("LevelEditor.Commands.ShowNavigationToolTip", "Show Navigation"),
     {.key = input::Key::P}},
};

// set에 선택 명령·보이기 명령·Actor 메뉴 명령·표시 명령을 정의한다(이미 정의돼 있으면 그대로 —
// 모듈을 다시 시작해도 같은 정의). 오류는 ui::CommandSet::Add의 것이다.
Result<void> DefineLevelEditorCommands(ui::CommandSet& set) noexcept;

} // namespace rocks::editor
