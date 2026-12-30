#include "SettingsUndoCommands.h"

#include "SettingsEditorLog.h"
#include "SettingsSession.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

void UndoSettings(SettingsSession& session) noexcept {
    TransactionHistory& history = session.Document().History();
    if (!history.CanUndo().allowed) {
        return;
    }

    if (auto undone = history.Undo(); !undone) {
        Log::Warning(LogSettingsEditor, "The settings change could not be undone ({Error})",
                     ErrorCodeName(undone.Error()));
    }
}

void RedoSettings(SettingsSession& session) noexcept {
    TransactionHistory& history = session.Document().History();
    if (!history.CanRedo().allowed) {
        return;
    }

    if (auto redone = history.Redo(); !redone) {
        Log::Warning(LogSettingsEditor, "The settings change could not be redone ({Error})",
                     ErrorCodeName(redone.Error()));
    }
}

Result<SharedPtr<ui::CommandList>>
MakeSettingsUndoCommands(Allocator& allocator, SettingsSession& session,
                         const EditorCommands* commands) noexcept {
    using Made = Result<SharedPtr<ui::CommandList>>;
    const ui::CommandSet* generic =
        commands != nullptr ? commands->FindSet(GenericCommandSetName) : nullptr;
    if (generic == nullptr) {
        // 목록 없이 간다 — 설정 Undo·Redo 키가 빠진다(26.5절 4와 같다).
        Log::Warning(LogSettingsEditor,
                     "The settings have no Generic command set; Undo and Redo keys are "
                     "unavailable");
        return Made::Success(SharedPtr<ui::CommandList>());
    }

    auto list =
        SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *generic, commands->Bindings());
    if (!list) {
        return Made::Failure(list.Error());
    }

    SettingsSession* target = &session;
    auto mapped = list.Value()->Map(
        GenericUndoCommand,
        {.execute = Delegate<void()>::CreateLambda([target]() noexcept { UndoSettings(*target); }),
         .canExecute = Delegate<bool()>::CreateLambda([]() noexcept { return true; })});
    if (mapped) {
        mapped = list.Value()->Map(
            GenericRedoCommand,
            {.execute =
                 Delegate<void()>::CreateLambda([target]() noexcept { RedoSettings(*target); }),
             .canExecute = Delegate<bool()>::CreateLambda([]() noexcept { return true; })});
    }

    return mapped ? Made::Success(Move(list.Value())) : Made::Failure(mapped.Error());
}

} // namespace rocks::editor
