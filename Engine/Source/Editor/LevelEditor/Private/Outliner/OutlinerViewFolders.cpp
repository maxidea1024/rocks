#include "OutlinerView.h"

#include "OutlinerFolderPicker.h"
#include "OutlinerRow.h"
#include "OutlinerViewWarnings.h"

#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>

// Outliner 본체의 Actor 폴더 부분이다(Docs/Design/RocksStrata 46.5절 — UE SSceneOutliner·
// FActorFolderTreeItem): 도구 줄 단추와 문맥 메뉴(Create Folder·Create Subfolder·Select·Move To),
// 만든 폴더 고르기와 이름 편집, 끄는 동안 접힌 폴더 펼치기.
namespace rocks::editor {

namespace {

// 단추·메뉴 글이다(UE SSceneOutliner.cpp·ActorBrowsingMode.cpp·FolderTreeItem.cpp).
constexpr TextLiteral CreateFolderText = Loc("Outliner.CreateFolder", "Create Folder");
constexpr TextLiteral CreateFolderToolTipText =
    Loc("Outliner.CreateFolder.ToolTip", "Create a new folder containing the current selection");
constexpr TextLiteral CreateSubfolderText = Loc("Outliner.CreateSubfolder", "Create Sub Folder");
constexpr TextLiteral DuplicateHierarchyText =
    Loc("Outliner.DuplicateHierarchy", "Duplicate Hierarchy");
constexpr TextLiteral FolderSelectText = Loc("Outliner.Folder.Select", "Select");
constexpr TextLiteral FolderSelectToolTipText =
    Loc("Outliner.Folder.Select.ToolTip", "Select the contents of the current selection");
constexpr TextLiteral ImmediateChildrenText =
    Loc("Outliner.Folder.ImmediateChildren", "Immediate Children");
constexpr TextLiteral ImmediateChildrenToolTipText = Loc(
    "Outliner.Folder.ImmediateChildren.ToolTip", "Select the actors directly inside the folders");
constexpr TextLiteral AllDescendantsText = Loc("Outliner.Folder.AllDescendants", "All Descendants");
constexpr TextLiteral AllDescendantsToolTipText =
    Loc("Outliner.Folder.AllDescendants.ToolTip",
        "Select every actor inside the folders and their subfolders");
constexpr TextLiteral MoveToText = Loc("Outliner.MoveTo", "Move To");
constexpr TextLiteral MoveToToolTipText =
    Loc("Outliner.MoveTo.ToolTip", "Move selection to another folder");
constexpr TextLiteral CreateNewFolderText = Loc("Outliner.MoveTo.NewFolder", "Create New Folder");
constexpr TextLiteral MoveToRootText = Loc("Outliner.MoveTo.Root", "Root");

constexpr Vec2 CreateFolderIconSize{16.0f, 16.0f};
// 끄는 것을 접힌 폴더 위에 두고 이만큼 지나면 펼친다.
constexpr double HoverExpandSeconds = 0.7;

} // namespace

ui::Button* OutlinerView::CreateFolderButton() const noexcept {
    return createFolder_.Get();
}

Result<SharedPtr<ui::Button>> OutlinerView::MakeCreateFolderButton() noexcept {
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!icon || !button) {
        return Result<SharedPtr<ui::Button>>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(CreateFolderIconSize);
    auto ready = icon.Value()->SetStyleBrush(
        ui::StyleBrush::SvgForeground(OutlinerCreateFolderIcon, CreateFolderIconSize));
    if (ready) {
        ready = button.Value()->Construct({.content = icon.Value(),
                                           .style = ui::SimpleButtonStyle(),
                                           .contentPadding = OutlinerCreateFolderPadding,
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = ui::SetTextToolTip(*button.Value(), allocator_, shaper_, CreateFolderToolTipText);
    }

    if (!ready) {
        return Result<SharedPtr<ui::Button>>::Failure(ready.Error());
    }

    OutlinerView* self = this;
    button.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([self]() noexcept { self->CreateFolder(); }));
    if (auto bound = button.Value()->BindEnabled(
            Delegate<bool()>::CreateLambda([self]() noexcept { return self->AllowsStructure(); }));
        !bound) {
        return Result<SharedPtr<ui::Button>>::Failure(bound.Error());
    }

    return button;
}

bool OutlinerView::SelectedFolders(Array<Guid>& out) const noexcept {
    out.Clear();
    if (!tree_) {
        return true;
    }

    for (const uint64 key : tree_->SelectedKeys()) {
        const uint32 index = model_.FindByKey(key);
        if (model_.IsFolder(index) && !out.TryPushBack(model_.Item(index).folder)) {
            Log::Warning(LogLevelEditor, "The selected Outliner folders could not be listed");
            return false;
        }
    }

    return true;
}

bool OutlinerView::FolderCommandItems(Array<ObjectHandle>& actors,
                                      Array<Guid>& folders) const noexcept {
    return actorMenu_.SelectedActors(actors) && SelectedFolders(folders);
}

bool OutlinerView::HasSelectedFolder() const noexcept {
    if (!tree_) {
        return false;
    }

    for (const uint64 key : tree_->SelectedKeys()) {
        if (model_.IsFolder(model_.FindByKey(key))) {
            return true;
        }
    }

    return false;
}

uint32 OutlinerView::OnlySelectedFolder() const noexcept {
    if (!tree_ || tree_->SelectedKeys().Size() != 1) {
        return OutlinerNoItem;
    }

    const uint32 index = model_.FindByKey(tree_->SelectedKeys()[0]);
    return model_.IsFolder(index) ? index : OutlinerNoItem;
}

void OutlinerView::CreateFolder() noexcept {
    // 미룬 다시 만들기가 있으면 고른 것이 앞 모델의 것이다.
    FlushRebuild();
    Array<ObjectHandle> actors(allocator_);
    Array<Guid> folders(allocator_);
    const WorldDocument* document = worldSource_.Document();
    if (document == nullptr) {
        Log::Warning(LogLevelEditor, "Create Folder is ignored: no level is open");
        return;
    }

    if (!FolderCommandItems(actors, folders)) {
        return;
    }

    Guid created;
    const CommandResult result = OutlinerFolderActions::Create(
        Target(), document->Revision(), actors.View(), folders.View(), created);
    ShowCreatedFolder(result, created);
}

void OutlinerView::CreateSubfolder() noexcept {
    FlushRebuild();
    const uint32 parent = OnlySelectedFolder();
    const WorldDocument* document = worldSource_.Document();
    if (parent == OutlinerNoItem || document == nullptr) {
        return;
    }

    Guid created;
    const CommandResult result = OutlinerFolderActions::CreateInside(
        Target(), document->Revision(), model_.Item(parent).folder, created);
    ShowCreatedFolder(result, created);
}

void OutlinerView::ShowCreatedFolder(const CommandResult& result, const Guid& created) noexcept {
    if (!result.IsSuccess()) {
        WarnOutlinerCommand(result, "create a folder");
        return;
    }

    // 빈 폴더를 감추고 있어도 방금 만든 것은 보인다.
    WarnOutlinerFailure(model_.KeepFolders(Span<const Guid>(&created, 1)), "keep the new folder");
    pendingFolder_ = created;
    ScheduleRebuild(false);
    // 화면 트리에 붙지 않아 바로 다시 만들었으면 지금 고른다.
    RunPendingFolder();
}

void OutlinerView::RunPendingFolder() noexcept {
    if (!pendingFolder_ || rebuildPending_ || !tree_) {
        return;
    }

    const uint32 index = model_.FindByFolder(*pendingFolder_);
    pendingFolder_.Reset();
    // 만든 뒤 바로 되돌렸다.
    if (index == OutlinerNoItem) {
        return;
    }

    // 검색에 걸러지면 새 폴더가 보이지 않으므로 검색을 지운다.
    if (!model_.Item(index).included) {
        WarnOutlinerFailure(search_->SetText({}), "clear the search");
        ApplyFilter({});
    }

    (void)ExpandAncestors(index);
    // 새 폴더는 펼쳐 둔다(UE 새 폴더의 처음 상태 — 넣은 것이 바로 보인다).
    const uint64 key = model_.Item(index).key;
    WarnOutlinerFailure(tree_->SetExpanded(key, true), "expand the new folder");
    // 문서 선택은 만든 명령이 이미 비웠다 — 트리에서만 고른다.
    syncingSelection_ = true;
    tree_->ClearSelection();
    WarnOutlinerFailure(tree_->SetItemSelection(key, true), "select the new folder");
    syncingSelection_ = false;
    RememberOwnSelection();
    UpdateFooter();
    BeginRename(CommandUser(), true);
}

bool OutlinerView::FolderContents(bool descendants, Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    Array<Guid> folders(allocator_);
    if (!SelectedFolders(folders)) {
        return false;
    }

    for (const Guid& folder : folders) {
        // 부모와 하위 폴더를 함께 골랐으면 하위 폴더의 것은 부모가 이미 더했다.
        bool covered = false;
        for (const Guid& other : folders) {
            covered = covered ||
                      (descendants && other != folder && model_.Folders().IsInside(folder, other));
        }

        if (covered) {
            continue;
        }

        if (auto added = model_.AppendFolderActors(model_.FindByFolder(folder), descendants, out);
            !added) {
            WarnOutlinerFailure(added, "list the folder contents");
            return false;
        }
    }

    return !out.IsEmpty();
}

void OutlinerView::SelectFolderContents(bool descendants) noexcept {
    Array<ObjectHandle> actors(allocator_);
    if (FolderContents(descendants, actors)) {
        WarnOutlinerCommand(OutlinerActions::Select(Target(), actors.View()),
                            "select the folder contents");
    }
}

void OutlinerView::FillHierarchySection(ui::MenuBuilder& menu) noexcept {
    if (!worldSource_.IsOpen() || !tree_) {
        return;
    }

    FillWorldSection(menu);
    FillLevelScriptSection(menu);
    OutlinerView* self = this;
    const auto canEdit = [self]() noexcept { return self->AllowsStructure(); };
    Array<ObjectHandle> actors(allocator_);
    Array<Guid> folders(allocator_);
    const bool listed = FolderCommandItems(actors, folders);
    const bool worldSelected = tree_->IsSelected(OutlinerWorldItemKey);
    // 고른 것이 없거나 World 줄만 골랐을 때다(UE). 다른 것을 골랐으면 Move To에 새 폴더가 있다.
    if (listed && actors.IsEmpty() && folders.IsEmpty()) {
        menu.AddEntry(
            Text(CreateFolderText),
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->CreateFolder(); }),
             .canExecute = Delegate<bool()>::CreateLambda(canEdit),
             .icon = OutlinerCreateFolderIcon,
             .toolTip = Text(CreateFolderToolTipText)});
    }

    if (OnlySelectedFolder() != OutlinerNoItem) {
        menu.AddEntry(Text(CreateSubfolderText),
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->CreateSubfolder(); }),
                       .canExecute = Delegate<bool()>::CreateLambda(canEdit),
                       .icon = OutlinerCreateFolderIcon});
        menu.AddEntry(Text(DuplicateHierarchyText),
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->DuplicateFolderHierarchy(); }),
                       .canExecute = Delegate<bool()>::CreateLambda(canEdit)});
    }

    // World 줄이 섞이면 없다(UE NumWorldsSelected).
    if (listed && actors.IsEmpty() && !folders.IsEmpty() && !worldSelected) {
        menu.AddSubMenu(Text(FolderSelectText),
                        ui::MenuFill::CreateLambda([self](ui::MenuBuilder& sub) noexcept {
                            return self->FillFolderSelect(sub);
                        }),
                        {.toolTip = Text(FolderSelectToolTipText)});
    }
}

