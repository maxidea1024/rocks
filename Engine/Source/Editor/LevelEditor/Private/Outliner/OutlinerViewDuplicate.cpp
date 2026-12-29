#include "OutlinerView.h"

#include "../Selection/LevelDuplicateOffset.h"
#include "../Selection/LevelDuplication.h"
#include "../Selection/LevelDuplicationNotice.h"
#include "../Selection/LevelSelection.h"
#include "../Selection/LevelSelectionDuplicate.h"
#include "OutlinerFolderActions.h"
#include "OutlinerViewWarnings.h"

#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <UiFramework/Lists/TreeView.h>

// Outliner 본체의 복제 부분이다(Docs/Design/RocksStrata/61-DuplicateCommand.ko.md 61.6절 — UE
// SSceneOutliner::DuplicateSelection·DuplicateFoldersHierarchy): 고른 Actor와 폴더를 함께 복제하고
// 새 폴더를 사본과 함께 고른다.
namespace rocks::editor {

bool OutlinerView::CanDuplicateSelection() const noexcept {
    if (!AllowsStructure()) {
        return false;
    }

    const OutlinerEditTarget target = Target();
    if (LevelDuplication::CanRun(target)) {
        return true;
    }

    // 폴더만 골랐을 때다. 레벨 스크립트나 컴포넌트가 섞이면 나머지만 복제하지 않는다.
    LevelSelectionView selected(allocator_);
    return HasSelectedFolder() && !LevelSelection::HasLevelScript(target) &&
           selected.Read(*target.world, target.document->Selection().Elements()) &&
           selected.Components().IsEmpty();
}

void OutlinerView::DuplicateSelection() noexcept {
    // 미룬 다시 만들기가 있으면 고른 것이 앞 모델의 것이다.
    FlushRebuild();
    if (!HasSelectedFolder()) {
        DuplicateLevelSelection(allocator_, worldSource_, viewports_, notifications_);
        return;
    }

    Array<ObjectHandle> actors(allocator_);
    Array<Guid> folders(allocator_);
    if (!CanDuplicateSelection() || !SelectedFolders(folders)) {
        return;
    }

    // 검색에 빠진 줄도 문서에서는 골라져 있어 트리 대신 문서의 선택을 본다(Delete와 같다).
    if (auto read = LevelDuplication::SelectedActors(Target(), actors); !read) {
        WarnOutlinerFailure(read, "read the actors to duplicate");
        return;
    }

    DuplicateItems(folders.View(), actors.View(),
                   actors.IsEmpty() ? ActorFolders::DuplicateTitle
                                    : WorldCommands::DuplicateActorsTitle);
}

void OutlinerView::DuplicateFolderHierarchy() noexcept {
    FlushRebuild();
    const uint32 root = OnlySelectedFolder();
    if (root == OutlinerNoItem || !AllowsStructure()) {
        return;
    }

    const Guid folder = model_.Item(root).folder;
    Array<Guid> folders(allocator_);
    Result<void> listed = Result<void>::Success();
    for (const LevelFolder& inside : model_.Folders().Folders()) {
        if (listed && model_.Folders().IsInside(inside.id, folder)) {
            listed = folders.TryPushBack(inside.id);
        }
    }

    Array<ObjectHandle> actors(allocator_);
    if (listed) {
        listed = model_.AppendFolderActors(root, true, actors);
    }

    if (!listed) {
        WarnOutlinerFailure(listed, "list the folder hierarchy to duplicate");
        return;
    }

    DuplicateItems(folders.View(), actors.View(), OutlinerFolderActions::DuplicateHierarchyTitle);
}

void OutlinerView::DuplicateItems(Span<const Guid> folders, Span<const ObjectHandle> actors,
                                  StringView title) noexcept {
    const OutlinerEditTarget target = Target();
    LevelDuplicationOutcome outcome(allocator_);
    Array<Guid> created(allocator_);
    const CommandResult made =
        OutlinerFolderActions::Duplicate(target, target.document->Revision(), folders, actors,
                                         LevelDuplicateOffset(viewports_), title, outcome, created);
    NotifyDuplication(notifications_, allocator_, *target.world, made, outcome.refused.View());
    if (!made.IsSuccess()) {
        return;
    }

    // 빈 폴더를 감추고 있어도 방금 복제한 것은 보인다.
    WarnOutlinerFailure(model_.KeepFolders(created.View()), "keep the duplicated folders");
    pendingDuplicates_ = Move(created);
    ScheduleRebuild(false);
    // 화면 트리에 붙지 않아 바로 다시 만들었으면 지금 고른다.
    RunPendingDuplicates();
}

void OutlinerView::RunPendingDuplicates() noexcept {
    if (pendingDuplicates_.IsEmpty() || rebuildPending_ || !tree_) {
        return;
    }

    const Array<Guid> folders = Move(pendingDuplicates_);
    pendingDuplicates_.Clear();
    // 복제한 뒤 바로 되돌렸다.
    if (model_.FindByFolder(folders[0]) == OutlinerNoItem) {
        return;
    }

    // 원래 폴더의 고름을 푼다. 문서 선택(사본)은 복제 명령이 이미 바꿨다 — 트리에서만 고른다.
    Array<uint64> old(allocator_);
    for (const uint64 key : tree_->SelectedKeys()) {
        const bool own = key == OutlinerWorldItemKey || model_.IsFolder(model_.FindByKey(key));
        if (own && !old.TryPushBack(key)) {
            Log::Warning(LogLevelEditor, "The duplicated folders could not be selected");
            return;
        }
    }

    // 접힌 조상을 펼치면 숨어 있던 사본의 줄이 보이므로 먼저 모두 펼치고 선택을 맞춘다.
    for (const Guid& folder : folders) {
        const uint32 index = model_.FindByFolder(folder);
        if (index == OutlinerNoItem) {
            continue;
        }

        ExpandAfterFilter(index);
        if (model_.Item(index).included) {
            (void)ExpandAncestors(index);
            WarnOutlinerFailure(tree_->SetExpanded(model_.Item(index).key, true),
                                "expand the duplicated folder");
        }
    }

    SyncTreeSelection();
    syncingSelection_ = true;
    for (const uint64 key : old) {
        WarnOutlinerFailure(tree_->SetItemSelection(key, false), "deselect the source folder");
    }

    Optional<uint64> first;
    for (const Guid& folder : folders) {
        const uint32 index = model_.FindByFolder(folder);
        // 검색에 빠진 폴더는 보일 행이 없다(UE와 같이 고르지 않는다).
        if (index != OutlinerNoItem && model_.Item(index).included) {
            const uint64 key = model_.Item(index).key;
            WarnOutlinerFailure(tree_->SetItemSelection(key, true), "select the duplicated folder");
            first = first ? first : Optional<uint64>(key);
        }
    }

    syncingSelection_ = false;
    RememberOwnSelection();
    UpdateFooter();
    // 사본이 있으면 바뀐 문서 선택이 그 줄을 보인다.
    if (first && document_ != nullptr && document_->Selection().Count() == 0) {
        RevealKey(*first);
    }
}

void OutlinerView::ExpandAfterFilter(uint32 index) noexcept {
    if (!model_.IsFiltering()) {
        return;
    }

    for (uint32 at = index; at != OutlinerNoItem; at = model_.Item(at).parent) {
        if (auto added = expandedBeforeFilter_.TryPushBack(model_.Item(at).key); !added) {
            WarnOutlinerFailure(added, "remember the expanded folder");
            return;
        }
    }
}

} // namespace rocks::editor
