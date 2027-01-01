#include "ComponentTreeView.h"

#include "../InspectorLog.h"
#include "ComponentTreeDragOperation.h"
#include "ComponentTreeHost.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/WorldEditing/ComponentAttachCheck.h>
#include <Localization/Loc.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/TextShaper.h>

// 컴포넌트를 끌어 부모를 바꾸는 부분이다(Docs/Design/RocksStrata 47.6.1절 10 — UE
// SSubobject_RowWidget::OnDragDetected·OnDragEnter·OnDrop).
namespace rocks::editor {

namespace {

// 여럿을 끌 때의 이름이다.
constexpr TextLiteral ComponentDragManyText =
    Loc("Inspector.ComponentTree.Drag.Many", "the selected components");

// 놓기 판정 글이다. 판정 하나에 글 하나다.
constexpr TextLiteral ComponentDropAttachText =
    Loc("Inspector.ComponentTree.Drop.Attach", "Drop here to attach {Name} to {Target}.");
constexpr TextLiteral ComponentDropDetachText =
    Loc("Inspector.ComponentTree.Drop.Detach", "Drop here to detach {Name} from {Target}.");
constexpr TextLiteral ComponentDropNotSceneText =
    Loc("Inspector.ComponentTree.Drop.NotScene",
        "The selected component is not a scene component and cannot be attached to other "
        "components.");
constexpr TextLiteral ComponentDropClassText =
    Loc("Inspector.ComponentTree.Drop.ClassComponent",
        "The selected component is part of the actor class and cannot be moved.");
constexpr TextLiteral ComponentDropSomeText =
    Loc("Inspector.ComponentTree.Drop.Some",
        "One or more of the selected components cannot be attached.");
constexpr TextLiteral ComponentDropSelfText =
    Loc("Inspector.ComponentTree.Drop.Self", "Cannot attach {Name} to itself.");
constexpr TextLiteral ComponentDropChildText =
    Loc("Inspector.ComponentTree.Drop.Child", "Cannot attach {Name} to one of its children.");
constexpr TextLiteral ComponentDropTargetText =
    Loc("Inspector.ComponentTree.Drop.TargetNotScene",
        "Cannot attach to this component as it is not a scene component.");
constexpr TextLiteral ComponentDropAttachedText =
    Loc("Inspector.ComponentTree.Drop.Attached", "{Name} is already attached to {Target}.");
constexpr TextLiteral ComponentDropEditorOnlyText =
    Loc("Inspector.ComponentTree.Drop.EditorOnly",
        "Cannot attach game components to editor-only ones.");
constexpr TextLiteral ComponentDropStaticText =
    Loc("Inspector.ComponentTree.Drop.Static", "Cannot attach Static components to movable ones.");
constexpr TextLiteral ComponentDropStationaryText =
    Loc("Inspector.ComponentTree.Drop.Stationary",
        "Cannot attach Stationary components to movable ones.");

constexpr TextLiteral ComponentDropPlacedPrefabText =
    Loc("Inspector.ComponentTree.Drop.PlacedPrefab",
        "This actor belongs to a prefab instance. It cannot be edited in the level yet.");

// 판정 글과 그 글이 쓰는 이름이다. 글이 쓰지 않는 이름을 Text::Format에 주면 오류다.
struct ComponentDropText {
    TextLiteral text;
    bool usesName = false;
    bool usesTarget = false;
};

// 판정의 글이다(글이 없는 판정 — 사라진 것 — 은 빈 Optional).
Optional<ComponentDropText> ComponentDropTextOf(ComponentAttachAction action) noexcept {
    switch (action) {
    case ComponentAttachAction::Attach:
        return ComponentDropText{ComponentDropAttachText, true, true};
    case ComponentAttachAction::Detach:
        return ComponentDropText{ComponentDropDetachText, true, true};
    case ComponentAttachAction::NotSceneComponent:
        return ComponentDropText{ComponentDropNotSceneText};
    case ComponentAttachAction::ClassComponent:
        return ComponentDropText{ComponentDropClassText};
    case ComponentAttachAction::SomeNotMovable:
        return ComponentDropText{ComponentDropSomeText};
    case ComponentAttachAction::Self:
        return ComponentDropText{ComponentDropSelfText, true};
    case ComponentAttachAction::Descendant:
        return ComponentDropText{ComponentDropChildText, true};
    case ComponentAttachAction::TargetNotSceneComponent:
        return ComponentDropText{ComponentDropTargetText};
    case ComponentAttachAction::AlreadyAttached:
        return ComponentDropText{ComponentDropAttachedText, true, true};
    case ComponentAttachAction::EditorOnlyTarget:
        return ComponentDropText{ComponentDropEditorOnlyText};
    case ComponentAttachAction::StaticOnMovable:
        return ComponentDropText{ComponentDropStaticText};
    case ComponentAttachAction::StationaryOnMovable:
        return ComponentDropText{ComponentDropStationaryText};
    case ComponentAttachAction::PlacedPrefab:
        return ComponentDropText{ComponentDropPlacedPrefabText};
    case ComponentAttachAction::Invalid:
        break;
    }

    return {};
}

// 글에 이름을 넣는다(쓰는 것만 준다).
Text FormatComponentDropText(const ComponentDropText& drop, Text&& name, Text&& target) noexcept {
    if (drop.usesTarget) {
        return Text::Format(drop.text, {{"Name", Move(name)}, {"Target", Move(target)}});
    }

    return drop.usesName ? Text::Format(drop.text, {{"Name", Move(name)}}) : Text(drop.text);
}

} // namespace

ui::PointerReply ComponentTreeView::BeginDrag(uint64 key) noexcept {
    const uint32 pressed = model_.FindByKey(key);
    // Actor 행은 끌 수 없다.
    if (pressed == ComponentTreeNoItem || pressed == ComponentTreeActorItem || !host_->CanEdit()) {
        return {};
    }

    if (!tree_->IsSelected(key)) {
        PickOnly(key);
    }

    if (picked_.IsEmpty()) {
        return {};
    }

    const Text label = picked_.Size() == 1
                           ? model_.Item(model_.FindByObject(picked_[0])).name.Clone()
                           : Text(ComponentDragManyText);
    auto operation =
        SharedPtr<ComponentTreeDragOperation>::TryMake(allocator_, allocator_, shaper_);
    auto ready = operation ? operation.Value()->Initialize(picked_.View(), label.Clone())
                           : Result<void>::Failure(operation.Error());
    if (!ready) {
        Log::Warning(LogInspector, "A component drag could not start ({Error})",
                     ErrorCodeName(ready.Error()));
        return {};
    }

    return ui::PointerReply{.handled = true, .beginDrag = operation.Value()};
}

ui::DragOverReply ComponentTreeView::DragOverRow(uint64 key, const ui::DragEvent& event) noexcept {
    auto* operation = ui::DragOperationCast<ComponentTreeDragOperation>(event.operation.Get());
    if (operation == nullptr || host_ == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    const uint32 index = model_.FindByKey(key);
    const ComponentEditTarget target = host_->EditTarget();
    if (index == ComponentTreeNoItem || !target.IsValid() || !host_->CanEdit()) {
        operation->SetVerdict(ui::DragOverReply::Reject);
        return ui::DragOverReply::Reject;
    }

    const ComponentAttachVerdict verdict =
        CheckAttachComponents(*target.world, operation->Components(), model_.Item(index).object);
    const ui::DragOverReply reply =
        verdict.IsAllowed() ? ui::DragOverReply::Accept : ui::DragOverReply::Reject;
    Optional<Text> reason;
    if (const Optional<ComponentDropText> text = ComponentDropTextOf(verdict.action)) {
        const uint32 moved = model_.FindByObject(verdict.component);
        const uint32 onto = model_.FindByObject(verdict.target);
        // 받는 글은 여럿이면 묶어 부른다. 거부는 그 이유가 된 컴포넌트를 부른다.
        const bool many = verdict.IsAllowed() && operation->Components().Size() > 1;
        reason = FormatComponentDropText(
            *text,
            many || moved == ComponentTreeNoItem ? Text(ComponentDragManyText)
                                                 : model_.Item(moved).name.Clone(),
            model_.Item(onto == ComponentTreeNoItem ? index : onto).name.Clone());
    }

    operation->SetVerdict(reply, Move(reason));
    return reply;
}

bool ComponentTreeView::DropOnRow(uint64 key, const ui::DragEvent& event) noexcept {
    auto* operation = ui::DragOperationCast<ComponentTreeDragOperation>(event.operation.Get());
    if (operation == nullptr) {
        return false;
    }

    // 놓는 순간 다시 판정한다. 거부여도 여기서 끝난다.
    if (DragOverRow(key, event) != ui::DragOverReply::Accept) {
        return true;
    }

    const ComponentEditTarget target = host_->EditTarget();
    const CommandResult dropped =
        ComponentActions::Drop(target, target.document->Revision(), operation->Components(),
                               model_.Item(model_.FindByKey(key)).object);
    if (!dropped.IsSuccess()) {
        Log::Warning(LogInspector,
                     "The components could not be attached ({Status}, {Issue}, {Error})",
                     CommandStatusName(dropped.status), CommandIssueName(dropped.issue),
                     ErrorCodeName(dropped.error));
        return true;
    }

    // 문서 알림이 이미 트리를 다시 지었다 — 접혀 있던 새 부모를 펴서 옮긴 것이 보이게 한다.
    RevealPicked();
    ShowPicked();
    return true;
}

void ComponentTreeView::LeaveRow(const ui::DragEvent& event) noexcept {
    if (auto* operation =
            ui::DragOperationCast<ComponentTreeDragOperation>(event.operation.Get())) {
        operation->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

} // namespace rocks::editor
