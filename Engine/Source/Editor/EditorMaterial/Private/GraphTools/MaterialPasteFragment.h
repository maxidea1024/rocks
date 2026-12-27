#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks::nodegraph {

struct GraphFragment;
class NodeTypeRegistry;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 붙일 조각에서 index번째 노드와 그 연결을 뺀다. 오류: index가 범위 밖이면 InvalidArgument.
Result<void> RemoveFragmentNode(nodegraph::GraphFragment& fragment, usize index) noexcept;

// 머티리얼에서 복사한 조각을 함수에 붙일 수 있게 하거나 그 반대로 한다(Docs/Design/MaterialEditor
// 15.6절 "창" 5 — UE는 두 그래프의 schema가 하나라 그대로 붙는다). 조각의 도메인을 domain으로
// 바꾸고, domain에 없는 종류의 노드(함수의 입출력, 레이어 스택 등)와 그 연결을 뺀다. 뺀 노드의 수를
// 준다. 이미 domain이거나 머티리얼 그래프의 조각이 아니면 그대로 두고 0이다. 등록되지 않은 종류는
// 붙이기가 다루므로 남긴다.
//
// 사용 예:
//   const auto left = MoveFragmentToDomain(registry, document.domain, fragment);
//   if (left && left.Value() != 0) { ... 붙이지 못한 노드가 있다고 알린다 ... }
Result<usize> MoveFragmentToDomain(const nodegraph::NodeTypeRegistry& registry, Name domain,
                                   nodegraph::GraphFragment& fragment) noexcept;

} // namespace rocks::editor