void OutlinerView::FillItemsSection(ui::MenuBuilder& menu) noexcept {
    Array<ObjectHandle> actors(allocator_);
    Array<Guid> folders(allocator_);
    // World 줄이 섞이면 묶음이 없다(UE NumWorldsSelected).
    if (!worldSource_.IsOpen() || !tree_ || !FolderCommandItems(actors, folders) ||
        (actors.IsEmpty() && folders.IsEmpty()) || tree_->IsSelected(OutlinerWorldItemKey)) {
        return;
    }

    OutlinerView* self = this;
    const auto canEdit = [self]() noexcept { return self->AllowsStructure(); };
    menu.AddSubMenu(Text(MoveToText),
                    ui::MenuFill::CreateLambda(
                        [self](ui::MenuBuilder& sub) noexcept { return self->FillMoveTo(sub); }),
                    {.canExecute = Delegate<bool()>::CreateLambda(canEdit),
                     .toolTip = Text(MoveToToolTipText)});
    // Actor를 골랐으면 Edit는 Actor Options에 있다. 폴더만 고른 메뉴에서도 이름을 바꾸고 지울 수
    // 있게 여기에 둔다(UE는 키로만 된다).
    if (actors.IsEmpty()) {
        actorMenu_.AddEditMenu(menu);
    }
}

