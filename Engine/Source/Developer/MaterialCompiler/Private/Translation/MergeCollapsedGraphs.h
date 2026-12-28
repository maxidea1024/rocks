#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>

// 파라미터를 모을 때 접힌 그래프를 푸는 길이다(Docs/Design/MaterialEditor 15.4절).
namespace rocks::material::detail {

// main과 그 안의 접힌 그래프(겹친 것까지)의 노드를 out에 모은다. 간선은 옮기지 않는다. 접힌 노드가
// 꺼졌거나 입력 하나에 간선이 둘이면 nodegraph::FlattenCollapsedGraphs는 멈추지만, 이 함수는 모두
// 모은다(목록에서 파라미터가 빠지면 그 override가 쓰이지 않는 것으로 보인다). 접힌 노드가 없으면
// out을 쓰지 않고 false다. 오류: 할당 실패.
Result<bool> MergeCollapsedGraphs(const nodegraph::GraphDocument& document,
                                  const nodegraph::Graph& main, NamePool& names,
                                  nodegraph::Graph& out) noexcept;

} // namespace rocks::material::detail
