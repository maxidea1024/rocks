#include "OutlinerFolderActions.h"

#include "../LevelEditorLog.h"
#include "../Selection/LevelSelection.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NameOrder.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/ActorFolderSources.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <EditorBackend/WorldEditing/PlacedPrefabs.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 폴더 경로의 구분 글이다(폴더 이름에는 쓸 수 없다 — ActorFolders::CheckName).
constexpr StringView FolderPathSeparator = "/";

ActorFolderTarget FolderTargetOf(const OutlinerEditTarget& target) noexcept {
    return ActorFolderTarget{.allocator = target.allocator,
                             .world = target.world,
                             .document = target.document,
                             .commands = target.commands,
                             .structure = target.structure,
                             .level = target.level};
}

CommandResult OutlinerFolderFailed(const OutlinerEditTarget& target, CommandStatus status,
                                   CommandIssue issue, ErrorCode error) noexcept {
    CommandResult failed;
    failed.status = status;
    failed.issue = issue;
    failed.error = error;
    failed.revision = target.document != nullptr ? target.document->Revision() : 0;
    return failed;
}

CommandResult BeginFolderScope(const OutlinerEditTarget& target, uint64 revision,
                               StringView title) noexcept {
    CommandHeader header;
    header.document = target.document->Id();
    header.expectedRevision = revision;
    return target.commands->BeginTransaction(header, title);
}

// 새 폴더를 만들고 문서 선택을 비운다(기록 하나).
CommandResult CreateAndClear(const OutlinerEditTarget& target, uint64 revision, const Guid& parent,
                             Span<const ObjectHandle> actors, Span<const Guid> folders,
                             Guid& created) noexcept {
    const CommandResult begun = BeginFolderScope(target, revision, ActorFolders::CreateTitle);
    if (!begun.IsSuccess()) {
        return begun;
    }

    CommandResult last = ActorFolders::Create(FolderTargetOf(target), begun.revision, parent,
                                              actors, folders, created);
    if (last.IsSuccess()) {
        last = OutlinerActions::Select(target, {});
    }

    last = FinishCommandScope(*target.commands, target.document->Id(), begun.transactionId, last,
                              "create a folder");
    if (!last.IsSuccess()) {
        created = Guid{};
    }

    return last;
}

// actor를 폴더로 옮기면 부착 부모에서 떼는지다. 놓은 prefab 인스턴스는 안쪽 부착을 둔 채 통째로
// 옮긴다.
bool LeavesAttachParent(World& world, ObjectHandle actor) noexcept {
    return FindPlacedPrefab(world, actor).key == Guid{} &&
           !AttachParentActor(world, actor).IsNull();
}

// value가 든 처음 차례다(ActorFolderSources가 준 것이라 늘 있다).
template <typename T>
uint32 IndexIn(Span<const T> values, const T& value) noexcept {
    uint32 index = 0;
    while (index + 1 < values.Size() && values[index] != value) {
        ++index;
    }

    return index;
}

