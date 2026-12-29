#include "LevelSelectionDuplicate.h"

#include "../LevelEditorLog.h"
#include "../Outliner/OutlinerLevelTarget.h"
#include "LevelDuplicateOffset.h"
#include "LevelDuplication.h"
#include "LevelDuplicationNotice.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <EditorFramework/Shell/ShellTryoutState.h>

namespace rocks::editor {

bool CanDuplicateLevelSelection(Allocator& allocator, EditorWorldSource& source,
                                const ShellTryoutState* tryout) noexcept {
    return source.IsOpen() && (tryout == nullptr || !tryout->IsTryoutInProgress()) &&
           LevelDuplication::CanRun(MakeOutlinerLevelTarget(allocator, source));
}

void DuplicateLevelSelection(Allocator& allocator, EditorWorldSource& source,
                             const LevelViewportTracker* tracker,
                             EditorNotifications* notifications) noexcept {
    const OutlinerEditTarget target = MakeOutlinerLevelTarget(allocator, source);
    if (!LevelDuplication::CanRun(target)) {
        return;
    }

    LevelDuplicationOutcome outcome(allocator);
    const CommandResult made =
        LevelDuplication::RunSelected(target, LevelDuplicateOffset(tracker), outcome);
    NotifyDuplication(notifications, allocator, *target.world, made, outcome.refused.View());
}

} // namespace rocks::editor
