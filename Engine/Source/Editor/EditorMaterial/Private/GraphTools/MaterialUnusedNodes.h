#pragma once

#include "MaterialGraphChoice.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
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
// 노드의 안은 세지 않는다. 함수의 입력 노드는 쓰이지 않아도 남긴다(15.6절 "창" 6항). 오류: 할당
// 실패, 속성 Record 오류.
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

// choice의 조건에서 결과에 쓰이지 않는 노드의 id를 모든 그래프에서 모은다(14.3절 MED87·MED88 — UE
// UMaterial::GetAllReferencedExpressions). out은 비우고 채운다. 조건이 어느 쪽도 고르지 않거나 결과
// 노드가 없으면 비어 있다. 정적 스위치를 따라가는 조건은 그런 스위치가 문서에 있을 때만 고르는
// 것이다. 오류: 할당 실패, 속성 Record 오류(out은 일부만 차 있다).
//
// 사용 예:
//   Array<Guid> unused(allocator);
//   auto found = CollectUnusedMaterialNodes(view, catalog, {.tier = MaterialPreviewTier::Sm6},
//                                           allocator, unused);
Result<void> CollectUnusedMaterialNodes(const nodegraph::GraphReadView& view,
                                        const material::MaterialNodeCatalog& catalog,
                                        const MaterialGraphChoice& choice, Allocator& allocator,
                                        Array<Guid>& out) noexcept;

} // namespace rocks::editor
