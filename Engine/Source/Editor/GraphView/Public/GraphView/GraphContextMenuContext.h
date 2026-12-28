#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Text/StringView.h>
#include <GraphView/GraphHit.h>
#include <NodeGraph/GraphDocument.h>

// 그래프 캔버스 문맥 메뉴의 문맥이다(Docs/Design/NodeGraph 11.4.7절 NG5e2b GD-V60 — UE
// FGraphContextMenuArguments·UGraphNodeContextMenuContext 자리).
// 처리기(GraphCanvas::SetOnContextMenu)와 확장(SetOnExtendContextMenu)이 받는다.
namespace rocks::editor {

// 오른쪽 클릭한 대상이다.
enum class GraphContextMenuKind : uint8 {
    // 빈 곳이다(노드 생성 메뉴 자리).
    Empty,
    // 연결선이다(wire가 그 간선).
    Wire,
    // 노드다(node, 편집기 상자 포함).
    Node,
    // 핀이다(node·pin).
    Pin,
    // 주석 상자의 제목이나 가장자리다(comment).
    Comment
};

// 기본 묶음 이름이다(확장이 문맥 section으로 받아 어느 묶음 끝인지 고른다 — 안정 이름, 표시 문구
// 아님).
struct GraphContextMenuSections {
    static constexpr StringView PinActions = "PinActions";
    // 핀 묶음의 값 항목(Reset Pin to Default Value) 바로 앞이다. 핀의 값을 바꾸는 도메인 명령의
    // 자리다.
    static constexpr StringView PinValues = "PinValues";
    // Node Actions 묶음의 맨 앞이다(Break Node Link(s)보다 앞 — UE 도메인 노드 명령의 자리).
    static constexpr StringView NodeActionsStart = "NodeActionsStart";
    static constexpr StringView NodeActions = "NodeActions";
    static constexpr StringView General = "General";
    static constexpr StringView Organization = "Organization";
};

// 문맥 메뉴 하나의 문맥이다. selection은 부르는 동안만 유효하다(캔버스 선택 — 선택한 순서). 처리기
// 안에서 문맥 메뉴를 다시 열면(OpenNodeContextMenu·OpenPinContextMenu) 받은 selection은 무효다 —
// 필요하면 먼저 복사한다.
// section은 확장 호출에서만 뜻이 있다: 기본 묶음 이름이면 그 묶음 끝(NodeActionsStart·PinValues는
// 제자리), 빈 값이면 메뉴 끝(호스트가 새 묶음을 더한다).
//
// 사용 예(머티리얼 에디터가 노드 메뉴 "Node Actions" 끝에 도메인 명령을 더함):
//   canvas->SetOnExtendContextMenu(GraphCanvas::ExtendContextMenuHandler::CreateLambda(
//       [](const GraphContextMenuContext& context, ui::MenuBuilder& menu) noexcept {
//           if (context.kind == GraphContextMenuKind::Node &&
//               context.section == GraphContextMenuSections::NodeActions) {
//               menu.AddEntry(Loc("Material.ConvertToParameter", "Convert to Parameter"), action);
//           }
//       }));
struct GraphContextMenuContext {
    // 누른 대상 종류다(Pin이면 pin, Node면 node, Wire면 wire가 뜻이 있다).
    GraphContextMenuKind kind = GraphContextMenuKind::Empty;
    // 캔버스가 보이는 그래프다.
    Guid graph;
    // Node·Pin이면 그 노드다(Pin이면 pin.node와 같다). 그 밖에는 0이다.
    Guid node;
    // Pin이면 누른 핀이다(그 밖에는 node만 채우거나 빈 값).
    GraphPinRef pin;
    // Wire면 누른 연결선의 간선이다(그 밖에는 빈 값).
    nodegraph::GraphEdge wire;
    // Comment면 누른 주석이다(그 밖에는 0).
    Guid comment;
    // 오른쪽 버튼을 누른 그래프 점이다.
    Vec2 graphPoint{};
    // 고른 노드다. 고른 주석은 GraphCanvas::SelectedComments로 본다.
    Span<const Guid> selection;
    StringView section;
    // 메뉴를 연 사용자다(UiFramework 사용자 번호 — 초점·팝업 대상).
    uint32 user = 0;
};

} // namespace rocks::editor
