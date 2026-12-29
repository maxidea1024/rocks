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

    Array<ObjectHandle> actors(allocator);
    LevelDuplicationOutcome outcome(allocator);
    CommandResult made;
    if (auto read = LevelDuplication::SelectedActors(target, actors); read) {
        made = LevelDuplication::Run(target, actors.View(), LevelDuplicateOffset(tracker), outcome);
    } else {
        made.status = CommandStatus::Failed;
        made.error = read.Error();
    }

    NotifyDuplication(notifications, allocator, *target.world, made, outcome.refused.View());
}

} // namespace rocks::editor
