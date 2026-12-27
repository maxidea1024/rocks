#include <GraphView/GraphCanvas.h>

#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphNodeInnerPins.h>
#include <Localization/Loc.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuPanel.h>

// 노드 안쪽 핀의 편집을 처리기에 넘긴다(Docs/Design/NodeGraph 11.4.19절).
namespace rocks::editor {

namespace {

constexpr TextLiteral BreakInnerConnection =
    Loc("GraphView.InnerPins.BreakConnection", "Break Connection");
constexpr TextLiteral BreakInnerConnections =
    Loc("GraphView.InnerPins.BreakConnections", "Break Connections");

} // namespace

void GraphCanvas::SetNodeInnerPins(const SharedPtr<GraphNodeInnerPins>& innerPins) noexcept {
    innerPins_ = innerPins;
    if (contextInnerPin_) {
        CloseContextMenu();
    }

    RequestNodeRebuild();
}

void GraphCanvas::ConnectInnerPins(Guid node, const GraphInnerLink& link) noexcept {
    // 처리기가 자기를 바꿔도 되게 잡고 부른다.
    if (const SharedPtr<GraphNodeInnerPins> handler = innerPins_) {
        handler->Connect(node, link);
    }
}

void GraphCanvas::BreakInnerPin(Guid node, const GraphInnerPinRef& pin) noexcept {
    if (const SharedPtr<GraphNodeInnerPins> handler = innerPins_) {
        handler->Break(node, pin);
    }
}

bool GraphCanvas::SetInnerPinValue(Guid node, const GraphInnerPinRef& pin, float value) noexcept {
    const SharedPtr<GraphNodeInnerPins> handler = innerPins_;
    return handler && handler->SetValue(node, pin, value);
}

void GraphCanvas::OpenInnerPinMenu(Guid node, const GraphInnerPinRef& pin, Vec2 windowPoint,
                                   uint32 user) noexcept {
    ui::AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return;
    }

    // 열지 못한 까닭은 OpenContextMenuAt이 남긴다.
    (void)OpenContextMenuAt(GraphContextMenuKind::Node, node, GraphPinRef{node, Name(), {}},
                            view_.PanelToGraph(inverse.Apply(windowPoint)), user,
                            {.innerPin = pin});
}

Result<SharedPtr<ui::Element>> GraphCanvas::MakeInnerPinMenu(ui::MenuBuilder& menu) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    const GraphNodeElement* element = FindNodeElement(contextNode_);
    if (element == nullptr || !contextInnerPin_) {
        return Made::Failure(ErrorCode::NotFound);
    }

    const GraphInnerPinRef pin = *contextInnerPin_;
    usize links = 0;
    for (const GraphInnerLink& link : element->Content().innerLinks) {
        links += link.Touches(pin) ? 1 : 0;
    }

    menu.AddEntry(Text(links == 1 ? BreakInnerConnection : BreakInnerConnections),
                  {.execute = Delegate<void()>::CreateLambda(
                       // 문맥은 다음 메뉴를 열 때까지 남는다.
                       [this]() noexcept { BreakInnerPin(contextNode_, *contextInnerPin_); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [isLinked = links > 0]() noexcept { return isLinked; })});
    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

} // namespace rocks::editor
