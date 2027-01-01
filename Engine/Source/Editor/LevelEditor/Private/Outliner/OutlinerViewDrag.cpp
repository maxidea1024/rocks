#include "OutlinerView.h"

#include "OutlinerViewWarnings.h"

#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/DragDrop/OutlinerDragOperation.h>
#include <Localization/Loc.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TreeView.h>

// Outliner 본체의 끌어 부모 바꾸기 부분이다(24.5절 세부 11 — UE FActorMode::ValidateDrop·
// OnDrop): 행 끌기 시작, Actor 행 놓기(Attach), 폴더 행·트리 빈 자리·World 줄 놓기(폴더나 맨 위로
// 옮기기 — 41장 41.4절 6·46.5절)의 판정과 놓기.
namespace rocks::editor {

namespace {

// 끌기 장식·놓기 판정 글이다(UE FActorMode::ValidateDrop — 세부 11).
constexpr TextLiteral DragActorsText =
    Loc("Outliner.Drag.Actors", "{Count, plural, one {# actor} other {# actors}}");
constexpr TextLiteral DragFoldersText =
    Loc("Outliner.Drag.Folders", "{Count, plural, one {# folder} other {# folders}}");
constexpr TextLiteral DragMixedText = Loc(
    "Outliner.Drag.Mixed", "{Folders, plural, one {# folder} other {# folders}}, {Actors, plural, "
                           "one {# actor} other {# actors}}");
constexpr TextLiteral DropInGameText =
    Loc("Outliner.Drop.InGame", "Actors cannot be moved while the game is running");
constexpr TextLiteral DropSelfText = Loc("Outliner.Drop.Self", "Cannot attach to itself");
constexpr TextLiteral DropChildText = Loc("Outliner.Drop.Child", "Cannot attach to a child");
constexpr TextLiteral DropNoRootText =
    Loc("Outliner.Drop.NoRoot", "The actor has no root component");
constexpr TextLiteral DropAttachedText = Loc("Outliner.Drop.Attached", "Already attached");
constexpr TextLiteral DropMobilityText =
    Loc("Outliner.Drop.Mobility",
        "Cannot attach an actor with Static mobility to an actor that is not Static");
constexpr TextLiteral DropOntoText = Loc("Outliner.Drop.Onto", "{Target}. {Reason}");
constexpr TextLiteral DropRootText = Loc("Outliner.Drop.Root", "Move to root");
constexpr TextLiteral DropAtRootText =
    Loc("Outliner.Drop.AtRoot", "{Name} is already assigned to root");
constexpr TextLiteral DropStaysText =
    Loc("Outliner.Drop.Stays", "{Name} always stays under {Parent}");
constexpr TextLiteral DropIntoText = Loc("Outliner.Drop.Into", "Move into \"{Folder}\"");
constexpr TextLiteral DropAtFolderText =
    Loc("Outliner.Drop.AtFolder", "{Name} is already assigned to {Folder}");
constexpr TextLiteral DropFolderExistsText =
    Loc("Outliner.Drop.FolderExists", "A folder called \"{Name}\" already exists at this level");
constexpr TextLiteral DropIntoItselfText =
    Loc("Outliner.Drop.IntoItself", "Cannot move \"{Name}\" to be a child of itself");
constexpr TextLiteral DropFolderOnActorText =
    Loc("Outliner.Drop.FolderOnActor", "Cannot attach folders to actors");

constexpr TextLiteral DropPlacedPrefabText =
    Loc("Outliner.Drop.PlacedPrefab",
        "Actors of a prefab instance cannot be moved or attached in the level yet");
constexpr TextLiteral DropOnLevelScriptText =
    Loc("Outliner.Drop.OnLevelScript", "Cannot attach to the level script");

// 부착 거부의 이유 글이다(없으면 빈 Optional — 지워진 Actor 등).
Optional<Text> OutlinerAttachReason(ActorAttachCheck check) noexcept {
    switch (check) {
    case ActorAttachCheck::Self:
        return Text(DropSelfText);
    case ActorAttachCheck::Descendant:
        return Text(DropChildText);
    case ActorAttachCheck::NoRootComponent:
        return Text(DropNoRootText);
    case ActorAttachCheck::AlreadyAttached:
        return Text(DropAttachedText);
    case ActorAttachCheck::MobilityMismatch:
        return Text(DropMobilityText);
    case ActorAttachCheck::PlacedPrefab:
        return Text(DropPlacedPrefabText);
    default:
        return {};
    }
}

} // namespace

ui::PointerReply OutlinerView::BeginRowDrag(uint64 key, const ui::PointerEvent&) noexcept {
    const uint32 pressed = model_.FindByKey(key);
    // 레벨 스크립트는 옮길 곳이 없다(LevelScript 11.10절).
    if (!tree_ || pressed == OutlinerNoItem || model_.IsLevelScript(pressed) ||
        worldSource_.Document() == nullptr) {
        return {};
    }

    // 고른 Actor와 폴더들이다. 누른 행이 선택에 없으면 그것만 골라 끈다(UE
    // STableRow::OnMouseButtonDown 은 누르는 순간 고르지 않은 행을 고른다 — 놓은 뒤에도 그 항목이
    // 선택돼 있다).
    if (!tree_->IsSelected(key)) {
        SelectOnlyRow(key);
    }

    Array<ObjectHandle> actors(allocator_);
    Array<Guid> folders(allocator_);
    if (!SelectedActors(actors) || !SelectedFolders(folders)) {
        return {};
    }

    if (actors.IsEmpty() && folders.IsEmpty()) {
        return {};
    }

    const auto actorCount = static_cast<int64>(actors.Size());
    const auto folderCount = static_cast<int64>(folders.Size());
    Text label;
    if (actorCount + folderCount == 1) {
        label = Text::FromValue(model_.Item(pressed).label.View());
    } else if (folders.IsEmpty()) {
        label = Text::Format(DragActorsText, {{"Count", actorCount}});
    } else if (actors.IsEmpty()) {
        label = Text::Format(DragFoldersText, {{"Count", folderCount}});
    } else {
        label = Text::Format(DragMixedText, {{"Folders", folderCount}, {"Actors", actorCount}});
    }

    auto operation = SharedPtr<OutlinerDragOperation>::TryMake(allocator_, allocator_, shaper_);
    auto ready = operation
                     ? operation.Value()->Initialize(actors.View(), folders.View(), Move(label))
                     : Result<void>::Failure(operation.Error());
    if (!ready) {
        WarnOutlinerFailure(ready, "start a drag");
        return {};
    }

    return ui::PointerReply{.handled = true, .beginDrag = operation.Value()};
}

ui::DragOverReply OutlinerView::DragOverRow(uint64 key, const ui::DragEvent& event) noexcept {
    auto* operation = ui::DragOperationCast<OutlinerDragOperation>(event.operation.Get());
    if (operation == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    // 행이 받으면 bubble이 여기서 멈춰 빈 자리 표시는 Leave를 받지 못한다 — 지운다(활성 강조는
    // 하나).
    areaHint_.Reset(*this);
    const uint32 index = model_.FindByKey(key);
    WatchHoverExpand(index);
    // World 줄은 뿌리다 — 빈 자리와 같다(UE World 줄 drop = 뿌리 폴더, 41장 41.4절 6).
    if (key == OutlinerWorldItemKey) {
        return MoveVerdict(*operation, Guid{});
    }

    if (model_.IsFolder(index)) {
        return MoveVerdict(*operation, model_.Item(index).folder);
    }

    World* world = worldSource_.GetWorld();
    if (world == nullptr || index == OutlinerNoItem) {
        operation->SetVerdict(ui::DragOverReply::Reject);
        return ui::DragOverReply::Reject;
    }

    if (!AllowsStructure()) {
        operation->SetVerdict(ui::DragOverReply::Reject, Text(DropInGameText));
        return ui::DragOverReply::Reject;
    }

    if (model_.IsLevelScript(index)) {
        operation->SetVerdict(ui::DragOverReply::Reject, Text(DropOnLevelScriptText));
        return ui::DragOverReply::Reject;
    }

    // 폴더가 섞이면 Actor에 붙일 수 없다(UE ValidateDrop).
    if (!operation->Folders().IsEmpty()) {
        operation->SetVerdict(ui::DragOverReply::Reject, Text(DropFolderOnActorText));
        return ui::DragOverReply::Reject;
    }

    const OutlinerItem& target = model_.Item(index);
    const ActorAttachCheck check =
        OutlinerActions::CheckAttach(*world, operation->Actors(), target.actor);
    if (check == ActorAttachCheck::Allowed) {
        operation->SetVerdict(ui::DragOverReply::Accept, Text::FromValue(target.label.View()));
        return ui::DragOverReply::Accept;
    }

    Optional<Text> reason = OutlinerAttachReason(check);
    if (reason && operation->Actors().Size() > 1) {
        // 여럿이면 대상 이름을 앞에 붙인다(UE "DropOntoText").
        reason = Text::Format(DropOntoText, {{"Target", Text::FromValue(target.label.View())},
                                             {"Reason", Move(*reason)}});
    }

    operation->SetVerdict(ui::DragOverReply::Reject, Move(reason));
    return ui::DragOverReply::Reject;
}

bool OutlinerView::DropOnRow(uint64 key, const ui::DragEvent& event) noexcept {
    auto* operation = ui::DragOperationCast<OutlinerDragOperation>(event.operation.Get());
    if (operation == nullptr) {
        return false;
    }

    // 놓을 때 다시 판정한다. 거부여도 받은 것으로 한다(빈 자리 떼기로 올라가지 않는다).
    WorldDocument* document = worldSource_.Document();
    const bool accepted = DragOverRow(key, event) == ui::DragOverReply::Accept;
    WatchHoverExpand(OutlinerNoItem);
    if (!accepted || document == nullptr) {
        return true;
    }

    const uint32 index = model_.FindByKey(key);
    if (key == OutlinerWorldItemKey || model_.IsFolder(index)) {
        MoveItems(key == OutlinerWorldItemKey ? Guid{} : model_.Item(index).folder,
                  operation->Actors(), operation->Folders());
        return true;
    }

    const CommandResult attached = OutlinerActions::Attach(
        Target(), document->Revision(), operation->Actors(), model_.Item(index).actor);
    WarnOutlinerCommand(attached, "attach the actors");
    if (attached.status != CommandStatus::Success) {
        return true;
    }

    // 새 부모를 펼치고 옮긴 첫 항목이 보이게 한다(UE SSceneOutliner Moved 처리 — 새 부모에 붙인
    // 뒤 SetItemExpansion(Parent, true)). 다시 만든 뒤에 한다(부모는 그때 자식이 생긴다).
    pendingExpand_ = key;
    const uint32 moved = model_.FindByActor(operation->Actors()[0]);
    if (moved != OutlinerNoItem) {
        pendingReveal_ = model_.Item(moved).key;
    }

    ScheduleRebuild(false);
    // 화면 트리에 붙지 않아 바로 다시 만들었으면 지금 펼친다.
    RunPendingExpand();
    return true;
}

void OutlinerView::ExpandPendingParent() noexcept {
    if (!pendingExpand_ || !tree_) {
        return;
    }

    const uint64 key = *pendingExpand_;
    pendingExpand_.Reset();
    // 접힌 폴더 안으로 옮겼으면(Move To) 그 조상부터 펼친다. 검색으로 걸러진 부모는 행이 없다 —
    // UE처럼 건너뛴다(펼침 집합에 넣지 않는다).
    const uint32 index = model_.FindByKey(key);
    if (index != OutlinerNoItem && model_.Item(index).included) {
        (void)ExpandAncestors(index);
    }

    if (tree_->FindIndex(key)) {
        WarnOutlinerFailure(tree_->SetExpanded(key, true), "expand the new parent");
    }
}

void OutlinerView::RunPendingExpand() noexcept {
    if (rebuildPending_ || !tree_) {
        return;
    }

    ExpandPendingParent();

    // 펼친 뒤에 옮긴 항목을 보인다(펼치기 전에는 그 행이 없다).
    if (pendingReveal_) {
        const uint64 key = *pendingReveal_;
        pendingReveal_.Reset();
        RevealKey(key);
    }
}

void OutlinerView::LeaveDropTarget(const ui::DragEvent& event) noexcept {
    WatchHoverExpand(OutlinerNoItem);
    if (auto* operation = ui::DragOperationCast<OutlinerDragOperation>(event.operation.Get())) {
        operation->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool OutlinerView::IsOverTree(const ui::DragEvent& event) const noexcept {
    return tree_ && stack_->GetVisibility() == ui::Visibility::Visible &&
           tree_->GetGeometry().Contains(event.pointer.position);
}

ui::DragOverReply OutlinerView::DragOverArea(const ui::DragEvent& event) noexcept {
    auto* operation = ui::DragOperationCast<OutlinerDragOperation>(event.operation.Get());
    if (operation == nullptr || !IsOverTree(event)) {
        // 검색 줄·열 머리·바닥 줄은 놓을 곳이 아니다.
        if (operation != nullptr) {
            operation->SetVerdict(ui::DragOverReply::Unhandled);
        }

        return ui::DragOverReply::Unhandled;
    }

    return MoveVerdict(*operation, Guid{});
}

uint32 OutlinerView::StayingItem(World& world,
                                 const OutlinerDragOperation& operation) const noexcept {
    uint32 first = OutlinerNoItem;
    for (const ObjectHandle actor : operation.Actors()) {
        const uint32 index = model_.FindByActor(actor);
        if (index == OutlinerNoItem || !model_.IsActor(model_.Item(index).parent) ||
            !AttachParentActor(world, actor).IsNull()) {
            return OutlinerNoItem;
        }

        first = first == OutlinerNoItem ? index : first;
    }

    return operation.Folders().IsEmpty() ? first : OutlinerNoItem;
}

ui::DragOverReply OutlinerView::MoveVerdict(OutlinerDragOperation& operation,
                                            const Guid& folder) noexcept {
    World* world = worldSource_.GetWorld();
    if (world == nullptr) {
        operation.SetVerdict(ui::DragOverReply::Reject);
        return ui::DragOverReply::Reject;
    }

    if (!AllowsStructure()) {
        operation.SetVerdict(ui::DragOverReply::Reject, Text(DropInGameText));
        return ui::DragOverReply::Reject;
    }

    const LevelFolder* target = model_.Folders().Find(folder);
    const auto folderName = [target]() noexcept {
        return target != nullptr ? Text::FromValue(target->label.View()) : Text();
    };
    if (const uint32 stays = StayingItem(*world, operation); stays != OutlinerNoItem) {
        const OutlinerItem& item = model_.Item(stays);
        operation.SetVerdict(
            ui::DragOverReply::Reject,
            Text::Format(DropStaysText,
                         {{"Name", Text::FromValue(item.label.View())},
                          {"Parent", Text::FromValue(model_.Item(item.parent).label.View())}}));
        return ui::DragOverReply::Reject;
    }

    const OutlinerFolderDropCheck check = OutlinerFolderActions::CheckDrop(
        allocator_, *world, model_.Folders(), folder, operation.Actors(), operation.Folders());
    if (check.Allowed()) {
        operation.SetVerdict(ui::DragOverReply::Accept,
                             target != nullptr
                                 ? Text::Format(DropIntoText, {{"Folder", folderName()}})
                                 : Text(DropRootText));
        return ui::DragOverReply::Accept;
    }

    const uint32 subject = check.isFolder ? model_.FindByFolder(operation.Folders()[check.subject])
                                          : model_.FindByActor(operation.Actors()[check.subject]);
    Optional<Text> reason;
    if (subject != OutlinerNoItem) {
        Text name = Text::FromValue(model_.Item(subject).label.View());
        switch (check.issue) {
        case ActorFolderMoveIssue::AlreadyThere:
            reason = target != nullptr ? Text::Format(DropAtFolderText, {{"Name", Move(name)},
                                                                         {"Folder", folderName()}})
                                       : Text::Format(DropAtRootText, {{"Name", Move(name)}});
            break;
        case ActorFolderMoveIssue::NameExists:
            reason = Text::Format(DropFolderExistsText, {{"Name", Move(name)}});
            break;
        case ActorFolderMoveIssue::IntoItself:
            reason = Text::Format(DropIntoItselfText, {{"Name", Move(name)}});
            break;
        case ActorFolderMoveIssue::PlacedPrefab:
            reason = Text(DropPlacedPrefabText);
            break;
        default:
            // 끄는 사이 지워진 것이다 — 글이 없다.
            break;
        }
    }

    operation.SetVerdict(ui::DragOverReply::Reject, Move(reason));
    return ui::DragOverReply::Reject;
}

ui::DragOverReply OutlinerView::OnDragOver(const ui::DragEvent& event) noexcept {
    const ui::DragOverReply verdict = DragOverArea(event);
    if (verdict == ui::DragOverReply::Unhandled) {
        areaHint_.Reset(*this);
        return verdict;
    }

    return areaHint_.Set(*this, verdict);
}

void OutlinerView::OnDragLeave(const ui::DragEvent& event) noexcept {
    areaHint_.Reset(*this);
    LeaveDropTarget(event);
}

bool OutlinerView::OnDrop(const ui::DragEvent& event) noexcept {
    areaHint_.Reset(*this);
    auto* operation = ui::DragOperationCast<OutlinerDragOperation>(event.operation.Get());
    if (operation == nullptr || !IsOverTree(event)) {
        return false;
    }

    if (DragOverArea(event) == ui::DragOverReply::Accept) {
        MoveItems(Guid{}, operation->Actors(), operation->Folders());
    }

    return true;
}

} // namespace rocks::editor
