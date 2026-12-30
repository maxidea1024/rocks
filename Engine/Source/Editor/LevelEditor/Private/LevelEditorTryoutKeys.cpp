#include "LevelEditorTryoutKeys.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

bool LevelEditorYieldsToTryout(const ShellTryoutState* tryout, const EditorCommands* commands,
                               const ui::KeyChord& chord) noexcept {
    if (tryout == nullptr || !tryout->IsTryoutInProgress() || commands == nullptr) {
        return false;
    }

    const ui::CommandSet* play = commands->FindSet(PlayWorldCommandSetName);
    if (play == nullptr) {
        return false;
    }

    const Optional<ui::CommandChordMatch> match = commands->Bindings().FindByChord(chord, *play);
    return match.HasValue() && match.Value().set == play;
}

} // namespace rocks::editor
