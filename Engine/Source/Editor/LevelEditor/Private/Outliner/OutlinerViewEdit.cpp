#include "OutlinerView.h"

#include "OutlinerLevelTarget.h"
#include "OutlinerMenus.h"
#include "OutlinerRow.h"
#include "OutlinerViewWarnings.h"
#include "../LevelEditorTryoutKeys.h"
#include "../Selection/LevelCommandMapping.h"
#include "../Selection/LevelDuplication.h"
#include "../Selection/LevelSelection.h"
#include "../Selection/LevelSelectionDuplicate.h"
#include "../Selection/SimulationKeeping.h"
#include "../Viewport/LevelViewportTracker.h"

#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Commands/HistoryMenuText.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/TreeView.h>
#include <LevelEditor/LevelEditorIds.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Outliner 본체의 편집 부분이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md 24.5절 세부 11):
// 선택 동기, 이름 바꾸기·지우기, 문맥 메뉴(Undo·Redo), 키·오른쪽 버튼.
namespace rocks::editor {

namespace {

// 이름 편집 오류다(UE FActorTreeItem::ValidateLabel — 24.5절 세부 11).
constexpr TextLiteral EmptyNameText = Loc("Outliner.Rename.Empty", "The name cannot be empty");
constexpr TextLiteral LongNameText = Loc("Outliner.Rename.TooLong", "The name is too long");
// 폴더 이름 오류다(UE ValidateFolderName — 46.1절).
constexpr TextLiteral FolderCharacterText =
    Loc("Outliner.Rename.FolderCharacter", "Folder names cannot contain / or \\.");
constexpr TextLiteral FolderExistsText =
    Loc("Outliner.Rename.FolderExists", "A folder with this name already exists at this level");

} // namespace

OutlinerEditTarget OutlinerView::Target() const noexcept {
    return MakeOutlinerLevelTarget(allocator_, worldSource_);
}

bool OutlinerView::SelectedActors(Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    if (!tree_) {
        return true;
    }

    for (const uint64 key : tree_->SelectedKeys()) {
        const uint32 index = model_.FindByKey(key);
        if (model_.IsActor(index) && !out.TryPushBack(model_.Item(index).actor)) {
            Log::Warning(LogLevelEditor, "The Outliner selection could not be listed");
            return false;
        }
    }

    return true;
}

bool OutlinerView::SelectedObjects(Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    if (!tree_) {
        return true;
    }

    for (const uint64 key : tree_->SelectedKeys()) {
        const uint32 index = model_.FindByKey(key);
        if ((model_.IsActor(index) || model_.IsLevelScript(index)) &&
            !out.TryPushBack(model_.Item(index).actor)) {
            Log::Warning(LogLevelEditor, "The Outliner selection could not be listed");
            return false;
        }
    }

    return true;
}

bool OutlinerView::DocumentSelectionKeys(Array<uint64>& out) const noexcept {
    out.Clear();
    if (document_ == nullptr || !tree_) {
        return true;
    }

    for (const ObjectHandle actor : document_->Selection().Elements()) {
        const uint32 index = model_.FindByActor(actor);
        if (index == OutlinerNoItem) {
            continue;
        }

        // 접힌 부모 아래·검색 밖은 트리에 보일 행이 없다 — 표시하지 않는다(세부 11).
        const uint64 key = model_.Item(index).key;
        if (!tree_->FindIndex(key)) {
            continue;
        }

        if (!out.TryPushBack(key)) {
            Log::Warning(LogLevelEditor, "The Outliner could not list the level selection");
            return false;
        }
    }

    return true;
}

void OutlinerView::OnTreeSelectionChanged(ui::SelectionCause cause) noexcept {
    if (syncingSelection_) {
        return;
    }

    UpdateFooter();
    // 프로그램 선택과 다시 채움 정리(접힌 부모 아래·검색에 빠진 행을 트리 선택에서 뺌)는 사용자가
    // 고른 것이 아니다 — 문서 선택은 그대로 둔다(UE
    // SSceneOutliner::OnOutlinerTreeSelectionChanged가 ESelectInfo::Direct를 무시하는 것과 같다).
    if (cause == ui::SelectionCause::Direct) {
        return;
    }

    if (document_ == nullptr || !worldSource_.IsOpen()) {
        return;
    }

    if (cause == ui::SelectionCause::Key && tree_->IsEveryItemSelected()) {
        // 트리의 Ctrl+A다. 레벨의 전체 선택처럼 레벨 스크립트를 뺀다(LevelScript 11.10절).
        DeselectLevelScript();
    }

    RememberOwnSelection();
    Array<ObjectHandle> actors(allocator_);
    if (!SelectedObjects(actors)) {
        SyncTreeSelection();
        return;
    }

    // 이 선택 알림은 Outliner가 보낸 것이다(밖에서 바뀐 선택 보이기를 하지 않는다).
    applyingSelection_ = true;
    const CommandResult result = OutlinerActions::Select(Target(), actors.View());
    applyingSelection_ = false;
    if (result.status != CommandStatus::Success) {
        WarnOutlinerCommand(result, "select the actors");
        SyncTreeSelection();
        return;
    }

    // 문서 선택이 이미 같았으면 알림이 오지 않는다 — 트리가 맞춘 것은 여기서 기억한다.
    RememberSyncedActors();
}

void OutlinerView::RememberOwnSelection() noexcept {
    ownSelection_.Clear();
    for (const uint64 key : tree_->SelectedKeys()) {
        const bool own = key == OutlinerWorldItemKey || model_.IsFolder(model_.FindByKey(key));
        if (own && !ownSelection_.TryPushBack(key)) {
            Log::Warning(LogLevelEditor,
                         "The Outliner could not remember the selected World and folder rows");
            return;
        }
    }
}

void OutlinerView::SelectOnlyRow(uint64 key) noexcept {
    if (!tree_) {
        return;
    }

    // 비우기·고르기가 알림을 두 번 내므로 마커 안에서 바꾸고 한 번만 보낸다(Undo가 앞 선택으로
    // 돌아간다).
    syncingSelection_ = true;
    tree_->ClearSelection();
    const Result<void> selected = tree_->SetItemSelection(key, true);
    syncingSelection_ = false;
    WarnOutlinerFailure(selected, "select the pressed actor");
    OnTreeSelectionChanged(ui::SelectionCause::Pointer);
}

bool OutlinerView::DocumentActors(Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    World* world = Target().world;
    if (document_ == nullptr || world == nullptr) {
        return true;
    }

    // 컴포넌트는 행이 없으므로 그 Actor로 본다(47장 STD292).
    LevelSelectionView selected(allocator_);
    if (selected.Read(*world, document_->Selection().Elements()) &&
        out.TryAppend(selected.Actors())) {
        return true;
    }

    Log::Warning(LogLevelEditor, "The Outliner could not read the level selection");
    out.Clear();
    return false;
}

void OutlinerView::RememberSyncedActors() noexcept {
    (void)DocumentActors(syncedActors_);
}

bool OutlinerView::IsDocumentSelectionSynced() const noexcept {
    Array<ObjectHandle> selected(allocator_);
    if (!DocumentActors(selected) || selected.Size() != syncedActors_.Size()) {
        return false;
    }

    for (const ObjectHandle actor : selected) {
        if (!syncedActors_.Contains(actor)) {
            return false;
        }
    }

    return true;
}

void OutlinerView::SyncTreeSelection() noexcept {
    if (!tree_) {
        return;
    }

    Array<uint64> wanted(allocator_);
    if (!DocumentSelectionKeys(wanted)) {
        return;
    }

    // World 줄·폴더 고름은 트리에만 있다(문서 선택에 없다 — 41장 41.4절 3·46.5절): 문서에서 고른
    // Actor가 마지막으로 맞춘 것 그대로면(Outliner가 보낸 선택·다시 만들기·검색·접기) 남고, 밖에서
    // 바뀌면 풀린다(UE 레벨 선택 동기). 접히거나 걸러져 행이 없는 것은 기억만 하고 다시 보일 때
    // 고른다.
    const bool keepOwn = IsDocumentSelectionSynced();
    RememberSyncedActors();
    if (!keepOwn) {
        ownSelection_.Clear();
    }

    for (const uint64 key : ownSelection_) {
        if (tree_->FindIndex(key) && !wanted.TryPushBack(key)) {
            Log::Warning(LogLevelEditor,
                         "The Outliner could not keep the World and folder rows selected");
            break;
        }
    }

    bool same = wanted.Size() == tree_->SelectedKeys().Size();
    for (usize i = 0; same && i < wanted.Size(); ++i) {
        same = tree_->IsSelected(wanted[i]);
    }

    if (same) {
        return;
    }

    syncingSelection_ = true;
    tree_->ClearSelection();
    for (const uint64 key : wanted) {
        WarnOutlinerFailure(tree_->SetItemSelection(key, true), "show a selected actor");
    }

    syncingSelection_ = false;
    UpdateFooter();
}

void OutlinerView::RevealLastSelected() noexcept {
    if (document_ == nullptr || !tree_) {
        return;
    }

    // 행이 있는 마지막 것이다(컴포넌트를 골랐으면 그 앞의 소유 Actor — 47장 STD292).
    const Span<const ObjectHandle> selected = document_->Selection().Elements();
    uint32 index = OutlinerNoItem;
    for (usize at = selected.Size(); at > 0 && index == OutlinerNoItem; --at) {
        index = model_.FindByActor(selected[at - 1]);
    }

    if (index == OutlinerNoItem) {
        return;
    }

    // 접힌 조상을 펼친 뒤 굴린다(UE SSceneOutliner::ScrollItemIntoView — 부모를 펼친다). 펼치면
    // 숨어 있던 선택이 보이므로 트리 선택을 다시 맞춘다. 검색에 빠진 항목은 보일 행이 없다.
    if (ExpandAncestors(index)) {
        SyncTreeSelection();
    }

    RevealKey(model_.Item(index).key);
}

bool OutlinerView::ExpandAncestors(uint32 index) noexcept {
    bool expanded = false;
    // World 줄은 모든 항목의 조상이다(41장 41.4절 1).
    if (!tree_->IsExpanded(OutlinerWorldItemKey)) {
        WarnOutlinerFailure(tree_->SetExpanded(OutlinerWorldItemKey, true), "expand the World row");
        expanded = true;
    }

    for (uint32 parent = model_.Item(index).parent; parent != OutlinerNoItem;
         parent = model_.Item(parent).parent) {
        const uint64 key = model_.Item(parent).key;
        if (!tree_->IsExpanded(key)) {
            WarnOutlinerFailure(tree_->SetExpanded(key, true), "expand a parent row");
            expanded = true;
        }
    }

    return expanded;
}

void OutlinerView::RunSelectionReveal() noexcept {
    // 다시 만들기가 밀려 있으면 그 뒤에 한다(새 Actor 행은 다시 만든 뒤에 생긴다).
    if (!revealSelectionPending_ || rebuildPending_) {
        return;
    }

    revealSelectionPending_ = false;
    RevealLastSelected();
}

void OutlinerView::RevealKey(uint64 key) noexcept {
    if (!tree_) {
        return;
    }

    // 거른 목록에 없거나 접힌 부모 아래면 보일 행이 없다 — 실패가 아니다.
    if (auto found = tree_->FindIndex(key)) {
        WarnOutlinerFailure(tree_->ScrollIndexIntoView(found.Value()), "scroll to an actor");
    }
}

OutlinerRow* OutlinerView::RowFor(uint64 key) const noexcept {
    if (!tree_) {
        return nullptr;
    }

    for (usize i = 0; i < tree_->ChildCount(); ++i) {
        auto* row = ui::ElementCast<OutlinerRow>(tree_->ChildAt(i));
        if (row != nullptr && row->Key() == key) {
            return row;
        }
    }

    return nullptr;
}

uint64 OutlinerView::RowKeyAt(Vec2 window) const noexcept {
    if (!tree_) {
        return OutlinerNoItem;
    }

    for (usize i = 0; i < tree_->ChildCount(); ++i) {
        auto* row = ui::ElementCast<OutlinerRow>(tree_->ChildAt(i));
        if (row != nullptr && row->GetGeometry().Contains(window)) {
            return row->Key();
        }
    }

    return OutlinerNoItem;
}

bool OutlinerView::ValidateName(uint64 key, StringView text, Text& error) noexcept {
    const uint32 index = model_.FindByKey(key);
    if (model_.IsFolder(index)) {
        switch (ActorFolders::CheckName(model_.Folders(), model_.Item(index).folder, text)) {
        case ActorFolderNameIssue::None:
            return true;
        case ActorFolderNameIssue::Empty:
            error = EmptyNameText;
            return false;
        case ActorFolderNameIssue::TooLong:
            error = LongNameText;
            return false;
        case ActorFolderNameIssue::InvalidCharacter:
            error = FolderCharacterText;
            return false;
        case ActorFolderNameIssue::AlreadyExists:
            error = FolderExistsText;
            return false;
        }

        return false;
    }

    switch (OutlinerActions::ValidateLabel(text)) {
    case OutlinerLabelIssue::None:
        return true;
    case OutlinerLabelIssue::Empty:
        error = EmptyNameText;
        return false;
    case OutlinerLabelIssue::TooLong:
        error = LongNameText;
        return false;
    }

    return false;
}

void OutlinerView::CommitRename(uint64 key, StringView text, ui::TextCommitReason reason) noexcept {
    // 취소(Esc·검사 실패)는 원래 이름으로 온다 — 바꿀 것이 없다.
    if (reason == ui::TextCommitReason::Cleared) {
        return;
    }

    if (levelChangedPending_ || !AllowsStructure()) {
        // 이름을 고치는 사이 보는 World가 바뀌었다. 줄은 앞 World의 것이다.
        ScheduleRebuild(false);
        return;
    }

    const uint32 index = model_.FindByKey(key);
    WorldDocument* document = worldSource_.Document();
    if (index == OutlinerNoItem || document == nullptr) {
        return;
    }

    const OutlinerItem& item = model_.Item(index);
    const CommandResult result =
        item.kind == OutlinerItemKind::Folder
            ? OutlinerFolderActions::Rename(Target(), document->Revision(), item.folder, text)
            : OutlinerActions::Rename(Target(), document->Revision(), item.actor, text);
    if (result.status != CommandStatus::Success) {
        // 행이 입력한 글을 보이고 있다 — 다시 만들어 모델 이름으로 되돌린다.
        WarnOutlinerCommand(result, "rename the item");
        ScheduleRebuild(false);
        return;
    }

    // 정렬 규칙대로 다시 놓인 항목이 보이게 한다(다시 만들기 뒤 — 같은 프레임 타이머).
    pendingReveal_ = key;
    ScheduleRebuild(false);
}

void OutlinerView::BeginRename(uint32 user, bool deferred) noexcept {
    if (!tree_ || tree_->SelectedKeys().Size() != 1) {
        return;
    }

    const uint64 key = tree_->SelectedKeys()[0];
    // World 줄과 레벨 스크립트는 이름을 바꿀 수 없다.
    const uint32 index = model_.FindByKey(key);
    if (index == OutlinerNoItem || model_.IsLevelScript(index)) {
        return;
    }

    RevealKey(key);
    OutlinerRow* row = deferred ? nullptr : RowFor(key);
    if (row != nullptr) {
        row->Label()->EnterEditingMode(user);
        return;
    }

    // 메뉴가 닫혀 초점이 돌아온 뒤·스크롤로 행이 생긴 뒤에 연다.
    pendingRename_ = key;
    pendingRenameUser_ = user;
    pendingRenameFrames_ = 0;
    if (auto started = StartFrameWork(); !started) {
        WarnOutlinerFailure(started, "defer the rename");
        pendingRename_.Reset();
    }
}

void OutlinerView::DeleteSelection() noexcept {
    // viewport의 Delete와 같은 길이다(47.6.1절 9 — 컴포넌트를 골랐으면 컴포넌트를 지운다).
    deletion_.Run(
        {.source = worldSource_,
         .from = *this,
         .shaper = shaper_,
         .run = LevelDeletion::DeleteFunction::CreateRaw(this, &OutlinerView::DeleteSelected)});
}

CommandResult OutlinerView::DeleteSelected(const OutlinerEditTarget& target) noexcept {
    Array<Guid> folders(allocator_);
    if (!SelectedFolders(folders)) {
        CommandResult failed;
        failed.status = CommandStatus::Failed;
        failed.error = ErrorCode::OutOfMemory;
        failed.revision = target.document->Revision();
        return failed;
    }

    // 폴더도 골랐으면 한 기록으로 함께 지운다(46.5절).
    return folders.IsEmpty()
               ? LevelSelection::Delete(target)
               : OutlinerFolderActions::Delete(target, target.document->Revision(), folders.View());
}

Result<void> OutlinerView::BuildCommands() noexcept {
    const ui::CommandSet* generic =
        shellCommands_ != nullptr ? shellCommands_->FindSet(GenericCommandSetName) : nullptr;
    if (generic == nullptr) {
        // 목록 없이 간다 — Rename·Delete 키와 문맥 메뉴 명령 항목이 빠진다(26.5절 4).
        Log::Warning(LogLevelEditor,
                     "The Outliner has no Generic command set; Rename and Delete are unavailable");
        return Result<void>::Success();
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *generic,
                                                    shellCommands_->Bindings());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    // Rename은 키·메뉴 어느 쪽이든 다음 프레임에 연다(메뉴가 닫혀 초점이 돌아온 뒤 — 26.5절 4).
    OutlinerView* self = this;
    auto mapped = list.Value()->Map(
        GenericRenameCommand,
        {.execute = Delegate<void()>::CreateLambda(
             [self]() noexcept { self->BeginRename(self->CommandUser(), true); }),
         // 고른 것이 Actor나 폴더 하나일 때다(World 줄과 레벨 스크립트는 이름을 바꿀 수 없다
         // — 41.4절 2).
         .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
             return self->AllowsStructure() && self->tree_ &&
                    self->tree_->SelectedKeys().Size() == 1 && !self->HasSelectedLevelScript() &&
                    self->model_.FindByKey(self->tree_->SelectedKeys()[0]) != OutlinerNoItem;
         })});
    if (mapped) {
        // 지울 것을 골랐을 때다(World 줄만이면 꺼짐 — 41.4절 3). 편집 모드에 먼저 묻는다.
        // 레벨 스크립트가 섞이면 끈다: 나머지만 지우지 않는다(LevelScript 11.10절).
        edits_.Initialize(
            {.owner = this,
             .modes = modes_,
             .tryout = menuContext_.tryout,
             .isDraggingGizmo = Delegate<bool()>::CreateLambda([self]() noexcept {
                 return self->viewports_ != nullptr && self->viewports_->IsDraggingGizmo();
             }),
             .canDelete = Delegate<bool()>::CreateLambda([self]() noexcept {
                 // 검색에 빠진 줄도 문서에서는 골라져 있어 트리 대신 문서의 선택을 본다.
                 return self->AllowsStructure() &&
                        (LevelSelection::CanDelete(self->Target()) ||
                         (self->HasSelectedFolder() &&
                          !LevelSelection::HasLevelScript(self->Target())));
             }),
             .deleteSelection =
                 Delegate<void()>::CreateLambda([self]() noexcept { self->DeleteSelection(); }),
             .canDuplicate = Delegate<bool()>::CreateLambda([self]() noexcept {
                 return self->AllowsStructure() && LevelDuplication::CanRun(self->Target());
             }),
             .duplicateSelection = Delegate<void()>::CreateLambda([self]() noexcept {
                 DuplicateLevelSelection(self->allocator_, self->worldSource_, self->viewports_,
                                         self->notifications_);
             })});
        mapped = edits_.Map(*list.Value(), *generic);
    }

    // Ctrl+A다(트리 밖에 초점이 있을 때도 — 트리 초점이면 목록이 먼저 받는다).
    if (mapped) {
        mapped = MapLevelSelectAllCommand(*list.Value(), allocator_, worldSource_);
    }

    if (!mapped) {
        return mapped;
    }

    commands_ = Move(list.Value());
    return BuildLevelCommands();
}

