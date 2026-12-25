#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <GraphView/GraphFindTerms.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

// 노드에 호스트가 더하는 검색 글이다(GraphFindSource::Describe가 채운다).
struct GraphFindWords {
    explicit GraphFindWords(Allocator& allocator) noexcept : name(allocator), text(allocator) {
    }

    // 이 노드만의 이름이다(파라미터 이름 등). 결과 줄에 "이름 - 제목"으로 보인다. 비어도 된다.
    String name;
    // 보이지 않고 찾기만 하는 글이다(가리키는 에셋의 이름 등).
    GraphFindText text;
};

// 노드 종류마다 다른 검색 글을 주는 편집기 쪽이다(Docs/Design/NodeGraph 11.4.14절 GD-V114 — UE
// UMaterialExpression::MatchesSearchQuery·DeepSearchQuery). 없으면 제목·핀·말풍선만 찾는다.
//
// 사용 예(파라미터 이름을 더한다):
//   Result<void> Describe(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
//                         const nodegraph::GraphNode& node, GraphFindWords& out) noexcept override
//   {
//       return out.name.TryAssign(ParameterNameOf(node));
//   }
class GraphFindSource {
public:
    virtual ~GraphFindSource() noexcept = default;

    // 찾기 하나가 시작한다. 이 뒤의 MatchesInside는 모두 같은 검색어다(답을 모아 둔 쪽이 비운다).
    virtual void BeginSearch() noexcept {
    }

    // graph에 있는 node의 글을 out에 더한다. 오류를 돌려주면 찾기가 그 오류로 실패한다.
    virtual Result<void> Describe(const nodegraph::GraphReadView& view,
                                  const nodegraph::Graph& graph, const nodegraph::GraphNode& node,
                                  GraphFindWords& out) noexcept = 0;
    // 노드가 가리키는 다른 그래프(함수 등) 안에 맞는 것이 있는지다. 노드 자신과 핀이 맞지 않을 때만
    // 묻는다. 읽지 못하면 로그를 남기고 거짓을 준다.
    virtual bool MatchesInside(const nodegraph::GraphNode& node,
                               const GraphFindTerms& terms) noexcept = 0;
};

} // namespace rocks::editor
