#pragma once

#include "LevelSelection.h"

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <UiCore/KeyChord.h>

namespace rocks::ui {
class CommandSet;
} // namespace rocks::ui

// 레벨 편집 명령 셋 "LevelEditor"의 정의다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md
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

// Detach 명령 글·설명이다(36.3절 19 — UE LevelEditorActions.cpp 4539행, 단축키 없음).
inline constexpr TextLiteral LevelEditorDetachLabelText =
    Loc("LevelEditor.Commands.DetachFromParent", "Detach");
inline constexpr TextLiteral LevelEditorDetachDescriptionText =
    Loc("LevelEditor.Commands.DetachFromParentToolTip", "Detach the actor from its parent");

// set에 선택 명령과 Detach를 정의한다(이미 정의돼 있으면 그대로 — 모듈을 다시 시작해도 같은
// 정의). 오류는 ui::CommandSet::Add의 것이다.
Result<void> DefineLevelEditorCommands(ui::CommandSet& set) noexcept;

} // namespace rocks::editor
