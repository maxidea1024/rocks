#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditorAudioLog.h"
#include "SoundGraphMemberDragOperation.h"
#include "SoundGraphMembersView.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDropSpot.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <UiCore/DragEvent.h>

// Members 탭의 멤버를 그래프에 끌어 놓기다(Docs/Design/AudioSystem 3.60a.7절 — UE MetaSound의
// 입력·출력·변수 끌기). 수식키가 하는 일을 바꾼다.
namespace rocks::editor {

namespace {

using soundgraph::SoundDocumentRole;
using soundgraph::SoundGraphMember;
using soundgraph::SoundGraphMemberKind;
using soundgraph::SoundGraphMemberNode;

constexpr TextLiteral PlaceTitle = Loc("SoundGraphEditor.Members.Edit.Place", "Add Node");
constexpr TextLiteral AddNodeHint = Loc("SoundGraphEditor.Members.Drop.Add", "Add {Name}");
constexpr TextLiteral GetHint = Loc("SoundGraphEditor.Members.Drop.Get", "Get {Name}");
constexpr TextLiteral GetDelayedHint =
    Loc("SoundGraphEditor.Members.Drop.GetDelayed", "Get Delayed {Name}");
constexpr TextLiteral SetHint = Loc("SoundGraphEditor.Members.Drop.Set", "Set {Name}");
constexpr TextLiteral ShowHint = Loc("SoundGraphEditor.Members.Drop.Show", "Go to {Name}");
constexpr TextLiteral NoReadersHint =
    Loc("SoundGraphEditor.Members.Drop.NoReaders", "No node reads {Name}");
constexpr TextLiteral OtherGraphHint =
    Loc("SoundGraphEditor.Members.Drop.OtherGraph", "Members cannot be placed in another graph");
constexpr TextLiteral MissingHint =
    Loc("SoundGraphEditor.Members.Drop.Missing", "The member no longer exists");

enum class DropAction : uint8 {
    // 할 일이 없다(hint가 까닭이다).
    None,
    // role의 노드를 놓는다.
    Place,
    // role의 노드들로 옮겨 간다. Get은 Get Delayed를 함께 본다.
    Show
};

struct DropPlan {
    DropAction action = DropAction::None;
    SoundDocumentRole role = SoundDocumentRole::Input;
    TextLiteral hint = MissingHint;
};

bool Matches(SoundDocumentRole wanted, SoundDocumentRole role) noexcept {
    return role == wanted || (wanted == SoundDocumentRole::VariableGet &&
                              role == SoundDocumentRole::VariableGetDelayed);
}

bool HasRole(Span<const SoundGraphMemberNode> nodes, SoundDocumentRole wanted) noexcept {
    for (const SoundGraphMemberNode& node : nodes) {
        if (Matches(wanted, node.role)) {
            return true;
        }
    }

    return false;
}

DropPlan PlanDrop(SoundGraphMemberKind kind, Span<const SoundGraphMemberNode> nodes,
                  const ui::KeyChord& modifiers) noexcept {
    if (kind == SoundGraphMemberKind::Input) {
        return {DropAction::Place, SoundDocumentRole::Input, AddNodeHint};
    }

    if (kind == SoundGraphMemberKind::Output) {
        return {DropAction::Show, SoundDocumentRole::ValueOutput, ShowHint};
    }

    // 함께 누르면 Shift, Ctrl, Alt 순으로 본다(UE와 같다).
    if (modifiers.shift) {
        // 변수를 쓰는 노드는 하나만 둔다.
        return HasRole(nodes, SoundDocumentRole::VariableSet)
                   ? DropPlan{DropAction::Show, SoundDocumentRole::VariableSet, ShowHint}
                   : DropPlan{DropAction::Place, SoundDocumentRole::VariableSet, SetHint};
    }

    if (modifiers.control) {
        return HasRole(nodes, SoundDocumentRole::VariableGet)
                   ? DropPlan{DropAction::Show, SoundDocumentRole::VariableGet, ShowHint}
                   : DropPlan{DropAction::None, SoundDocumentRole::VariableGet, NoReadersHint};
    }

    return modifiers.alt
               ? DropPlan{DropAction::Place, SoundDocumentRole::VariableGetDelayed, GetDelayedHint}
               : DropPlan{DropAction::Place, SoundDocumentRole::VariableGet, GetHint};
}

} // namespace

ui::PointerReply SoundGraphMembersView::BeginMemberDrag(uint64 key) noexcept {
    const SoundGraphMember* member = model_.Find(key);
    if (!CanEdit() || member == nullptr) {
        return {};
    }

    auto drag = SharedPtr<SoundGraphMemberDragOperation>::TryMake(allocator_, shaper_, args_.asset,
                                                                  model_.NodesOf(key)[0].node);
    if (!drag) {
        Log::Warning(LogEditorAudio, "The sound graph member could not be dragged ({Error})",
                     ErrorCodeName(drag.Error()));
        return {};
    }

    drag.Value()->SetLabel(DisplayName(member->name.View()));
    return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
}

ui::DragOverReply SoundGraphMembersView::JudgeDrop(const GraphDropSpot&,
                                                   const ui::DragEvent& event) noexcept {
    auto* drag = ui::DragOperationCast<SoundGraphMemberDragOperation>(event.operation.Get());
    if (!started_ || drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    if (!(drag->Asset() == args_.asset)) {
        drag->SetVerdict(ui::DragOverReply::Reject, Text(OtherGraphHint));
        return ui::DragOverReply::Reject;
    }

    // 놓을 때와 같은 목록으로 판정한다.
    RebuildIfPending();

    const uint64 key = model_.KeyOfNode(drag->Node());
    const SoundGraphMember* member = model_.Find(key);
    if (member == nullptr) {
        drag->SetVerdict(ui::DragOverReply::Reject, Text(MissingHint));
        return ui::DragOverReply::Reject;
    }

    const DropPlan plan = PlanDrop(member->kind, model_.NodesOf(key), event.modifiers);
    const ui::DragOverReply verdict =
        plan.action == DropAction::None ? ui::DragOverReply::Reject : ui::DragOverReply::Accept;
    drag->SetVerdict(verdict,
                     Text::Format(plan.hint, {{"Name", DisplayName(member->name.View())}}));
    return verdict;
}

void SoundGraphMembersView::LeaveDrop(const ui::DragEvent& event) noexcept {
    if (auto* drag = ui::DragOperationCast<SoundGraphMemberDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool SoundGraphMembersView::DropMember(const GraphDropSpot& spot,
                                       const ui::DragEvent& event) noexcept {
    auto* drag = ui::DragOperationCast<SoundGraphMemberDragOperation>(event.operation.Get());
    if (!started_ || drag == nullptr || !(drag->Asset() == args_.asset)) {
        return false;
    }

    // 끄는 사이 문서가 바뀌었을 수 있다.
    RebuildIfPending();

    const uint64 key = model_.KeyOfNode(drag->Node());
    const SoundGraphMember* member = model_.Find(key);
    if (member == nullptr) {
        return false;
    }

    const Span<const SoundGraphMemberNode> nodes = model_.NodesOf(key);
    const DropPlan plan = PlanDrop(member->kind, nodes, event.modifiers);
    if (plan.action == DropAction::Place) {
        return PlaceMember(nodes[0], plan.role, spot);
    }

    if (plan.action == DropAction::None) {
        return false;
    }

    Array<SoundGraphMemberNode> shown(allocator_);
    for (const SoundGraphMemberNode& node : nodes) {
        if (Matches(plan.role, node.role) && !shown.TryPushBack(node)) {
            Log::Warning(LogEditorAudio, "The nodes of a sound graph member could not be listed");
            return false;
        }
    }

    ShowNodes(shown.View());
    return true;
}

bool SoundGraphMembersView::PlaceMember(const SoundGraphMemberNode& member, SoundDocumentRole role,
                                        const GraphDropSpot& spot) noexcept {
    const SoundGraphMemberNode source = member;
    Guid node{};
    const bool placed = Edit(
        "place a member", Text(PlaceTitle),
        SoundGraphEditBuilder::CreateLambda([&source, role, &spot,
                                             &node](const SoundGraphEditing& edit) noexcept {
            soundgraph::SoundGraphMemberSpot at{
                .graph = spot.graph, .position = spot.point, .layout = &edit.layout, .pin = {}};
            if (spot.pin) {
                at.pin = nodegraph::GraphMenuPin{nodegraph::PinRef{spot.pin->node, spot.pin->pin},
                                                 spot.pin->direction};
            }

            auto made = soundgraph::PlaceSoundGraphMember(edit.context, source, role, at, edit.ids,
                                                          edit.commands);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            node = made.Value();
            return Result<void>::Success();
        }));
    if (placed) {
        const Guid selected[] = {node};
        args_.canvas->SetSelection(selected);
    }

    return placed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
