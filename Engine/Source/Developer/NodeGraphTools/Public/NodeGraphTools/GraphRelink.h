#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphConnectCheck.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

// 화살표의 한쪽 끝을 다른 노드로 옮긴다(Docs/Design/NodeGraph 11.4.23절 GD-V173 — 상태 기계에서
// 전이의 출발이나 도착을 끌어 옮기기). 화살표에 있는 연결 노드는 그대로라 속성과 하위 그래프가
// 남는다.
//
// 사용 예(전이 둘의 도착을 state로 옮긴다):
//   GraphRelink relink;
//   relink.graph = graph;
//   relink.links = transitions;
//   relink.newEnd = PinRef{state, inPin};
//   auto check = CheckGraphRelink(view, relink, scratch);
//   if (check && check.Value().Allowed()) {
//       GraphCommandList list(allocator);
//       auto built = AppendGraphRelink(view, relink, scratch, list);
//   }
namespace rocks::nodegraph {

// 옮길 끝과 새 끝이다.
struct GraphRelink {
    Guid graph;
    // 옮길 연결 노드다. 두 끝이 모두 같아야 한다. 비었으면 edge를 옮긴다.
    Span<const Guid> links;
    // 연결 노드가 없는 화살표의 간선이다(입구에서 상태로 가는 것). links가 있으면 쓰지 않는다.
    GraphEdge edge;
    // 참이면 도착을, 거짓이면 출발을 옮긴다.
    bool movesTarget = true;
    // 새 끝의 핀이다. 도착이면 입력, 출발이면 출력이다.
    PinRef newEnd;
};

// 옮길 수 없는 까닭이다.
enum class GraphRelinkIssue : uint8 {
    None,
    // 지금의 끝과 같은 노드다.
    SameEnd,
    // 옮길 것이 화살표가 아니다: 간선이 없거나, 연결 노드의 두 끝이 갖춰지지 않았거나, 끝이 서로
    // 다르다.
    NotArrow,
    // 새 두 끝을 이을 수 없다. 까닭은 GraphRelinkCheck::connection에 있다.
    Denied,
    // 옮기는 것이 아닌 간선이 끊긴다.
    BreaksOthers
};

// CheckGraphRelink의 결과다.
struct GraphRelinkCheck {
    GraphRelinkIssue issue = GraphRelinkIssue::None;
    // 새 출발에서 새 도착으로 잇는 판정이다. 화면이 까닭을 연결할 때와 같이 보인다. SameEnd와
    // NotArrow면 채우지 않는다.
    ConnectCheck connection;

    bool Allowed() const noexcept {
        return issue == GraphRelinkIssue::None;
    }
};

// relink를 할 수 있는지다. 새 두 끝을 새로 이을 때와 같은 schema 판정으로 정한다. 연결 노드가 있는
// 화살표면 판정이 그 종류를 사이에 넣는 것이어야 하고, 없는 화살표면 사이에 아무것도 넣지 않는
// 것이어야 한다. 노드를 만들지 않으므로 그래프의 노드 상한은 보지 않는다. 문서를 바꾸지 않는다.
//
// 오류: 할당 실패, 핀 수집의 NotFound 밖 오류.
ROCKS_NODEGRAPHTOOLS_API Result<GraphRelinkCheck>
CheckGraphRelink(const GraphReadView& view, const GraphRelink& relink, Allocator& scratch) noexcept;

// relink의 명령을 out 끝에 더한다. 모두 옮기거나 하나도 옮기지 않는다. 판정이 옛 간선을 바꾸는
// 도메인이면 화살표마다 Connect 하나이고, 아니면 앞에 옛 간선의 Disconnect를 둔다.
//
// 오류: 옮길 수 없으면 InvalidArgument(out은 그대로다), CheckGraphRelink의 오류.
ROCKS_NODEGRAPHTOOLS_API Result<void> AppendGraphRelink(const GraphReadView& view,
                                                        const GraphRelink& relink,
                                                        Allocator& scratch,
                                                        GraphCommandList& out) noexcept;

} // namespace rocks::nodegraph
