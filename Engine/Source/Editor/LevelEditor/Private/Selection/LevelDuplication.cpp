#include "LevelDuplication.h"

#include "LevelSelection.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>

namespace rocks::editor {

bool LevelDuplication::CanRun(const OutlinerEditTarget& target) noexcept {
    if (!target.AllowsStructure()) {
        return false;
    }

    LevelSelectionView selected(*target.allocator);
    return selected.Read(*target.world, target.document->Selection().Elements()) &&
           selected.Components().IsEmpty() && !selected.Actors().IsEmpty() &&
           !LevelSelection::HasLevelScript(target);
}

Result<void> LevelDuplication::SelectedActors(const OutlinerEditTarget& target,
                                              Array<ObjectHandle>& out) noexcept {
    out.Clear();
    if (!target.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    LevelSelectionView selected(*target.allocator);
    if (auto read = selected.Read(*target.world, target.document->Selection().Elements()); !read) {
        return read;
    }

    return out.TryAppend(selected.Actors());
}

CommandResult LevelDuplication::Run(const OutlinerEditTarget& target,
                                    Span<const ObjectHandle> actors, const Vec3d& offset,
                                    LevelDuplicationOutcome& out) noexcept {
    out.sources.Clear();
    out.copies.Clear();
    out.refused.Clear();
    CommandResult stopped;
    if (!target.IsValid()) {
        stopped.status = CommandStatus::Rejected;
        stopped.issue = CommandIssue::UnknownDocument;
        return stopped;
    }

    stopped.revision = target.document->Revision();
    ActorDuplicatePlan plan(*target.allocator);
    if (auto planned = PlanActorDuplicate(*target.world, actors, plan); !planned) {
        stopped.status = CommandStatus::Failed;
        stopped.error = planned.Error();
        return stopped;
    }

    out.refused = Move(plan.refused);
    if (plan.actors.IsEmpty()) {
        stopped.status = CommandStatus::Rejected;
        stopped.issue = CommandIssue::NoTargets;
        return stopped;
    }

    out.sources = Move(plan.actors);
    CommandHeader header;
    header.document = target.document->Id();
    header.expectedRevision = target.document->Revision();
    return target.structure->DuplicateActors(header, out.sources.View(), {.offset = offset}, true,
                                             out.copies);
}

} // namespace rocks::editor
