#include "LevelDuplication.h"

#include "LevelSelection.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

bool LevelDuplication::CanRun(const OutlinerEditTarget& target) noexcept {
    if (!target.AllowsStructure()) {
        return false;
    }

    LevelSelectionView selected(*target.allocator);
    if (!selected.Read(*target.world, target.document->Selection().Elements())) {
        return false;
    }

    // 레벨 스크립트에도 컴포넌트를 더할 수 있다. 주인이 무엇인지는 컴포넌트 검사가 본다.
    if (!selected.Components().IsEmpty()) {
        // 주인이 아닌 Actor를 함께 골랐으면 그 Actor만 말없이 빠지므로 하지 않는다(STD444).
        const ObjectHandle owner = target.world->GetOwningActor(selected.Components()[0]);
        for (const ObjectHandle actor : selected.Actors()) {
            if (actor != owner) {
                return false;
            }
        }

        return ComponentActions::CanDuplicate(*target.world, selected.Components());
    }

    return !selected.Actors().IsEmpty() && !LevelSelection::HasLevelScript(target);
}

bool LevelDuplication::HasComponents(const OutlinerEditTarget& target) noexcept {
    if (!target.IsValid()) {
        return false;
    }

    LevelSelectionView selected(*target.allocator);
    return !selected.Read(*target.world, target.document->Selection().Elements()) ||
           !selected.Components().IsEmpty();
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

CommandResult LevelDuplication::RunSelected(const OutlinerEditTarget& target, const Vec3d& offset,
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

    LevelSelectionView selected(*target.allocator);
    auto read = selected.Read(*target.world, target.document->Selection().Elements());
    const bool components = !selected.Components().IsEmpty();
    // 사본을 고르면 선택이 바뀐다. 넘기는 목록은 사본이다.
    Array<ObjectHandle> sources(*target.allocator);
    if (read) {
        read = sources.TryAppend(components ? selected.Components() : selected.Actors());
    }

    if (!read) {
        stopped.revision = target.document->Revision();
        stopped.status = CommandStatus::Failed;
        stopped.error = read.Error();
        return stopped;
    }

    if (!components) {
        return Run(target, sources.View(), offset, out);
    }

    CommandHeader header;
    header.document = target.document->Id();
    header.expectedRevision = target.document->Revision();
    const CommandResult made =
        target.structure->DuplicateComponents(header, sources.View(), true, out.copies);
    if (made.IsSuccess()) {
        out.sources = Move(sources);
    }

    return made;
}

bool LevelDuplication::CanRunWithFolders(const OutlinerEditTarget& target) noexcept {
    return target.AllowsStructure() && !HasComponents(target) &&
           !LevelSelection::HasLevelScript(target);
}

bool LevelDuplication::CopiesStayPut(World& world, Span<const ObjectHandle> components) noexcept {
    const auto isPicked = [components](ObjectHandle object) noexcept {
        for (const ObjectHandle component : components) {
            if (component == object) {
                return true;
            }
        }

        return false;
    };
    const auto parentOf = [&world](ObjectHandle component) noexcept {
        return world.With<SceneComponent>(
            component, [](SceneComponent& value) noexcept { return value.Parent(); });
    };

    for (const ObjectHandle component : components) {
        auto parent = parentOf(component);
        if (!parent && parent.Error() == ErrorCode::TypeMismatch) {
            continue; // 자리가 없다
        }

        auto root = world.With<Actor>(world.GetOwningActor(component),
                                      [](Actor& value) noexcept { return value.RootComponent(); });
        if (!parent || !root || root.Value() == component) {
            return false;
        }

        if (isPicked(parent.Value())) {
            continue; // 부모의 사본에 붙는다. 그 자리는 부모를 볼 때 본다.
        }

        while (parent && !parent.Value().IsNull()) {
            if (isPicked(parent.Value())) {
                return false;
            }

            parent = parentOf(parent.Value());
        }

        if (!parent) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::editor