Result<void> OutlinerView::BuildLevelCommands() noexcept {
    const ui::CommandSet* level = shellCommands_->FindSet(LevelEditorCommandSetName);
    if (level == nullptr) {
        Log::Warning(LogLevelEditor, "The Outliner has no level editor command set; the selection "
                                     "shortcuts are unavailable");
        return Result<void>::Success();
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *level,
                                                    shellCommands_->Bindings());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    OutlinerView* self = this;
    if (auto mapped = MapLevelCommands(*list.Value(), allocator_, worldSource_); !mapped) {
        return mapped;
    }

    // Detach(36.3절 19 — 문맥 메뉴 Actor Options·Attach To "None" 행).
    auto detach = list.Value()->Map(
        LevelEditorDetachCommand,
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->DetachSelection(); }),
         .canExecute =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanDetach(); })});
    if (!detach) {
        return detach;
    }

    // Asset Options(36.3절 20): Browse to Asset(s), Edit Asset(여럿이면 묻는다), Edit Multiple
    // Assets(묻지 않는다).
    const auto canEdit = [self]() noexcept {
        return Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanEditAssets(); });
    };
    auto browse = list.Value()->Map(
        LevelEditorBrowseToAssetCommand,
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->BrowseToAssets(); }),
         .canExecute = Delegate<bool()>::CreateLambda(
             [self]() noexcept { return self->CanBrowseToAssets(); })});
    if (browse) {
        browse = list.Value()->Map(LevelEditorEditAssetCommand,
                                   {.execute = Delegate<void()>::CreateLambda(
                                        [self]() noexcept { self->EditAssets(true); }),
                                    .canExecute = canEdit()});
    }

    if (browse) {
        browse = list.Value()->Map(LevelEditorEditAssetsCommand,
                                   {.execute = Delegate<void()>::CreateLambda(
                                        [self]() noexcept { self->EditAssets(false); }),
                                    .canExecute = canEdit()});
    }

    // 바뀐 값 가져오기다(54.7절).
    if (browse) {
        browse = MapKeepSimulationCommand(*list.Value(), allocator_, worldSource_, session_,
                                          notifications_);
    }

    if (!browse) {
        return browse;
    }

    levelCommands_ = Move(list.Value());
    return Result<void>::Success();
}

