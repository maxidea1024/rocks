#pragma once

#include <NodeGraph/GraphFlatten.h>

// 평탄화의 앞 단계다(Docs/Design/NodeGraph 10.1절): 펼치기 전에 문서를 훑어 문제를 모은다. 문제가
// 없으면 펼치기는 할당 실패 말고는 실패하지 않는다.
namespace rocks::nodegraph::detail {

// 평탄화가 다루는 공통 노드 종류의 이름과 여러 간선을 다루는 법이다. 없는 종류는 빈 Name이다.
struct FlattenNodeTypes {
    Name collapsed;
    Name input;
    Name output;
    Name reroute;
    FlattenSharedInputs shared = FlattenSharedInputs::Reject;
};

// 접힌 노드 node의 하위 그래프다. 없으면 null이다.
const Graph* FindCollapsedGraph(const GraphDocument& document, Guid node) noexcept;

// main에서 닿는 접힌 그래프의 문제를 모두 problems에 더한다. 바깥 그래프부터, 같은 그래프에서는
// 노드 순서다. 오류: 할당 실패.
Result<void> FindFlattenProblems(const GraphDocument& document, const Graph& main,
                                 const FlattenNodeTypes& types, Allocator& allocator,
                                 Array<FlattenProblem>& problems) noexcept;

} // namespace rocks::nodegraph::detail
