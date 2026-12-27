#include "LevelEditorCommands.h"

#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

Result<void> DefineLevelEditorCommands(ui::CommandSet& set) noexcept {
    for (const LevelEditorSelectionCommand& command : LevelEditorSelectionCommands) {
        if (set.Find(command.id) != nullptr) {
            continue;
        }

        if (auto added = set.Add(command.id, Text(command.label), Text(command.description),
                                 {.primary = command.chord, .secondary = {}},
                                 Text(LevelEditorCommandsCategoryText));
            !added) {
            return added;
        }
    }

    for (const LevelEditorVisibilityCommand& command : LevelEditorVisibilityCommands) {
        if (set.Find(command.id) != nullptr) {
            continue;
        }

        if (auto added = set.Add(command.id, Text(command.label), Text(command.description),
                                 {.primary = command.chord, .secondary = {}},
                                 Text(LevelEditorCommandsCategoryText));
            !added) {
            return added;
        }
    }

    for (const LevelEditorActorCommand& command : LevelEditorActorCommands) {
        if (set.Find(command.id) != nullptr) {
            continue;
        }

        if (auto added = set.Add(command.id, Text(command.label), Text(command.description),
                                 {.primary = command.chord, .secondary = {}},
                                 Text(LevelEditorCommandsCategoryText));
            !added) {
            return added;
        }
    }

    for (const LevelEditorShowFlagCommand& command : LevelEditorShowFlagCommands) {
        if (set.Find(command.id) != nullptr) {
            continue;
        }

        if (auto added = set.Add(command.id, Text(command.label), Text(command.description),
                                 {.primary = command.chord, .secondary = {}},
                                 Text(LevelEditorCommandsCategoryText));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