bool OutlinerView::YieldsToTryout(const ui::KeyChord& chord) const noexcept {
    return LevelEditorYieldsToTryout(menuContext_.tryout, shellCommands_, chord);
}

uint32 OutlinerView::CommandUser() const noexcept {
    const ui::Application* application = ui::Application::Find(*this);
    return application != nullptr ? application->LastInputUser() : 0;
}

Result<void> OutlinerView::OpenContextMenu(Vec2 local, uint32 user) noexcept {
    if (!contextMenu_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return contextMenu_->OpenAt(local, user, ui::FocusCause::Pointer);
}

bool OutlinerView::CanStep(bool undo) const noexcept {
    const WorldDocument* document = worldSource_.Document();
    if (document == nullptr) {
        return false;
    }

    return undo ? document->History().CanUndo().allowed : document->History().CanRedo().allowed;
}

void OutlinerView::Step(bool undo) noexcept {
    WorldDocument* document = worldSource_.Document();
    if (document == nullptr) {
        return;
    }

    const CommandHeader header{.requestId = ++requestId_, .document = document->Id()};
    WarnOutlinerCommand(undo ? worldSource_.Commands().Undo(header)
                             : worldSource_.Commands().Redo(header),
                        undo ? StringView("undo") : StringView("redo"));
}

Result<SharedPtr<ui::Element>> OutlinerView::MakeContextMenu() noexcept {
    if (menus_ == nullptr) {
        Log::Warning(LogLevelEditor, "The Outliner context menu needs the shell menu registry");
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *contextMenu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    // 등록부의 Outliner 문맥 메뉴를 이 본체를 문맥 객체로 채운다(25장 STD82).
    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    MenuFillContext fill;
    Result<void> filled = fill.Add(*this);
    // 배치 묶음(Place Actor)이 찾는 레벨 편집 메뉴 문맥이다(36장 36.3절 17).
    if (filled) {
        filled = fill.Add(menuContext_);
    }

    if (filled && commands_) {
        filled = fill.AddCommands(*commands_);
    }

    if (filled && levelCommands_) {
        filled = fill.AddCommands(*levelCommands_);
    }

    if (filled) {
        filled = menus_->Fill(OutlinerContextMenuName, menu, fill);
    }

    if (!filled) {
        Log::Warning(LogLevelEditor, "The Outliner context menu could not be filled ({Error})",
                     ErrorCodeName(filled.Error()));
        return Result<SharedPtr<ui::Element>>::Failure(filled.Error());
    }

    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

void OutlinerView::FillMenuSection(OutlinerMenuSection section, ui::MenuBuilder& menu) noexcept {
    // 동적 묶음은 Asset Options·Actor Options와 History다(Rename·Delete는 정적 명령 항목 — 26장
    // STD89).
    if (section == OutlinerMenuSection::ActorAsset) {
        FillAssetOptions(menu);
        return;
    }

    if (section == OutlinerMenuSection::ActorOptions) {
        FillActorOptions(menu);
        return;
    }

    if (section == OutlinerMenuSection::ActorPreview) {
        // 도는 게임의 Actor를 골랐을 때만이다. 바뀐 값이 없으면 항목이 꺼진다.
        if (levelCommands_ && OffersSimulationChanges(worldSource_, session_)) {
            menu.AddCommand(LevelEditorKeepSimulationChangesCommand, *levelCommands_);
        }

        return;
    }

    if (section == OutlinerMenuSection::World) {
        FillHierarchySection(menu);
        return;
    }

    if (section == OutlinerMenuSection::CurrentFolder) {
        FillCurrentFolder(menu);
        return;
    }

    OutlinerView* self = this;
    const ui::KeyChord undoChord =
        commands_ ? CommandShortcut(*commands_, GenericUndoCommand) : ui::KeyChord{};
    const ui::KeyChord redoChord =
        commands_ ? CommandShortcut(*commands_, GenericRedoCommand) : ui::KeyChord{};
    const WorldDocument* document = worldSource_.Document();
    menu.AddEntry(
        UndoMenuText(document),
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Step(true); }),
         .canExecute =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanStep(true); })},
        undoChord);
    menu.AddEntry(
        RedoMenuText(document),
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Step(false); }),
         .canExecute =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanStep(false); })},
        redoChord);
}

