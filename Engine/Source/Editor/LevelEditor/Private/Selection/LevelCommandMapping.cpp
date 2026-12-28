#include "LevelCommandMapping.h"

#include "../LevelEditorLog.h"
#include "../Outliner/OutlinerLevelTarget.h"
#include "LevelEditorCommands.h"
#include "LevelSelection.h"
#include "LevelVisibility.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

void WarnLevelCommand(const CommandResult& result, StringView action) noexcept {
    if (!result.IsSuccess()) {
        Log::Warning(LogLevelEditor,
                     "The level editor could not {Action} ({Status}, {Issue}, {Error})", action,
                     CommandStatusName(result.status), CommandIssueName(result.issue),
                     ErrorCodeName(result.error));
    }
}

Result<void> MapSelection(ui::CommandList& list, Guid id, Allocator& allocator,
                          EditorWorldSource& source, LevelSelectionKind kind) noexcept {
    return list.Map(
        id, {.execute = Delegate<void()>::CreateLambda([&allocator, &source, kind]() noexcept {
                 WarnLevelCommand(
                     LevelSelection::Apply(MakeOutlinerLevelTarget(allocator, source), kind),
                     "change the selection");
             }),
             .canExecute = Delegate<bool()>::CreateLambda([&source, kind]() noexcept {
                 return source.IsOpen() && LevelSelection::CanApply(source.Document(), kind);
             })});
}

Result<void> MapHistoryStep(ui::CommandList& list, Guid id, EditorWorldSource& source,
                            bool undo) noexcept {
    return list.Map(id, {.execute = Delegate<void()>::CreateLambda([&source, undo]() noexcept {
                             const WorldDocument* const document = source.Document();
                             if (document == nullptr) {
                                 return;
                             }

                             const CommandHeader header{.document = document->Id()};
                             WarnLevelCommand(undo ? source.Commands().Undo(header)
                                                   : source.Commands().Redo(header),
                                              undo ? StringView("undo") : StringView("redo"));
                         }),
                         .canExecute = Delegate<bool()>::CreateLambda([&source, undo]() noexcept {
                             const WorldDocument* const document = source.Document();
                             return document != nullptr &&
                                    (undo ? document->History().CanUndo().allowed
                                          : document->History().CanRedo().allowed);
                         })});
}

} // namespace

Result<void> MapLevelCommands(ui::CommandList& list, Allocator& allocator,
                              EditorWorldSource& source) noexcept {
    for (const LevelEditorSelectionCommand& command : LevelEditorSelectionCommands) {
        if (auto mapped = MapSelection(list, command.id, allocator, source, command.kind);
            !mapped) {
            return mapped;
        }
    }

    for (const LevelEditorVisibilityCommand& command : LevelEditorVisibilityCommands) {
        const LevelVisibilityKind kind = command.kind;
        auto mapped = list.Map(
            command.id,
            {.execute = Delegate<void()>::CreateLambda([&allocator, &source, kind]() noexcept {
                 WarnLevelCommand(
                     LevelVisibility::Apply(MakeOutlinerLevelTarget(allocator, source), kind),
                     "change the actor visibility");
             }),
             .canExecute = Delegate<bool()>::CreateLambda([&allocator, &source, kind]() noexcept {
                 return source.IsOpen() &&
                        LevelVisibility::CanApply(MakeOutlinerLevelTarget(allocator, source), kind);
             })});
        if (!mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

Result<void> MapLevelSelectAllCommand(ui::CommandList& list, Allocator& allocator,
                                      EditorWorldSource& source) noexcept {
    return MapSelection(list, GenericSelectAllCommand, allocator, source, LevelSelectionKind::All);
}

Result<void> MapLevelHistoryCommands(ui::CommandList& list, EditorWorldSource& source) noexcept {
    auto mapped = MapHistoryStep(list, GenericUndoCommand, source, true);
    if (!mapped) {
        return mapped;
    }

    return MapHistoryStep(list, GenericRedoCommand, source, false);
}

} // namespace rocks::editor
