#include "OutlinerView.h"

#include "OutlinerDragOperation.h"
#include "OutlinerViewWarnings.h"

#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Localization/Loc.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TreeView.h>

// Outliner 본체의 끌어 부모 바꾸기 부분이다(24.5절 세부 11 — UE FActorMode::ValidateDrop·
// OnDrop): 행 끌기 시작, 행 놓기(Attach)·트리 빈 자리와 World 줄 놓기(Detach — 41장 41.4절 6)
// 판정과 놓기.
namespace rocks::editor {

namespace {

// 끌기 장식·놓기 판정 글이다(UE FActorMode::ValidateDrop — 세부 11).
constexpr TextLiteral DragActorsText =
    Loc("Outliner.Drag.Actors", "{Count, plural, one {# actor} other {# actors}}");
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
    default:
        return {};
    }
}

} // namespace

ui::PointerReply OutlinerView::BeginActorDrag(uint64 key, const ui::PointerEvent&) noexcept {
    const uint32 pressed = model_.FindByKey(key);
    if (!tree_ || pressed == OutlinerNoItem || session_.Document() == nullptr) {
        return {};
    }

    // 고른 Actor들이다. 누른 행이 선택에 없으면 그것만 골라 끈다(UE STableRow::OnMouseButtonDown
    // 은 누르는 순간 고르지 않은 행을 고른다 — 놓은 뒤에도 그 항목이 선택돼 있다).
    if (!tree_->IsSelected(key)) {
        SelectOnlyRow(key);
    }

    Array<ObjectHandle> actors(allocator_);
    if (!SelectedActors(actors)) {
        return {};
    }

    if (actors.IsEmpty()) {
        return {};
    }

    const uint32 first = model_.FindByActor(actors[0]);
    const Text label =
        actors.Size() == 1 && first != OutlinerNoItem
            ? Text::FromValue(model_.Item(first).label.View())
            : Text::Format(DragActorsText, {{"Count", static_cast<int64>(actors.Size())}});
    auto operation = SharedPtr<OutlinerDragOperation>::TryMake(allocator_, allocator_, shaper_);
    auto ready = operation ? operation.Value()->Initialize(actors.View(), label.Clone())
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
    // World 줄은 뿌리다 — 빈 자리와 같은 떼기다(UE World 줄 drop = 뿌리 폴더, 41장 41.4절 6).
    if (key == OutlinerWorldItemKey) {
        return DetachVerdict(*operation);
    }

    World* world = session_.GetWorld();
    const uint32 index = model_.FindByKey(key);
    if (world == nullptr || index == OutlinerNoItem) {
        operation->SetVerdict(ui::DragOverReply::Reject);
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
    WorldDocument* document = session_.Document();
    if (DragOverRow(key, event) != ui::DragOverReply::Accept || document == nullptr) {
        return true;
    }

    if (key == OutlinerWorldItemKey) {
        WarnOutlinerCommand(
            OutlinerActions::Detach(Target(), document->Revision(), operation->Actors()),
            "detach the actors");
        return true;
    }

    const uint32 index = model_.FindByKey(key);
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

void OutlinerView::RunPendingExpand() noexcept {
    if (rebuildPending_ || !tree_) {
        return;
    }

    if (pendingExpand_) {
        const uint64 key = *pendingExpand_;
        pendingExpand_.Reset();
        // 검색으로 걸러진 부모는 행이 없다 — UE처럼 건너뛴다(펼침 집합에 넣지 않는다).
        if (tree_->FindIndex(key)) {
            WarnOutlinerFailure(tree_->SetExpanded(key, true), "expand the new parent");
        }
    }

    // 펼친 뒤에 옮긴 항목을 보인다(펼치기 전에는 그 행이 없다).
    if (pendingReveal_) {
        const uint64 key = *pendingReveal_;
        pendingReveal_.Reset();
        RevealKey(key);
    }
}

void OutlinerView::LeaveDropTarget(const ui::DragEvent& event) noexcept {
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

    return DetachVerdict(*operation);
}

ui::DragOverReply OutlinerView::DetachVerdict(OutlinerDragOperation& operation) noexcept {
    World* world = session_.GetWorld();
    const ActorAttachCheck check = world != nullptr
                                       ? OutlinerActions::CheckDetach(*world, operation.Actors())
                                       : ActorAttachCheck::NotActor;
    if (check == ActorAttachCheck::Allowed) {
        operation.SetVerdict(ui::DragOverReply::Accept, Text(DropRootText));
        return ui::DragOverReply::Accept;
    }

    Optional<Text> reason;
    const uint32 first = model_.FindByActor(operation.Actors()[0]);
    if (check == ActorAttachCheck::NotAttached && first != OutlinerNoItem) {
        // 붙지 않았는데 부모가 있으면 Actor가 정한 것이다(24.5절 세부 13).
        const OutlinerItem& item = model_.Item(first);
        const Text name = Text::FromValue(item.label.View());
        reason = item.parent == OutlinerNoItem
                     ? Text::Format(DropAtRootText, {{"Name", name}})
                     : Text::Format(
                           DropStaysText,
                           {{"Name", name},
                            {"Parent", Text::FromValue(model_.Item(item.parent).label.View())}});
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

    WorldDocument* document = session_.Document();
    if (DragOverArea(event) == ui::DragOverReply::Accept && document != nullptr) {
        WarnOutlinerCommand(
            OutlinerActions::Detach(Target(), document->Revision(), operation->Actors()),
            "detach the actors");
    }

    return true;
}

} // namespace rocks::editor