ui::KeyReply OutlinerView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 범위 목록에 묻는다 — 바인딩이 키를 정하고, 켜지지 않은 명령은 키를 위로 넘긴다(UE
    // SSceneOutliner::OnKeyDown ProcessCommandBindings, 26장 STD88). Tryout 중 Tryout 키는 레벨
    // 목록이 보지 않는다(창 목록이 받는다 — Escape는 Stop, 36장 36.3절 18). 둘 다 받지 않은 키
    // 가운데 선택에 쓰는 viewport 키(F·W·E·R·Space·Ctrl+`)는 지금 viewport가 받는다(37장 37.17절
    // STD276 — 초점은 Outliner에 남는다).
    if (key.input.type == input::InputEventType::KeyDown &&
        ((commands_ && commands_->Process(key.chord, key.input.repeat)) ||
         (levelCommands_ && !YieldsToTryout(key.chord) &&
          levelCommands_->Process(key.chord, key.input.repeat)) ||
         (viewports_ != nullptr && viewports_->ProcessForwardedKey(key.chord, key.input.repeat)))) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply OutlinerView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    // 문맥 메뉴는 트리 영역(행·빈 자리)에서만 연다 — 검색 줄·열 머리는 제 메뉴가 있다(UE
    // SSceneOutliner OnContextMenuOpening이 트리에 걸린다).
    if (!tree_ || !worldSource_.IsOpen() || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up) ||
        !tree_->GetGeometry().Contains(event.position)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Up) {
        // 누른 행이 선택돼 있지 않으면 그것만 고른다(UE 오른쪽 누름 선택 — 문서 선택도 바뀐다).
        const uint64 key = RowKeyAt(event.position);
        if (key != OutlinerNoItem && !tree_->IsSelected(key)) {
            SelectOnlyRow(key);
        }

        ui::AffineTransform2D inverse;
        if (GetGeometry().render.TryInverse(inverse)) {
            WarnOutlinerFailure(OpenContextMenu(inverse.Apply(event.position), event.userId),
                                "open the context menu");
        }
    }

    return {.handled = true};
}

} // namespace rocks::editor
