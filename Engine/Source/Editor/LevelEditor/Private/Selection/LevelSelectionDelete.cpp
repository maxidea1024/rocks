#include "LevelSelectionDelete.h"

#include "../Outliner/OutlinerLevelTarget.h"
#include "LevelSelection.h"

#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <EditorFramework/Shell/ShellTryoutState.h>

namespace rocks::editor {

bool CanDeleteLevelSelection(Allocator& allocator, EditorWorldSource& source,
                             const ShellTryoutState* tryout) noexcept {
    return source.IsOpen() && (tryout == nullptr || !tryout->IsTryoutInProgress()) &&
           LevelSelection::CanDelete(MakeOutlinerLevelTarget(allocator, source));
}

} // namespace rocks::editor
