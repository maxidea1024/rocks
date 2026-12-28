#include "LevelVisibility.h"

#include "LevelSelection.h"

#include <Core/Containers/HashSet.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 기록 제목이다(명령 이름과 같다 — UE UnrealEdSrv.cpp Exec 제목은 "Unhide Selected"처럼 섞여 있다).
StringView TitleOf(LevelVisibilityKind kind) noexcept {
    switch (kind) {
    case LevelVisibilityKind::ToggleSelected:
        return "Toggle Selected Visibility";
    case LevelVisibilityKind::HideSelected:
        return "Hide Selected";
    case LevelVisibilityKind::ShowSelected:
        return "Show Selected";
    case LevelVisibilityKind::ToggleSelectedHierarchy:
        return "Toggle Selected Hierarchy Visibility";
    case LevelVisibilityKind::HideSelectedHierarchy:
        return "Hide Selected Hierarchy";
    case LevelVisibilityKind::ShowSelectedHierarchy:
        return "Show Selected Hierarchy";
    case LevelVisibilityKind::ShowOnlySelected:
        return "Show Only Selected";
    case LevelVisibilityKind::ShowAll:
        break;
    }

    return "Show All";
}

bool IncludesDescendants(LevelVisibilityKind kind) noexcept {
    return kind == LevelVisibilityKind::ToggleSelectedHierarchy ||
           kind == LevelVisibilityKind::HideSelectedHierarchy ||
           kind == LevelVisibilityKind::ShowSelectedHierarchy;
}

bool Hides(LevelVisibilityKind kind) noexcept {
    return kind == LevelVisibilityKind::HideSelected ||
           kind == LevelVisibilityKind::HideSelectedHierarchy;
}

bool Shows(LevelVisibilityKind kind) noexcept {
    return kind == LevelVisibilityKind::ShowSelected ||
           kind == LevelVisibilityKind::ShowSelectedHierarchy;
}

// 고른 레벨 Actor를 selected에, 명령이 바꿀 Actor(Hierarchy면 자손까지)를 affected에 담는다.
Result<void> CollectSelected(const OutlinerEditTarget& target, LevelVisibilityKind kind,
                             Array<ObjectHandle>& selected,
                             Array<ObjectHandle>& affected) noexcept {
    LevelSelectionView view(*target.allocator);
    if (auto read = view.Read(*target.world, target.document->Selection().Elements()); !read) {
        return read;
    }

    for (const ObjectHandle actor : view.Actors()) {
        if (OutlinerActions::IsLevelActor(*target.world, target.level, actor)) {
            if (auto pushed = selected.TryPushBack(actor); !pushed) {
                return pushed;
            }
        }
    }

    return IncludesDescendants(kind) ? LevelSelection::Collect(*target.world, target.level,
                                                               LevelSelectionKind::AllDescendants,
                                                               selected.View(), affected)
                                     : affected.TryAppend(selected.View());
}

// actors 가운데 숨김이 hidden인 것이 있는지다.
bool AnyWithHidden(const World& world, Span<const ObjectHandle> actors, bool hidden) noexcept {
    for (const ObjectHandle actor : actors) {
        if (world.IsActorTemporarilyHiddenInEditor(actor) == hidden) {
            return true;
        }
    }

    return false;
}

// 레벨 Actor 가운데 except에 없는 것을 out에 담는다.
Result<void> CollectOthers(const OutlinerEditTarget& target, Span<const ObjectHandle> except,
                           Array<ObjectHandle>& out) noexcept {
    HashSet<ObjectHandle> kept(*target.allocator);
    for (const ObjectHandle actor : except) {
        if (auto added = kept.Add(actor); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    Result<void> collected = Result<void>::Success();
    target.world->ForEachActor([&](ObjectHandle actor) noexcept {
        if (collected && !kept.Contains(actor) &&
            OutlinerActions::IsLevelActor(*target.world, target.level, actor)) {
            collected = out.TryPushBack(actor);
        }
    });
    return collected;
}

} // namespace

bool LevelVisibility::CanApply(const OutlinerEditTarget& target,
                               LevelVisibilityKind kind) noexcept {
    if (!target.AllowsStructure()) {
        return false;
    }

    if (kind == LevelVisibilityKind::ShowAll) {
        return true;
    }

    // 고른 것만으로 정해지면 자손을 모으지 않는다(자손은 레벨 Actor를 훑는다).
    Array<ObjectHandle> selected(*target.allocator);
    Array<ObjectHandle> affected(*target.allocator);
    if (!CollectSelected(target, LevelVisibilityKind::ToggleSelected, selected, affected) ||
        selected.IsEmpty()) {
        return false;
    }

    if (!Hides(kind) && !Shows(kind)) {
        return true;
    }

    if (AnyWithHidden(*target.world, selected.View(), Shows(kind))) {
        return true;
    }

    if (!IncludesDescendants(kind)) {
        return false;
    }

    selected.Clear();
    affected.Clear();
    return CollectSelected(target, kind, selected, affected) &&
           AnyWithHidden(*target.world, affected.View(), Shows(kind));
}

CommandResult LevelVisibility::Apply(const OutlinerEditTarget& target,
                                     LevelVisibilityKind kind) noexcept {
    CommandResult stopped;
    stopped.status = CommandStatus::Rejected;
    if (!target.IsValid()) {
        stopped.issue = CommandIssue::UnknownDocument;
        return stopped;
    }

    stopped.revision = target.document->Revision();
    Array<ObjectHandle> selected(*target.allocator);
    Array<ObjectHandle> affected(*target.allocator);
    Array<ObjectHandle> others(*target.allocator);
    Result<void> collected = Result<void>::Success();
    if (kind != LevelVisibilityKind::ShowAll) {
        collected = CollectSelected(target, kind, selected, affected);
        if (collected && selected.IsEmpty()) {
            stopped.issue = CommandIssue::NoTargets;
            return stopped;
        }
    }

    if (collected && kind == LevelVisibilityKind::ShowOnlySelected) {
        collected = CollectOthers(target, selected.View(), others);
    } else if (collected && kind == LevelVisibilityKind::ShowAll) {
        collected = CollectOthers(target, {}, affected);
    }

    if (!collected) {
        stopped.status = CommandStatus::Failed;
        stopped.error = collected.Error();
        return stopped;
    }

    // Actor가 하나도 없는 레벨의 Show All이다.
    if (affected.IsEmpty()) {
        stopped.status = CommandStatus::Success;
        return stopped;
    }

    // Toggle은 고른 것이 하나라도 보이면 숨긴다(자손은 판정에 들지 않는다 — UE).
    const bool toggles = kind == LevelVisibilityKind::ToggleSelected ||
                         kind == LevelVisibilityKind::ToggleSelectedHierarchy;
    const bool hidden =
        Hides(kind) || (toggles && AnyWithHidden(*target.world, selected.View(), false));

    CommandHeader header;
    header.document = target.document->Id();
    const CommandResult begun = target.commands->BeginTransaction(header, TitleOf(kind));
    if (!begun.IsSuccess()) {
        return begun;
    }

    header.transactionId = begun.transactionId;
    CommandResult last = target.structure->SetActorsHidden(header, affected.View(), hidden);
    if (last.IsSuccess() && !others.IsEmpty()) {
        last = target.structure->SetActorsHidden(header, others.View(), true);
    }

    if (last.IsSuccess() && Hides(kind)) {
        last = OutlinerActions::Select(target, {});
    }

    return FinishCommandScope(*target.commands, header.document, begun.transactionId, last,
                              "change the actor visibility");
}

} // namespace rocks::editor