Result<void> OutlinerView::FillFolderSelect(ui::MenuBuilder& menu) noexcept {
    OutlinerView* self = this;
    const auto add = [&](const TextLiteral& label, const TextLiteral& toolTip,
                         bool descendants) noexcept {
        menu.AddEntry(Text(label),
                      {.execute = Delegate<void()>::CreateLambda([self, descendants]() noexcept {
                           self->SelectFolderContents(descendants);
                       }),
                       .canExecute = Delegate<bool()>::CreateLambda([self, descendants]() noexcept {
                           Array<ObjectHandle> actors(self->allocator_);
                           return self->FolderContents(descendants, actors);
                       }),
                       .toolTip = Text(toolTip)});
    };
    add(ImmediateChildrenText, ImmediateChildrenToolTipText, false);
    add(AllDescendantsText, AllDescendantsToolTipText, true);
    return Result<void>::Success();
}

Result<void> OutlinerView::FillMoveTo(ui::MenuBuilder& menu) noexcept {
    Array<ObjectHandle> actors(allocator_);
    Array<Guid> folders(allocator_);
    World* world = worldSource_.GetWorld();
    if (world == nullptr || !FolderCommandItems(actors, folders)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    OutlinerView* self = this;
    menu.AddEntry(Text(CreateNewFolderText), {.execute = Delegate<void()>::CreateLambda(
                                                  [self]() noexcept { self->CreateFolder(); }),
                                              .icon = OutlinerCreateFolderIcon});
    // 이미 모두 맨 위면 꺼진다. 같은 이름의 폴더는 아래 목록과 같이 번호를 올려 옮긴다.
    const ActorFolderMoveIssue issue =
        OutlinerFolderActions::CheckDrop(allocator_, *world, model_.Folders(), Guid{},
                                         actors.View(), folders.View())
            .issue;
    const bool canMove =
        issue == ActorFolderMoveIssue::None || issue == ActorFolderMoveIssue::NameExists;
    menu.AddEntry(
        Text(MoveToRootText),
        {.execute =
             Delegate<void()>::CreateLambda([self]() noexcept { self->MoveSelectionTo(Guid{}); }),
         .canExecute = Delegate<bool()>::CreateLambda([canMove]() noexcept { return canMove; }),
         .icon = OutlinerWorldIcon});
    if (model_.Folders().Folders().IsEmpty()) {
        return Result<void>::Success();
    }

    menu.AddSeparator();
    auto picker = SharedPtr<OutlinerFolderPicker>::TryMake(allocator_, allocator_, model_, shaper_);
    if (!picker) {
        return Result<void>::Failure(picker.Error());
    }

    auto ready = picker.Value()->Initialize(
        folders.View(),
        Delegate<void(const Guid&)>::CreateLambda(
            [self](const Guid& folder) noexcept { self->MoveSelectionTo(folder); }));
    if (!ready) {
        WarnOutlinerFailure(ready, "make the Move To picker");
        return ready;
    }

    menu.AddWidget(Text(), picker.Value());
    return Result<void>::Success();
}

void OutlinerView::MoveSelectionTo(const Guid& folder) noexcept {
    // 메뉴 전체를 먼저 닫는다(Attach To와 같다).
    if (contextMenu_ && contextMenu_->IsOpen()) {
        contextMenu_->Close();
    }

    Array<ObjectHandle> actors(allocator_);
    Array<Guid> folders(allocator_);
    if (FolderCommandItems(actors, folders)) {
        MoveItems(folder, actors.View(), folders.View());
    }
}

void OutlinerView::MoveItems(const Guid& folder, Span<const ObjectHandle> actors,
                             Span<const Guid> folders) noexcept {
    const WorldDocument* document = worldSource_.Document();
    if (document == nullptr) {
        return;
    }

    // 새 부모를 펼치고 옮긴 첫 항목이 보이게 한다(UE SSceneOutliner Moved 처리). 화면 트리에 붙지
    // 않았으면 명령이 바로 다시 만들므로 먼저 건다.
    const uint32 parent = model_.FindByFolder(folder);
    if (parent != OutlinerNoItem) {
        pendingExpand_ = model_.Item(parent).key;
    }

    const uint32 first =
        folders.IsEmpty() ? model_.FindByActor(actors[0]) : model_.FindByFolder(folders[0]);
    if (first != OutlinerNoItem) {
        pendingReveal_ = model_.Item(first).key;
    }

    const CommandResult moved =
        OutlinerFolderActions::MoveTo(Target(), document->Revision(), folder, actors, folders);
    if (!moved.IsSuccess()) {
        pendingExpand_.Reset();
        pendingReveal_.Reset();
        WarnOutlinerCommand(moved, "move the items");
        return;
    }

    ScheduleRebuild(false);
    // 화면 트리에 붙지 않아 바로 다시 만들었으면 지금 펼친다.
    RunPendingExpand();
}

void OutlinerView::WatchHoverExpand(uint32 folder) noexcept {
    const bool collapsed = tree_ && model_.IsFolder(folder) && model_.ChildCount(folder) != 0 &&
                           !tree_->IsExpanded(model_.Item(folder).key);
    if (!collapsed) {
        hoverExpand_.Reset();
        hoverTimer_.Reset();
        return;
    }

    // 같은 폴더 위에서 움직이는 동안은 처음 시각을 지킨다.
    const uint64 key = model_.Item(folder).key;
    if (hoverExpand_ && *hoverExpand_ == key) {
        return;
    }

    hoverExpand_ = key;
    hoverTimer_.Reset();
    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (app == nullptr || !self) {
        return;
    }

    auto timer =
        app->StartTimer(self, HoverExpandSeconds,
                        Delegate<void()>::CreateLambda([this]() noexcept { RunHoverExpand(); }));
    if (!timer) {
        WarnOutlinerFailure(timer, "schedule expanding the folder under the drag");
        return;
    }

    hoverTimer_ = Move(timer.Value());
}

void OutlinerView::RunHoverExpand() noexcept {
    const Optional<uint64> key = hoverExpand_;
    WatchHoverExpand(OutlinerNoItem);
    if (key && tree_->FindIndex(*key)) {
        WarnOutlinerFailure(tree_->SetExpanded(*key, true), "expand the folder under the drag");
    }
}

} // namespace rocks::editor
