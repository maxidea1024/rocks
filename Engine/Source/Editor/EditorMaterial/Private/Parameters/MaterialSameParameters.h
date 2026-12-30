#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphIdSource;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 이름과 종류가 같은 파라미터 노드를 하나로 고친다(Docs/Design/MaterialEditor 13.5절 MED71 — UE
// PropagateExpressionParameterChanges). GraphNodeEditing의 속성 변경 처리기가 쓰기 전에 부른다.
//   - 값을 고침: 문서의 나머지 노드에 기본값·묶음·순서·공유를 옮긴다(change.nodes에 더한다).
//   - 이름을 고침: 이미 있는 파라미터의 이름이면 그 값과 parameterId를 따른다. 새 이름이면 옛 id를
//     다른 노드가 쓸 때만 새 id를 받는다.
//   - 설명을 고침: 나머지 노드의 설명도 바꾼다.
//
// 오류: 할당 실패, 속성 Record 오류, id 발급 실패. 실패하면 change의 편집을 쓰지 않는다.
//
// 사용 예:
//   if (auto matched = MatchSameMaterialParameters(allocator, catalog, ids, change); !matched) {
//       return matched;
//   }
//   return nodeAssets.Adjust(change);   // 옮긴 텍스처의 샘플러 종류도 맞춘다
Result<void> MatchSameMaterialParameters(Allocator& allocator,
                                         const material::MaterialNodeCatalog& catalog,
                                         nodegraph::GraphIdSource& ids,
                                         GraphNodePropertyChange& change) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
