#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::nodegraph {

class GraphReadView;

} // namespace rocks::nodegraph

// 이름이 문서에서 겹치지 않아야 하는 노드다(Docs/Design/MaterialEditor 13.6절 MED80·15.6절 5).
// 새 노드와 붙인 노드가 같은 규칙을 쓴다. 파라미터는 종류마다 규칙이 달라 여기 없다.
namespace rocks::material {

class MaterialNodeCatalog;
struct MaterialNodeDefinition;

// 이름을 서로 견주는 노드 묶음이다.
struct MaterialNodeNameGroup {
    StringView field;
    StringView types[2];
    // 새 노드와 붙인 노드가 새 id를 받는다(함수 핀의 식별자 — UE ConditionallyGenerateId(true)).
    bool hasId = false;

    bool Contains(StringView type) const noexcept {
        return type == types[0] || (!types[1].IsEmpty() && type == types[1]);
    }
};

// 묶음 전부다: 재경유 선언, 함수 입력, 함수·레이어 출력.
Span<const MaterialNodeNameGroup> MaterialNodeNameGroups() noexcept;

// type이 든 묶음이다(없으면 null).
const MaterialNodeNameGroup* FindMaterialNodeNameGroup(StringView type) noexcept;

// 정의가 field에 주는 처음 이름이다(없으면 빈 글).
StringView DefaultMaterialNodeName(const MaterialNodeDefinition& definition,
                                   StringView field) noexcept;

// 문서에서 group의 노드가 쓰는 이름을 names 뒤에 더한다. skipped 노드와 읽지 못하는 노드는
// 건너뛴다. 오류: 할당 실패.
Result<void> CollectMaterialNodeNames(const nodegraph::GraphReadView& view,
                                      const MaterialNodeCatalog& catalog,
                                      const MaterialNodeNameGroup& group, Guid skipped,
                                      Allocator& allocator, Array<String>& names) noexcept;

} // namespace rocks::material
