#include <Core/Math/MathUtility.h>
#include <GraphView/GraphCanvas.h>
#include <UiCore/InputMetrics.h>
#include <UiFramework/Application/Application.h>

// 캔버스의 오른쪽 버튼이다(Docs/Design/NodeGraph 11.4절 NG5a, 11.4.15절 GD-V130 — UE SNodePanel):
// 끌면 pan, 왼쪽·가운데 버튼이나 Alt를 함께 누르고 끌면 확대, 움직이지 않고 떼면 문맥 메뉴다.

namespace rocks::editor {

namespace {

// 확대로 끄는 이동 1 px의 배율 단계다(UE NodePanelDefs::MouseZoomScaling).
constexpr float GraphDragZoomStepsPerPixel = 0.04f;

} // namespace

ui::PointerReply GraphCanvas::BeginPan(const ui::PointerEvent& event, Vec2 local) noexcept {
    // UE: 오른쪽 버튼은 바로 capture·고정밀 이동(커서 잠금)이고 움직이면 pan이다.
    panning_ = true;
    panGraphPoint_ = view_.PanelToGraph(local);
    panTravel_ = 0.0f;
    panZoomTravel_ = 0.0f;
    panLastWindow_ = event.position;
    return {.handled = true, .capture = true, .lockCursor = true};
}

bool GraphCanvas::PanZooms(const ui::PointerEvent& event) const noexcept {
    if (AltDown(event.userId)) {
        return true;
    }

    const ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr) {
        return false;
    }

    const auto down = [&](input::MouseButton button) noexcept {
        return app->IsPointerButtonDown(event.source, event.userId, event.pointerId, button);
    };
    return down(input::MouseButton::Left) || down(input::MouseButton::Middle);
}

ui::PointerReply GraphCanvas::MovePan(const ui::PointerEvent& event) noexcept {
    const Vec2 windowDelta = event.hasDelta ? event.delta : event.position - panLastWindow_;
    panLastWindow_ = event.position;
    panTravel_ += math::Sqrt(windowDelta.x * windowDelta.x + windowDelta.y * windowDelta.y);
    int32 steps = 0;
    Optional<Vec2> pan;
    if (PanZooms(event)) {
        // 오른쪽·아래가 확대다. 단계가 되지 않은 나머지는 다음 이동에 더한다.
        panZoomTravel_ += windowDelta.x + windowDelta.y;
        steps = math::RoundToInt32(panZoomTravel_ * GraphDragZoomStepsPerPixel);
        panZoomTravel_ -= static_cast<float>(steps) / GraphDragZoomStepsPerPixel;
    } else {
        panZoomTravel_ = 0.0f;
        // 창 이동량을 로컬 이동량으로 바꾼다(부모 배율·회전).
        const Optional<Vec2> from = Local(event.position);
        const Optional<Vec2> to = Local(event.position + windowDelta);
        if (from && to && !(windowDelta.x == 0.0f && windowDelta.y == 0.0f)) {
            pan = *to - *from;
        }
    }

    if (steps != 0 || pan) {
        fitPending_ = false;
        jumpPending_.Reset();
        fitSelectionPending_ = false;
        if (pan) {
            view_.Pan(*pan);
        } else {
            // 누른 점이 그 자리에 남는다.
            (void)view_.ZoomAbout(view_.GraphToPanel(panGraphPoint_), steps,
                                  ControlDown(event.userId));
        }

        ViewChanged();
    }

    // pan 중이면 붙이는 자리는 패널 가운데다(UE — 커서가 패널 밖일 수 있다).
    pastePoint_ = view_.PanelToGraph(GetGeometry().size * 0.5f);
    return {.handled = true};
}

ui::PointerReply GraphCanvas::EndPan(const ui::PointerEvent& event) noexcept {
    panning_ = false;
    ui::PointerReply reply{.handled = true, .releaseCapture = true};
    if (panTravel_ <= ui::PointerDragThreshold) {
        OpenMenuUnderPress(event.userId);
        return reply;
    }

    // 누른 그래프 점의 지금 자리(패널 안으로 자름)에 커서를 둔다(UE SoftwareCursorPosition).
    const Vec2 size = GetGeometry().size;
    const Vec2 panel = view_.GraphToPanel(panGraphPoint_);
    const Vec2 clamped{math::Clamp(panel.x, 0.0f, size.x), math::Clamp(panel.y, 0.0f, size.y)};
    reply.releaseCursorAt = GetGeometry().render.Apply(clamped);
    return reply;
}