// folder의 경로를 out에 쓴다(맨 위부터).
Result<void> WriteFolderPath(Allocator& allocator, const ActorFolderTree& tree,
                             const LevelFolder& folder, String& out) noexcept {
    Array<const LevelFolder*> chain(allocator);
    for (const LevelFolder* at = &folder; at != nullptr; at = tree.Find(at->parent)) {
        if (auto pushed = chain.TryPushBack(at); !pushed) {
            return pushed;
        }
    }

    out.Clear();
    for (usize index = chain.Size(); index > 0; --index) {
        auto appended = out.TryAppend(chain[index - 1]->label.View());
        if (appended && index > 1) {
            appended = out.TryAppend(FolderPathSeparator);
        }

        if (!appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

} // namespace

CommandResult OutlinerFolderActions::Create(const OutlinerEditTarget& target, uint64 revision,
                                            Span<const ObjectHandle> actors,
                                            Span<const Guid> folders, Guid& created) noexcept {
    created = Guid{};
    if (!target.IsValid()) {
        return OutlinerFolderFailed(target, CommandStatus::Rejected, CommandIssue::UnknownDocument,
                                    ErrorCode::None);
    }

    ActorFolderTree tree(*target.allocator);
    if (auto read = tree.Read(*target.world, target.level); !read) {
        return OutlinerFolderFailed(target, CommandStatus::Failed, CommandIssue::None,
                                    read.Error());
    }

    return CreateAndClear(target, revision,
                          ActorFolders::CommonFolder(*target.world, tree, actors, folders), actors,
                          folders, created);
}

CommandResult OutlinerFolderActions::CreateInside(const OutlinerEditTarget& target, uint64 revision,
                                                  const Guid& parent, Guid& created) noexcept {
    created = Guid{};
    if (!target.IsValid()) {
        return OutlinerFolderFailed(target, CommandStatus::Rejected, CommandIssue::UnknownDocument,
                                    ErrorCode::None);
    }

    return CreateAndClear(target, revision, parent, {}, {}, created);
}

CommandResult OutlinerFolderActions::Rename(const OutlinerEditTarget& target, uint64 revision,
                                            const Guid& folder, StringView text) noexcept {
    return ActorFolders::Rename(FolderTargetOf(target), revision, folder, text);
}

CommandResult OutlinerFolderActions::Delete(const OutlinerEditTarget& target, uint64 revision,
                                            Span<const Guid> folders) noexcept {
    // 지울 수 없는 레벨 스크립트가 섞이면 폴더만 지우지 않고 전체를 거부한다.
    if (LevelSelection::HasLevelScript(target)) {
        return LevelSelection::Delete(target);
    }

    if (!target.IsValid() || !LevelSelection::CanDelete(target)) {
        return ActorFolders::Delete(FolderTargetOf(target), revision, folders);
    }

    const CommandResult begun = BeginFolderScope(target, revision, DeleteTitle);
    if (!begun.IsSuccess()) {
        return begun;
    }

    CommandResult last = LevelSelection::Delete(target);
    if (last.IsSuccess()) {
        last = ActorFolders::Delete(FolderTargetOf(target), last.revision, folders);
    }

    return FinishCommandScope(*target.commands, target.document->Id(), begun.transactionId, last,
                              "delete the selection");
}

CommandResult OutlinerFolderActions::Duplicate(const OutlinerEditTarget& target, uint64 revision,
                                               Span<const Guid> folders,
                                               Span<const ObjectHandle> actors, const Vec3d& offset,
                                               StringView title, LevelDuplicationOutcome& out,
                                               Array<Guid>& created) noexcept {
    created.Clear();
    out.sources.Clear();
    out.copies.Clear();
    out.refused.Clear();
    if (!target.IsValid()) {
        return OutlinerFolderFailed(target, CommandStatus::Rejected, CommandIssue::UnknownDocument,
                                    ErrorCode::None);
    }

    if (folders.IsEmpty()) {
        return OutlinerFolderFailed(target, CommandStatus::Rejected, CommandIssue::NoTargets,
                                    ErrorCode::None);
    }

    const CommandResult begun = BeginFolderScope(target, revision, title);
    if (!begun.IsSuccess()) {
        return begun;
    }

    CommandResult last = begun;
    if (!actors.IsEmpty()) {
        last = LevelDuplication::Run(target, actors, offset, out);
        // 모두 복제할 수 없는 Actor면 폴더만 복제한다. 까닭은 out.refused에 있다.
        if (last.issue == CommandIssue::NoTargets && !out.refused.IsEmpty()) {
            last = begun;
        }
    }

    if (last.IsSuccess() && out.copies.IsEmpty()) {
        last = OutlinerActions::Select(target, {});
    }

    if (last.IsSuccess()) {
        last = ActorFolders::Duplicate(FolderTargetOf(target), target.document->Revision(), folders,
                                       out.copies.View(), created);
    }

    last = FinishCommandScope(*target.commands, target.document->Id(), begun.transactionId, last,
                              "duplicate the folders");
    if (!last.IsSuccess()) {
        out.sources.Clear();
        out.copies.Clear();
        created.Clear();
    }

    return last;
}

CommandResult OutlinerFolderActions::SetCurrent(const OutlinerEditTarget& target, uint64 revision,
                                                const Guid& folder) noexcept {
    return ActorFolders::SetCurrent(FolderTargetOf(target), revision, folder);
}

CommandResult OutlinerFolderActions::MoveTo(const OutlinerEditTarget& target, uint64 revision,
                                            const Guid& parent, Span<const ObjectHandle> actors,
                                            Span<const Guid> folders) noexcept {
    const ActorFolderTarget folderTarget = FolderTargetOf(target);
    if (!target.IsValid() || parent != Guid{} || !folders.IsEmpty()) {
        return ActorFolders::MoveTo(folderTarget, revision, parent, actors, folders);
    }

    // 폴더에서 나오는 것이 없고 부착만 푸는지 본다.
    ActorFolderSources sources(*target.allocator);
    const ActorFolderTree noFolders(*target.allocator);
    if (auto gathered = sources.Gather(*target.world, noFolders, actors, {}); !gathered) {
        return OutlinerFolderFailed(target, CommandStatus::Failed, CommandIssue::None,
                                    gathered.Error());
    }

    bool leavesFolder = false;
    bool attached = false;
    for (const ObjectHandle actor : sources.Actors()) {
        leavesFolder = leavesFolder || ActorFolders::FolderOf(*target.world, actor) != Guid{};
        attached = attached || LeavesAttachParent(*target.world, actor);
    }

    return attached && !leavesFolder
               ? OutlinerActions::Detach(target, revision, sources.Actors())
               : ActorFolders::MoveTo(folderTarget, revision, parent, actors, folders);
}

OutlinerFolderDropCheck OutlinerFolderActions::CheckDrop(Allocator& allocator, World& world,
                                                         const ActorFolderTree& tree,
                                                         const Guid& parent,
                                                         Span<const ObjectHandle> actors,
                                                         Span<const Guid> folders) noexcept {
    if (actors.IsEmpty() && folders.IsEmpty()) {
        return {.issue = ActorFolderMoveIssue::UnknownFolder};
    }

    for (usize index = 0; index < actors.Size(); ++index) {
        // 지워졌거나 풀 수 없는 Actor다(끄는 사이 바뀜).
        if (!world.Resolve<Actor>(actors[index]) || world.IsPendingDestroy(actors[index])) {
            return {.issue = ActorFolderMoveIssue::UnknownFolder,
                    .subject = static_cast<uint32>(index)};
        }

        if (IsPlacedPrefabObject(world, actors[index]) &&
            FindPlacedPrefab(world, actors[index]).key == Guid{}) {
            return {.issue = ActorFolderMoveIssue::PlacedPrefab,
                    .subject = static_cast<uint32>(index)};
        }
    }

    ActorFolderSources sources(allocator);
    if (auto gathered = sources.Gather(world, tree, actors, folders); !gathered) {
        Log::Warning(LogLevelEditor, "The dragged Outliner items could not be checked ({Error})",
                     ErrorCodeName(gathered.Error()));
        return {.issue = ActorFolderMoveIssue::UnknownFolder, .isFolder = actors.IsEmpty()};
    }

    bool moves = false;
    for (const Guid& folder : sources.Folders()) {
        const ActorFolderMoveIssue issue = ActorFolders::CheckMove(tree, folder, parent);
        if (issue != ActorFolderMoveIssue::None && issue != ActorFolderMoveIssue::AlreadyThere) {
            return {.issue = issue, .subject = IndexIn(folders, folder), .isFolder = true};
        }

        moves = moves || issue == ActorFolderMoveIssue::None;
    }

    for (const ObjectHandle actor : sources.Actors()) {
        moves = moves || LeavesAttachParent(world, actor) ||
                ActorFolders::FolderOf(world, actor) != parent;
    }

    if (moves) {
        return {};
    }

    const bool folderFirst = !sources.Folders().IsEmpty();
    return {.issue = ActorFolderMoveIssue::AlreadyThere,
            .subject = folderFirst ? IndexIn(folders, sources.Folders()[0])
                                   : IndexIn(actors, sources.Actors()[0]),
            .isFolder = folderFirst};
}

Result<void> OutlinerFolderActions::MoveCandidates(Allocator& allocator,
                                                   const ActorFolderTree& tree,
                                                   Span<const Guid> moved, StringView filter,
                                                   Array<OutlinerFolderCandidate>& out) noexcept {
    out.Clear();
    const auto isMoved = [&tree, moved](const Guid& id) noexcept {
        for (const Guid& folder : moved) {
            if (tree.IsInside(id, folder)) {
                return true;
            }
        }

        return false;
    };
    Result<void> collected = Result<void>::Success();
    for (const LevelFolder& folder : tree.Folders()) {
        if (isMoved(folder.id)) {
            continue;
        }

        OutlinerFolderCandidate candidate(allocator);
        candidate.id = folder.id;
        collected = WriteFolderPath(allocator, tree, folder, candidate.path);
        if (collected && (filter.IsEmpty() || candidate.path.View().Contains(
                                                  filter, StringComparison::IgnoreAsciiCase))) {
            collected = out.TryPushBack(Move(candidate));
        }

        if (!collected) {
            out.Clear();
            return collected;
        }
    }

    out.Sort([](const OutlinerFolderCandidate& a, const OutlinerFolderCandidate& b) noexcept {
        const int compared = CompareNamesNaturally(a.path.View(), b.path.View());
        return compared != 0 ? compared < 0 : GuidLess(a.id, b.id);
    });
    return collected;
}

} // namespace rocks::editor
