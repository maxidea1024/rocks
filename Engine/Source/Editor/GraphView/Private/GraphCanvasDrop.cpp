#include <GraphView/GraphCanvas.h>

#include <Core/Move.h>
#include <UiCore/DragEvent.h>

// 캔버스에 끌어 놓기다(Docs/Design/NodeGraph 11.4.3절 — UE SGraphPanel::OnDragOver·OnDrop).
// 포인터 아래의 핀을 강조하고 판정과 놓기는 호스트 처리기가 한다.
namespace rocks::editor {

void GraphCanvas::SetDropHandler(GraphDropHandler&& handler) noexcept {
    dropHandler_ = Move(handler);
}

Optional<GraphDropSpot> GraphCanvas::DropSpotAt(const ui::DragEvent& event) const noexcept {
    const Optional<Vec2> local = Local(event.pointer.position);
    if (!local || model_.Get() == nullptr || model_->IsReadOnly()) {
        return {};
    }

    const GraphHit hit = HitTestGraph(*local);
    if (hit.kind == GraphHitKind::Node || hit.kind == GraphHitKind::AdvancedArrow) {
        return {};
    }

    GraphDropSpot spot{.graph = graph_, .point = view_.PanelToGraph(*local), .pin = {}};
    if (hit.kind == GraphHitKind::Pin) {
        spot.pin = GraphPinRef{hit.node, hit.pin, hit.direction};
    }

    return spot;
}

ui::DragOverReply GraphCanvas::OnDragOver(const ui::DragEvent& event) noexcept {
    if (!dropHandler_.over.IsBound()) {
        return Element::OnDragOver(event);
    }

    const Optional<GraphDropSpot> spot = DropSpotAt(event);
    SetHover(spot ? spot->pin : Optional<GraphPinRef>(), {});
    if (!spot) {
        dropHandler_.leave.ExecuteIfBound(event);
        return ui::DragOverReply::Unhandled;
    }

    return dropHandler_.over.Execute(*spot, event);
}

void GraphCanvas::OnDragLeave(const ui::DragEvent& event) noexcept {
    SetHover({}, {});
    dropHandler_.leave.ExecuteIfBound(event);
}

bool GraphCanvas::OnDrop(const ui::DragEvent& event) noexcept {
    if (!dropHandler_.drop.IsBound()) {
        return Element::OnDrop(event);
    }

    const Optional<GraphDropSpot> spot = DropSpotAt(event);
    SetHover({}, {});
    return spot && dropHandler_.drop.Execute(*spot, event);
}

} // namespace rocks::editor
