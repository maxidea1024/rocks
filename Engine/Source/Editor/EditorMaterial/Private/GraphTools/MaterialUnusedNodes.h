#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphCommandList;
class GraphReadView;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 결과가 되는 노드가 있는지다(Docs/Design/MaterialEditor 13.3절 MED62): 머티리얼의 결과 노드나
// 함수의 Function Output 노드. 없으면 무엇이 쓰이는지 알 수 없다.
bool HasMaterialGraphResult(const nodegraph::GraphReadView& view) noexcept;

// 결과에 쓰이지 않는 노드를 모두 지우는 명령을 out에 더하고 지울 노드 수를 준다(MED62 — UE
// UMaterialGraph::GetUnusedExpressions). 결과 노드, custom 출력 노드, Function Output 노드에서 입력
// 쪽으로 닿는 노드가 쓰이는 노드다. 이름 있는 재경유의 사용 노드는 그 선언으로 이어지고, 접은
// 노드는 안팎이 이어진다. 종류를 모르는 노드는 결과인지 알 수 없으므로 남긴다. 함께 지워지는 접은
// 노드의 안은 세지 않는다. 오류: 할당 실패, 속성 Record 오류.
//
// 사용 예:
//   nodegraph::GraphCommandList list(allocator);
//   auto removed = BuildMaterialCleanUp(view, catalog, allocator, list);
//   if (removed && removed.Value() > 0) {
//       (void)model.Execute(list, Text(MaterialCleanUpTitle));
//   }
Result<usize> BuildMaterialCleanUp(const nodegraph::GraphReadView& view,
                                   const material::MaterialNodeCatalog& catalog,
                                   Allocator& allocator, nodegraph::GraphCommandList& out) noexcept;

} // namespace rocks::editor
