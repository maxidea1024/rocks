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

    // 고른 Actor들이다 — 누른 행이 선택에 없으면 그것만이다(UE SSceneOutliner 끌기).
    Array<ObjectHandle> actors(allocator_);
    if (tree_->IsSelected(key)) {
        if (!SelectedActors(actors)) {
            return {};
        }
    } else if (!actors.TryPushBack(model_.Item(pressed).actor)) {
        Log::Warning(LogLevelEditor, "The Outliner could not start a drag (out of memory)");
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
    WarnOutlinerCommand(OutlinerActions::Attach(Target(), document->Revision(), operation->Actors(),
                                                model_.Item(index).actor),
                        "attach the actors");
    return true;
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
        reason = Text::Format(DropAtRootText,
                              {{"Name", Text::FromValue(model_.Item(first).label.View())}});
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
