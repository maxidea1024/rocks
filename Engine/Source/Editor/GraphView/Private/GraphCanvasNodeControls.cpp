#include <GraphView/GraphCanvas.h>

#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphNodeControls.h>
#include <GraphView/GraphNodeElement.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 편집기가 노드에 두는 단추다(Docs/Design/NodeGraph 11.4.18절).
namespace rocks::editor {

namespace {

const Box2<float>& ControlBox(const GraphNodeLayout& layout, GraphNodeButton button) noexcept {
    if (button == GraphNodeButton::AddInput) {
        return layout.addInput.box;
    }

    return button == GraphNodeButton::AddOutput ? layout.addOutput.box : layout.menuButton;
}

} // namespace

void GraphCanvas::SetNodeControls(const SharedPtr<GraphNodeControls>& controls) noexcept {
    controls_ = controls;
    if (contextButton_) {
        // 열린 메뉴의 항목은 앞 처리기의 것이다.
        CloseContextMenu();
    }

    RequestNodeRebuild();
}

void GraphCanvas::PressControl(Guid node, GraphNodeButton button, uint32 user) noexcept {
    const GraphNodeElement* element = FindNodeElement(node);
    if (element == nullptr || !controls_) {
        return;
    }

    switch (element->Content().controls.Of(button)) {
    case GraphNodeControl::None:
        break;
    case GraphNodeControl::Press: {
        // 처리기가 자기를 바꿔도 되게 잡고 부른다.
        const SharedPtr<GraphNodeControls> controls = controls_;
        controls->Press(node, button);
        break;
    }
    case GraphNodeControl::Menu: {
        const Box2<float>& box = ControlBox(element->Layout(), button);
        const Vec2 below = element->GraphPosition() + Vec2{box.min.x, box.max.y};
        // 열지 못한 까닭은 OpenContextMenuAt이 남긴다.
        (void)OpenContextMenuAt(GraphContextMenuKind::Node, node, GraphPinRef{node, Name(), {}},
                                below, user, Optional<GraphNodeButton>(button));
        break;
    }
    }
}

Result<SharedPtr<ui::Element>> GraphCanvas::MakeControlMenu(ui::MenuBuilder& menu) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (!controls_ || !contextButton_) {
        return Made::Failure(ErrorCode::NotReady);
    }

    if (auto filled = controls_->FillMenu(contextNode_, *contextButton_, menu); !filled) {
        return Made::Failure(filled.Error());
    }

    auto panel = menu.MakePanel();
    if (!panel) {
        return Made::Failure(panel.Error());
    }

    contextEmpty_ = panel.Value()->ChildCount() == 0;
    return contextEmpty_ ? Made::Failure(ErrorCode::NotFound)
                         : Made::Success(SharedPtr<ui::Element>(panel.Value()));
}

} // namespace rocks::editor
