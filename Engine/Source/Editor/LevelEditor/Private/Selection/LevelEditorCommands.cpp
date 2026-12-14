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

    if (set.Find(LevelEditorDetachCommand) != nullptr) {
        return Result<void>::Success();
    }

    return set.Add(LevelEditorDetachCommand, Text(LevelEditorDetachLabelText),
                   Text(LevelEditorDetachDescriptionText), {.primary = {}, .secondary = {}},
                   Text(LevelEditorCommandsCategoryText));
}

} // namespace rocks::editor
