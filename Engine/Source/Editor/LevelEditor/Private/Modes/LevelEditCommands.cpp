#include "LevelEditCommands.h"

#include <Base/Guid.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

struct LevelEditCommand {
    Guid id;
    EditorModeEdit edit;
};

constexpr LevelEditCommand LevelEditCommandTable[] = {
    {GenericDeleteCommand, EditorModeEdit::Delete},
    {GenericCutCommand, EditorModeEdit::Cut},
    {GenericCopyCommand, EditorModeEdit::Copy},
    {GenericPasteCommand, EditorModeEdit::Paste},
    {GenericDuplicateCommand, EditorModeEdit::Duplicate},
};

} // namespace

void LevelEditCommands::Initialize(Args&& args) noexcept {
    args_ = Move(args);
}

Result<void> LevelEditCommands::Map(ui::CommandList& list, const ui::CommandSet& set) noexcept {
    for (const LevelEditCommand& command : LevelEditCommandTable) {
        if (set.Find(command.id) == nullptr) {
            continue;
        }

        const EditorModeEdit edit = command.edit;
        auto mapped = list.Map(
            command.id,
            {.execute = Delegate<void()>::CreateLambda([this, edit]() noexcept { Run(edit); }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([this, edit]() noexcept { return CanRun(edit); })});
        if (!mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

EditorModeEditState LevelEditCommands::State(EditorModeEdit edit) const noexcept {
    if (args_.isDraggingGizmo.IsBound() && args_.isDraggingGizmo.Execute()) {
        return EditorModeEditState::Halt;
    }

    const EditorMode* mode = args_.modes != nullptr ? args_.modes->Active() : nullptr;
    const EditorModeEditState state =
        mode != nullptr ? mode->EditCommandState(edit) : EditorModeEditState::Skip;
    const bool isTryout = args_.tryout != nullptr && args_.tryout->IsTryoutInProgress();
    return state == EditorModeEditState::Process && isTryout ? EditorModeEditState::Halt : state;
}

bool LevelEditCommands::CanRun(EditorModeEdit edit) const noexcept {
    switch (State(edit)) {
    case EditorModeEditState::Process:
        return true;
    case EditorModeEditState::Skip:
        return edit == EditorModeEdit::Delete && args_.canDelete.IsBound() &&
               args_.canDelete.Execute();
    case EditorModeEditState::Halt:
        break;
    }

    return false;
}

void LevelEditCommands::Run(EditorModeEdit edit) const noexcept {
    if (!CanRun(edit)) {
        return;
    }

    if (State(edit) == EditorModeEditState::Skip) {
        args_.deleteSelection.ExecuteIfBound();
        return;
    }

    {
        EditorModeCall call(*args_.modes);
        call.Mode()->RunEditCommand(edit);
    }

    // 명령은 viewport 입력 밖에서도 온다. 모드의 표시와 Tick 여부를 다시 보게 한다.
    args_.modes->RequestUpdate();
}

} // namespace rocks::editor