void GraphCanvas::OpenMenuUnderPress(uint32 user) noexcept {
    // 움직이지 않은 오른쪽 클릭은 문맥 메뉴다(UE SGraphPanel dead zone). 노드·핀이면 그 노드가
    // 선택에 없을 때 그 노드 하나로 바꾼다. 처리기가 있으면 그것, 없으면 핀 메뉴·노드 메뉴·노드
    // 생성 메뉴다(11.4.7절 GD-V58–GD-V60).
    // 테두리도 노드 메뉴다(11.4.23절 GD-V168).
    const Vec2 pressed = view_.GraphToPanel(panGraphPoint_);
    GraphHit hit = BorderAsNode(HitTestItems(pressed));
    // 표시도 그 노드다(11.4.25절 GD-V184).
    if (const Optional<Guid> mark = NodeMarkAt(pressed)) {
        hit = GraphHit{};
        hit.kind = GraphHitKind::Node;
        hit.node = *mark;
    }

    // 화살표는 노드 메뉴다(11.4.11절 ME0c).
    if (ButtonOfHit(hit.kind)) {
        hit.kind = GraphHitKind::Node;
    }

    const GraphPinRef pin{hit.node, hit.pin, hit.direction};
    if (hit.kind == GraphHitKind::Node || hit.kind == GraphHitKind::Pin) {
        SelectForContextMenu(hit.node);
    } else if (hit.kind == GraphHitKind::Comment) {
        SelectCommentForContextMenu(hit.comment);
    }

    if (onContextMenu_.IsBound()) {
        const GraphContextMenuKind kind =
            hit.kind == GraphHitKind::Pin       ? GraphContextMenuKind::Pin
            : hit.kind == GraphHitKind::Node    ? GraphContextMenuKind::Node
            : hit.kind == GraphHitKind::Wire    ? GraphContextMenuKind::Wire
            : hit.kind == GraphHitKind::Comment ? GraphContextMenuKind::Comment
                                                : GraphContextMenuKind::Empty;
        const nodegraph::GraphEdge wire =
            hit.kind == GraphHitKind::Wire ? hit.edge : nodegraph::GraphEdge{};
        // 노드·핀이 아니면 노드·핀은 빈 값이다(GraphContextMenuContext 주석).
        const bool onNode = hit.kind == GraphHitKind::Node || hit.kind == GraphHitKind::Pin;
        const Guid node = onNode ? hit.node : Guid{};
        const GraphPinRef target =
            hit.kind == GraphHitKind::Pin ? pin : GraphPinRef{node, Name(), {}};
        GraphContextMenuContext context =
            MakeContextMenuContext(kind, node, target, wire, panGraphPoint_, user);
        context.comment = hit.comment;
        onContextMenu_.Execute(context);
        return;
    }

    if (hit.kind == GraphHitKind::Pin) {
        (void)OpenPinContextMenu(pin, panGraphPoint_, user);
    } else if (hit.kind == GraphHitKind::Node) {
        (void)OpenNodeContextMenu(hit.node, panGraphPoint_, user);
    } else if (hit.kind == GraphHitKind::Comment) {
        (void)OpenCommentContextMenu(hit.comment, panGraphPoint_, user);
    } else if (hit.kind == GraphHitKind::Wire) {
        // 고른 노드가 두 끝 핀 사이에 들어간다(11.4.15절 GD-V131).
        const GraphPinRef ends[] = {
            {hit.edge.fromNode, hit.edge.fromPin, nodegraph::PinDirection::Output},
            {hit.edge.toNode, hit.edge.toPin, nodegraph::PinDirection::Input}};
        (void)OpenActionMenu(panGraphPoint_, Span<const GraphPinRef>(ends), user);
    } else {
        (void)OpenActionMenu(panGraphPoint_, {}, user);
    }
}

} // namespace rocks::editor
