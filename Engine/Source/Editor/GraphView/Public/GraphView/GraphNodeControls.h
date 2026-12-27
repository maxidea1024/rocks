#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <GraphView/GraphNodeButton.h>

namespace rocks::nodegraph {

class GraphReadView;
struct GraphNode;

} // namespace rocks::nodegraph

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

// 노드의 단추 하나가 하는 일이다.
enum class GraphNodeControl : uint8 {
    // 단추가 없다.
    None,
    // 누르면 바로 한다(GraphNodeControls::Press).
    Press,
    // 누르면 단추 아래에 메뉴를 연다(GraphNodeControls::FillMenu).
    Menu
};

// 노드 하나에 두는 단추다.
struct GraphNodeControlSet {
    // 입력 핀 아래의 "Add Input"과 출력 핀 아래의 "Add Output"이다.
    GraphNodeControl addInput = GraphNodeControl::None;
    GraphNodeControl addOutput = GraphNodeControl::None;
    // 제목 오른쪽의 메뉴 단추다.
    GraphNodeControl title = GraphNodeControl::None;

    bool operator==(const GraphNodeControlSet&) const noexcept = default;

    // button이 하는 일이다(접는 화살표와 눈은 None).
    GraphNodeControl Of(GraphNodeButton button) const noexcept {
        switch (button) {
        case GraphNodeButton::AddInput:
            return addInput;
        case GraphNodeButton::AddOutput:
            return addOutput;
        case GraphNodeButton::Menu:
            return title;
        case GraphNodeButton::AdvancedPins:
        case GraphNodeButton::Body:
        case GraphNodeButton::Preview:
            return GraphNodeControl::None;
        }

        return GraphNodeControl::None;
    }
};

// 편집기가 노드에 두는 단추다(Docs/Design/NodeGraph 11.4.18절 — UE SGraphNode::AddPinButtonContent,
// SGraphNodeMaterialOperator의 연산 메뉴). GraphCanvas::SetNodeControls가 건다. 읽기 전용 그래프,
// 재경유 점, 핀 목록을 모르는 노드에는 단추가 없다. 소유 스레드에서 불린다.
//
// 사용 예:
//   class Controls final : public GraphNodeControls {
//       GraphNodeControlSet ControlsOf(const nodegraph::GraphReadView&,
//                                      const nodegraph::GraphNode& node) const noexcept override {
//           return {.addInput = node.type == sum_ ? GraphNodeControl::Press
//                                                 : GraphNodeControl::None};
//       }
//       void Press(Guid node, GraphNodeButton) noexcept override { AddInput(node); }
//       Result<void> FillMenu(Guid, GraphNodeButton, ui::MenuBuilder&) noexcept override {
//           return Result<void>::Failure(ErrorCode::Unsupported);
//       }
//   };
//   canvas->SetNodeControls(controls);
class GraphNodeControls {
public:
    virtual ~GraphNodeControls() noexcept = default;

    // node에 둘 단추다. 노드를 다시 채울 때마다 묻는다. 부르는 동안 문서를 고치지 않는다.
    virtual GraphNodeControlSet ControlsOf(const nodegraph::GraphReadView& view,
                                           const nodegraph::GraphNode& node) const noexcept = 0;

    // Press 단추를 눌렀다. 문서를 고쳐도 된다.
    virtual void Press(Guid node, GraphNodeButton button) noexcept = 0;

    // Menu 단추의 메뉴를 채운다. 메뉴는 모델이 바뀌면 닫힌다. 오류면 메뉴를 열지 않는다.
    virtual Result<void> FillMenu(Guid node, GraphNodeButton button,
                                  ui::MenuBuilder& menu) noexcept = 0;
};

} // namespace rocks::editor
