#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/GraphEditing/GraphNodePlace.h>

namespace rocks::material {

class MaterialNodeCatalog;
struct MaterialNodeDefinition;

} // namespace rocks::material

namespace rocks::nodegraph {

struct GraphDocumentLayout;
class GraphReadView;

} // namespace rocks::nodegraph

namespace rocks::editor {

// Parameters 탭의 줄 하나다(Docs/Design/MaterialEditor 13.5절 MED72). 이름과 종류가 같은 노드들의
// 첫 노드가 그 파라미터를 대표한다.
struct MaterialParameterRow {
    explicit MaterialParameterRow(Allocator& allocator) noexcept
        : name(allocator), group(allocator), description(allocator) {
    }

    GraphNodePlace place;
    // 카탈로그의 것이다(카탈로그가 더 오래 산다).
    const material::MaterialNodeDefinition* definition = nullptr;
    String name;
    // 이름 없는 묶음과 "Global"은 비어 있다.
    String group;
    String description;
    int32 sortPriority = 0;
};

// view의 파라미터를 탭에 보일 순서로 out에 담는다(먼저 비운다). 이름 없는 묶음, groupOrder에 적힌
// 묶음(MaterialParameterGroupRank), 나머지 묶음(이름 순)의 차례이고, 묶음 안은 sortPriority와 이름
// 순이다. 대소문자를 가리지 않는다. 이름이 빈 파라미터는 노드마다 한 줄이다. custom primitive
// data를 쓰는 파라미터는 빠진다. 오류: 할당 실패.
//
// 사용 예:
//   Array<MaterialParameterRow> rows(allocator);
//   auto read = model.Read();
//   if (auto listed = ListMaterialParameters(allocator, read.Value().View(), read.Value().Layout(),
//                                            catalog, material.parameterGroups.View(), rows);
//       !listed) {
//       return listed;
//   }
Result<void> ListMaterialParameters(Allocator& allocator, const nodegraph::GraphReadView& view,
                                    const nodegraph::GraphDocumentLayout& layout,
                                    const material::MaterialNodeCatalog& catalog,
                                    Span<const String> groupOrder,
                                    Array<MaterialParameterRow>& out) noexcept;

// 두 목록이 같은 줄을 같은 차례로 보이는지다.
bool SameMaterialParameterRows(Span<const MaterialParameterRow> left,
                               Span<const MaterialParameterRow> right) noexcept;

// 두 줄이 같은 묶음인지다(대소문자를 가리지 않는다).
bool SameMaterialParameterGroup(StringView left, StringView right) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
