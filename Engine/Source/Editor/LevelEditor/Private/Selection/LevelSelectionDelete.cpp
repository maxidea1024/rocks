#include "LevelSelectionDelete.h"

#include "../LevelEditorLog.h"
#include "../Outliner/OutlinerLevelTarget.h"
#include "LevelSelection.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Shell/ShellTryoutState.h>

namespace rocks::editor {

bool CanDeleteLevelSelection(Allocator& allocator, EditorLevelSession& session,
                             const ShellTryoutState* tryout) noexcept {
    return session.IsOpen() && (tryout == nullptr || !tryout->IsTryoutInProgress()) &&
           LevelSelection::CanDelete(MakeOutlinerLevelTarget(allocator, session));
}

void DeleteLevelSelection(Allocator& allocator, EditorLevelSession& session) noexcept {
    const CommandResult deleted =
        LevelSelection::Delete(MakeOutlinerLevelTarget(allocator, session));
    if (!deleted.IsSuccess()) {
        Log::Warning(LogLevelEditor,
                     "The level selection could not be deleted ({Status}, {Issue}, {Error})",
                     CommandStatusName(deleted.status), CommandIssueName(deleted.issue),
                     ErrorCodeName(deleted.error));
    }
}

} // namespace rocks::editor
