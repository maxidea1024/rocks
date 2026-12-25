#include "LevelCommandMapping.h"

#include "../LevelEditorLog.h"
#include "../Outliner/OutlinerLevelTarget.h"
#include "LevelEditorCommands.h"
#include "LevelSelection.h"
#include "LevelVisibility.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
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
                          EditorLevelSession& session, LevelSelectionKind kind) noexcept {
    return list.Map(
        id, {.execute = Delegate<void()>::CreateLambda([&allocator, &session, kind]() noexcept {
                 WarnLevelCommand(
                     LevelSelection::Apply(MakeOutlinerLevelTarget(allocator, session), kind),
                     "change the selection");
             }),
             .canExecute = Delegate<bool()>::CreateLambda([&session, kind]() noexcept {
                 return session.IsOpen() && LevelSelection::CanApply(session.Document(), kind);
             })});
}

} // namespace

Result<void> MapLevelCommands(ui::CommandList& list, Allocator& allocator,
                              EditorLevelSession& session) noexcept {
    for (const LevelEditorSelectionCommand& command : LevelEditorSelectionCommands) {
        if (auto mapped = MapSelection(list, command.id, allocator, session, command.kind);
            !mapped) {
            return mapped;
        }
    }

    for (const LevelEditorVisibilityCommand& command : LevelEditorVisibilityCommands) {
        const LevelVisibilityKind kind = command.kind;
        auto mapped = list.Map(
            command.id,
            {.execute = Delegate<void()>::CreateLambda([&allocator, &session, kind]() noexcept {
                 WarnLevelCommand(
                     LevelVisibility::Apply(MakeOutlinerLevelTarget(allocator, session), kind),
                     "change the actor visibility");
             }),
             .canExecute = Delegate<bool()>::CreateLambda([&allocator, &session, kind]() noexcept {
                 return session.IsOpen() && LevelVisibility::CanApply(
                                                MakeOutlinerLevelTarget(allocator, session), kind);
             })});
        if (!mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

Result<void> MapLevelSelectAllCommand(ui::CommandList& list, Allocator& allocator,
                                      EditorLevelSession& session) noexcept {
    return MapSelection(list, GenericSelectAllCommand, allocator, session, LevelSelectionKind::All);
}

} // namespace rocks::editor
