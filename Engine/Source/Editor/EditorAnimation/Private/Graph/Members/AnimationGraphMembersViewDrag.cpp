#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorAnimationLog.h"
#include "AnimationGraphMemberDragOperation.h"
#include "AnimationGraphMembersView.h"

#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphSchema.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDropSpot.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphActions.h>
#include <UiCore/DragEvent.h>

// Members 탭의 끌어 놓기다: 파라미터의 순서 바꾸기와 그래프에 노드 놓기.
namespace rocks::editor {

namespace animation_graph_members_drag {

constexpr TextLiteral MoveTitle =
    Loc("AnimationGraphEditor.Members.Edit.Move", "Reorder Parameter");
constexpr TextLiteral PlaceTitle =
    Loc("AnimationGraphEditor.Members.Edit.Place", "Add Parameter Node");
constexpr TextLiteral GetHint = Loc("AnimationGraphEditor.Members.Drop.Get", "Get {Name}");
constexpr TextLiteral NotHereHint =
    Loc("AnimationGraphEditor.Members.Drop.NotHere", "This graph cannot have parameter nodes");
constexpr TextLiteral OtherGraphHint =
    Loc("AnimationGraphEditor.Members.Drop.OtherGraph",
        "Parameters cannot be placed in another animation graph");
constexpr TextLiteral MissingHint =
    Loc("AnimationGraphEditor.Members.Drop.Missing", "The parameter no longer exists");

} // namespace animation_graph_members_drag

ui::PointerReply AnimationGraphMembersView::BeginMemberDrag(uint64 key) noexcept {
    const AnimationGraphMember* const member = model_.Find(key);
    if (!CanEdit() || member == nullptr || member->kind != AnimationGraphMemberKind::Parameter) {
        return {};
    }

    auto drag = SharedPtr<AnimationGraphMemberDragOperation>::TryMake(allocator_, shaper_,
                                                                      args_.asset, key);
    if (!drag) {
        Log::Warning(LogEditorAnimation,
                     "The animation graph parameter could not be dragged ({Error})",
                     ErrorCodeName(drag.Error()));
        return {};
    }

    drag.Value()->SetLabel(DisplayName(member->name.View()));
    return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
}

const AnimationGraphMember* AnimationGraphMembersView::DraggedParameter(
    const AnimationGraphMemberDragOperation& drag) const noexcept {
    const AnimationGraphMember* const member =
        drag.Asset() == args_.asset ? model_.Find(drag.Key()) : nullptr;
    return member != nullptr && member->kind == AnimationGraphMemberKind::Parameter ? member
                                                                                    : nullptr;
}

void AnimationGraphMembersView::LeaveDrop(const ui::DragEvent& event) noexcept {
    if (auto* drag =
            ui::DragOperationCast<AnimationGraphMemberDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

// ---- 순서 ----

Optional<usize> AnimationGraphMembersView::MoveTarget(const AnimationGraphMemberDragOperation& drag,
                                                      uint64 target, bool below) const noexcept {
    const AnimationGraphMember* const moved = DraggedParameter(drag);
    const AnimationGraphMember* const beside = model_.Find(target);
    if (!CanEdit() || moved == nullptr || beside == nullptr ||
        beside->kind != AnimationGraphMemberKind::Parameter) {
        return {};
    }

    // 끼울 자리다. 자기를 빼면 뒤의 자리는 하나씩 당겨진다.
    const usize slot = usize{beside->index} + (below ? 1 : 0);
    const usize to = slot > moved->index ? slot - 1 : slot;
    return to != moved->index ? Optional<usize>(to) : Optional<usize>();
}

ui::DragOverReply AnimationGraphMembersView::JudgeMove(const ui::DragEvent& event, uint64 target,
                                                       bool below) noexcept {
    auto* drag = ui::DragOperationCast<AnimationGraphMemberDragOperation>(event.operation.Get());
    if (!started_ || drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    // 놓을 때와 같은 목록으로 판정한다.
    SyncRows();
    const ui::DragOverReply verdict =
        MoveTarget(*drag, target, below) ? ui::DragOverReply::Accept : ui::DragOverReply::Unhandled;
    drag->SetVerdict(verdict);
    return verdict;
}

bool AnimationGraphMembersView::DropMove(const ui::DragEvent& event, uint64 target,
                                         bool below) noexcept {
    const auto* drag =
        ui::DragOperationCast<AnimationGraphMemberDragOperation>(event.operation.Get());
    if (!started_ || drag == nullptr) {
        return false;
    }

    SyncRows();
    const Optional<usize> to = MoveTarget(*drag, target, below);
    if (!to) {
        return false;
    }

    const usize from = DraggedParameter(*drag)->index;
    const bool moved =
        Edit(animation_graph_members_drag::MoveTitle,
             EditBuilder::CreateLambda([from, &to](const AnimationGraphMembersRead&,
                                                   AnimationGraphMemberChange& change) noexcept {
                 change.parameter.kind = AnimationParameterChange::Kind::Move;
                 change.parameter.index = from;
                 change.parameter.to = *to;
                 return Result<void>::Success();
             }));
    if (moved) {
        SelectMember(drag->Key());
    }

    return moved;
}

// ---- 그래프에 놓기 ----

bool AnimationGraphMembersView::CanPlace(const AnimationGraphMember& parameter,
                                         Guid graph) noexcept {
    bool canPlace = false;
    const auto read = ReadAnimationGraphMembers(
        Target(), allocator_, [&](const AnimationGraphMembersRead& members) noexcept {
            const AnimationGraphMemberContext& context = members.context;
            AnimationGraphNewNode node(allocator_);
            if (auto made =
                    MakeAnimationParameterNode(context, context.parameters[parameter.index], node);
                !made) {
                return made;
            }

            const nodegraph::Graph* const shown = members.view.FindGraph(graph);
            const nodegraph::Graph* const owner =
                shown != nullptr ? nodegraph::FindContextGraph(context.document, *shown) : nullptr;
            const nodegraph::RegisteredNodeType* const type =
                args_.nodes->Registry().FindNodeType(context.document.domain, node.type);
            canPlace = owner != nullptr && type != nullptr &&
                       context.catalog.Schema().CanPlaceNode(*owner, type->descriptor);
            return Result<void>::Success();
        });
    if (!read) {
        Log::Warning(LogEditorAnimation,
                     "The place for a parameter of the animation graph {Asset} could not be "
                     "checked ({Error})",
                     args_.asset, ErrorCodeName(read.Error()));
    }

    return canPlace;
}

ui::DragOverReply AnimationGraphMembersView::JudgeDrop(const GraphDropSpot& spot,
                                                       const ui::DragEvent& event) noexcept {
    using namespace animation_graph_members_drag;
    auto* drag = ui::DragOperationCast<AnimationGraphMemberDragOperation>(event.operation.Get());
    if (!started_ || drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    // 파라미터는 노드의 위에 놓을 수 없다. 처리기는 에셋을 위해 노드의 자리도 받는다.
    if (spot.node) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
        return ui::DragOverReply::Unhandled;
    }

    SyncRows();
    const AnimationGraphMember* const parameter = DraggedParameter(*drag);
    if (parameter == nullptr || !CanPlace(*parameter, spot.graph)) {
        const bool isOther = drag->Asset() != args_.asset;
        drag->SetVerdict(ui::DragOverReply::Reject, Text(isOther                ? OtherGraphHint
                                                         : parameter == nullptr ? MissingHint
                                                                                : NotHereHint));
        return ui::DragOverReply::Reject;
    }

    drag->SetVerdict(ui::DragOverReply::Accept,
                     Text::Format(GetHint, {{"Name", DisplayName(parameter->name.View())}}));
    return ui::DragOverReply::Accept;
}

bool AnimationGraphMembersView::DropMember(GraphCanvas& canvas, const GraphDropSpot& spot,
                                           const ui::DragEvent& event) noexcept {
    const auto* drag =
        ui::DragOperationCast<AnimationGraphMemberDragOperation>(event.operation.Get());
    if (!started_ || drag == nullptr || spot.node) {
        return false;
    }

    // 끄는 사이 문서가 바뀌었을 수 있다.
    SyncRows();
    const AnimationGraphMember* const parameter = DraggedParameter(*drag);
    nodegraph::GraphIdSource* const ids = args_.model->Ids();
    if (parameter == nullptr || ids == nullptr || !CanPlace(*parameter, spot.graph)) {
        return false;
    }

    Guid placed{};
    const bool added =
        Edit(animation_graph_members_drag::PlaceTitle,
             EditBuilder::CreateLambda([this, &spot, parameter, ids,
                                        &placed](const AnimationGraphMembersRead& members,
                                                 AnimationGraphMemberChange& change) noexcept {
                 AnimationGraphNewNode node(allocator_);
                 if (auto made = MakeAnimationParameterNode(
                         members.context, members.context.parameters[parameter->index], node);
                     !made) {
                     return made;
                 }

                 nodegraph::GraphMenuQuery query{.view = &members.view,
                                                 .layout = &members.layout,
                                                 .graph = spot.graph,
                                                 .position = spot.point,
                                                 .fromPins = {}};
                 nodegraph::GraphMenuPin pin;
                 if (spot.pin) {
                     // 이을 수 없으면 노드만 놓는다.
                     pin = {nodegraph::PinRef{spot.pin->node, spot.pin->pin}, spot.pin->direction};
                     query.fromPins = Span<const nodegraph::GraphMenuPin>(&pin, 1);
                 }

                 auto built = nodegraph::BuildPlaceNodeCommands(
                     query, node.type, node.properties.View(), *ids, allocator_, change.commands);
                 if (!built) {
                     return Result<void>::Failure(built.Error());
                 }

                 placed = built.Value();
                 return Result<void>::Success();
             }));
    if (added) {
        // 놓은 노드를 고른다. 캔버스의 알림이 멤버 선택을 푼다.
        canvas.SetSelection(Span<const Guid>(&placed, 1));
    }

    return added;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
