#include "LevelEditCommands.h"

#include <Base/Guid.h>
#include <Core/Assert.h>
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
    ROCKS_ASSERT(args.owner != nullptr);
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
    // gizmo를 끄는 동안과 Tryout 중에는 모드에 묻지 않고 끈다(STD336).
    if ((args_.isDraggingGizmo.IsBound() && args_.isDraggingGizmo.Execute()) ||
        (args_.tryout != nullptr && args_.tryout->IsTryoutInProgress())) {
        return EditorModeEditState::Halt;
    }

    const EditorMode* mode = args_.modes != nullptr ? args_.modes->Active() : nullptr;
    return mode != nullptr ? mode->EditCommandState(edit) : EditorModeEditState::Skip;
}

bool LevelEditCommands::CanRunDefault(EditorModeEdit edit) const noexcept {
    switch (edit) {
    case EditorModeEdit::Delete:
        return args_.canDelete.IsBound() && args_.canDelete.Execute();
    case EditorModeEdit::Duplicate:
        return args_.canDuplicate.IsBound() && args_.canDuplicate.Execute();
    case EditorModeEdit::Cut:
    case EditorModeEdit::Copy:
    case EditorModeEdit::Paste:
        break;
    }

    return false;
}

void LevelEditCommands::RunDefault(EditorModeEdit edit) const noexcept {
    switch (edit) {
    case EditorModeEdit::Delete:
        args_.deleteSelection.ExecuteIfBound();
        break;
    case EditorModeEdit::Duplicate:
        args_.duplicateSelection.ExecuteIfBound();
        break;
    case EditorModeEdit::Cut:
    case EditorModeEdit::Copy:
    case EditorModeEdit::Paste:
        break;
    }
}

bool LevelEditCommands::CanRun(EditorModeEdit edit) const noexcept {
    switch (State(edit)) {
    case EditorModeEditState::Process:
        return true;
    case EditorModeEditState::Skip:
        return CanRunDefault(edit);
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
        RunDefault(edit);
        return;
    }

    {
        EditorModeCall call(*args_.modes);
        call.Mode()->RunEditCommand(edit, *args_.owner);
    }

    // 명령은 viewport 입력 밖에서도 온다. 모드의 표시와 Tick 여부를 다시 보게 한다.
    args_.modes->RequestUpdate();
}

} // namespace rocks::editor
