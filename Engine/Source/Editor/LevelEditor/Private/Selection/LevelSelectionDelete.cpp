#include "LevelSelectionDelete.h"

#include "../LevelEditorLog.h"
#include "../Outliner/OutlinerLevelTarget.h"
#include "LevelSelection.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <EditorFramework/Shell/ShellTryoutState.h>

namespace rocks::editor {

bool CanDeleteLevelSelection(Allocator& allocator, EditorWorldSource& source,
                             const ShellTryoutState* tryout) noexcept {
    return source.IsOpen() && (tryout == nullptr || !tryout->IsTryoutInProgress()) &&
           LevelSelection::CanDelete(MakeOutlinerLevelTarget(allocator, source));
}

void DeleteLevelSelection(Allocator& allocator, EditorWorldSource& source) noexcept {
    const CommandResult deleted =
        LevelSelection::Delete(MakeOutlinerLevelTarget(allocator, source));
    if (!deleted.IsSuccess()) {
        Log::Warning(LogLevelEditor,
                     "The level selection could not be deleted ({Status}, {Issue}, {Error})",
                     CommandStatusName(deleted.status), CommandIssueName(deleted.issue),
                     ErrorCodeName(deleted.error));
    }
}

} // namespace rocks::editor
