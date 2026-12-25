#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/GraphEditing/GraphNodePlace.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <MaterialSchema/MaterialParameterType.h>

namespace rocks::material {

class MaterialNodeCatalog;
struct MaterialNodeDefinition;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphReadView;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 그래프 문서의 파라미터 노드 하나다(Docs/Design/MaterialEditor 13.5절).
struct MaterialParameterEntry {
    explicit MaterialParameterEntry(Allocator& allocator) noexcept
        : name(allocator), group(allocator) {
    }

    GraphNodePlace place;
    // 카탈로그의 것이다(카탈로그가 더 오래 산다).
    const material::MaterialNodeDefinition* definition = nullptr;
    material::MaterialParameterType type = material::MaterialParameterType::Scalar;
    Guid parameterId;
    String name;
    String group;
    int32 sortPriority = 0;
    // custom primitive data를 쓰지 않으면 NoPrimitiveDataIndex다.
    int32 primitiveDataIndex = material::NoPrimitiveDataIndex;
};

// view의 모든 그래프(접은 그래프 포함)에서 파라미터 노드를 문서 순서로 out에 담는다(먼저 비운다).
// 모르는 종류와 속성을 읽지 못하는 노드는 건너뛴다. 오류: 할당 실패.
//
// 사용 예:
//   Array<MaterialParameterEntry> parameters(allocator);
//   if (auto listed = CollectMaterialParameters(allocator, view, catalog, parameters); !listed) {
//       return listed;
//   }
Result<void> CollectMaterialParameters(Allocator& allocator, const nodegraph::GraphReadView& view,
                                       const material::MaterialNodeCatalog& catalog,
                                       Array<MaterialParameterEntry>& out) noexcept;

// 이름이 같은지다(대소문자를 가리지 않는다). 빈 이름은 무엇과도 같지 않다.
bool SameMaterialParameterName(StringView left, StringView right) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
