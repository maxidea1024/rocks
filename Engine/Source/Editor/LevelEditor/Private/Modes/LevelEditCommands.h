#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <EditorViewport/Modes/EditorModeEdit.h>
#include <EditorViewport/Modes/EditorModeEditState.h>

namespace rocks::ui {

class CommandList;
class CommandSet;
class Element;

} // namespace rocks::ui

namespace rocks::editor {

class EditorModeManager;
class ShellTryoutState;

// 편집 명령 다섯(Delete·Cut·Copy·Paste·Duplicate)을 활성 모드에 먼저 묻는다(Docs/Design/
// RocksStrata/51-EditorModes.ko.md STD336). 레벨 viewport와 Outliner가 명령 목록에 같은 규칙으로
// 잇는다.
//
// - gizmo를 끄는 동안은 모두 꺼진다(편집이 gizmo의 Transaction에 섞인다).
// - 모드의 답이 Halt면 꺼지고, Process면 모드가 한다. Tryout 중에는 Process도 꺼진다.
// - Skip이면 Delete와 Duplicate는 원래 동작(deleteSelection, duplicateSelection)이고 나머지는
//   꺼진다.
//
// 사용 예(패널 — 명령 목록보다 먼저 선언한다):
//   edits_.Initialize({.owner = this, .modes = args_.modes, .tryout = args_.tryout,
//   .isDraggingGizmo = ...,
//                      .canDelete = ..., .deleteSelection = ...,
//                      .canDuplicate = ..., .duplicateSelection = ...});
//   auto mapped = edits_.Map(*list, *genericSet);
//
// 수명: 이 객체는 Map한 목록보다 오래 산다. 모드 관리자와 Tryout 상태는 이 객체보다 오래 산다.
class LevelEditCommands final {
public:
    struct Args {
        // 명령을 내는 요소다. 비우면 안 된다(계약). 모드가 창을 띄울 때 이 요소의 창 위에 띄운다.
        const ui::Element* owner = nullptr;
        // null이면 모드가 없다.
        EditorModeManager* modes = nullptr;
        const ShellTryoutState* tryout = nullptr;
        // 어느 viewport든 gizmo를 끄는 중인지다. 비면 거짓이다.
        Delegate<bool()> isDraggingGizmo{};
        Delegate<bool()> canDelete{};
        Delegate<void()> deleteSelection{};
        // 비면 Duplicate는 모드가 할 때만 켜진다.
        Delegate<bool()> canDuplicate{};
        Delegate<void()> duplicateSelection{};
    };

    LevelEditCommands() noexcept = default;
    LevelEditCommands(const LevelEditCommands&) = delete;
    LevelEditCommands& operator=(const LevelEditCommands&) = delete;

    void Initialize(Args&& args) noexcept;
    // set에 있는 편집 명령을 list에 잇는다. 오류는 CommandList::Map의 것이다.
    Result<void> Map(ui::CommandList& list, const ui::CommandSet& set) noexcept;

    bool CanRun(EditorModeEdit edit) const noexcept;
    // CanRun이 거짓이면 아무 일도 없다.
    void Run(EditorModeEdit edit) const noexcept;

private:
    // 모드와 gizmo의 답이다.
    EditorModeEditState State(EditorModeEdit edit) const noexcept;
    // 모드가 넘긴(Skip) 명령의 원래 동작이다.
    bool CanRunDefault(EditorModeEdit edit) const noexcept;
    void RunDefault(EditorModeEdit edit) const noexcept;

    Args args_;
};

} // namespace rocks::editor
