#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphIdSource;

} // namespace rocks::nodegraph

namespace rocks::editor {

struct GraphNodePropertyChange;

// 핀을 만드는 배열 원소(MaterialNodeDefinition::pinElements)의 id와 이름을 노드 안에서 겹치지 않게
// 고친다(Docs/Design/MaterialEditor 7.7절 MED122). GraphNodeEditing의 속성 변경 처리기가 쓰기 전에
// 부른다. 더하거나 복제한 원소는 새 id를 받고, 같은 자리의 값만 바뀐 원소는 옛 id와 연결을 지킨다.
// 이름은 고친 원소만 바꾼다.
//
// 오류: 할당 실패, 속성 Record 오류, id 발급 실패. 실패하면 change의 편집을 쓰지 않는다.
//
// 사용 예:
//   if (auto kept = KeepPinElementsDistinct(allocator, catalog, ids, change); !kept) {
//       return kept;
//   }
Result<void> KeepPinElementsDistinct(Allocator& allocator,
                                     const material::MaterialNodeCatalog& catalog,
                                     nodegraph::GraphIdSource& ids,
                                     GraphNodePropertyChange& change) noexcept;

} // namespace rocks::editor
