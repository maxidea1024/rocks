#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/GraphEditing/GraphNodePlace.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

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
    // 수 값의 기본값이다(Curve Atlas Row는 0이다 — 그 값은 커브 아틀라스의 행 번호다).
    double defaults[material::MaterialParameterComponents] = {0.0, 0.0, 0.0, 0.0};
    // 쿠킹이 기본값을 커브 아틀라스의 행 번호로 정한다(Curve Atlas Row).
    bool usesAtlasRow = false;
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

// 파라미터 종류마다 값을 담는 필드의 이름이다(정의에 없는 이름도 있다). 대표하는 필드가 앞이다.
Span<const StringView> MaterialParameterValueFields() noexcept;

// schema에 이름이 field인 필드가 있는지다.
bool HasMaterialNodeField(const TypeSchema& schema, StringView field) noexcept;

// definition의 값을 대표하는 필드다(값 칸 하나로 보일 수 없는 종류면 빈 글 — Static Component
// Mask).
StringView MaterialParameterValueField(const material::MaterialNodeDefinition& definition) noexcept;

// 이름이 같은지다(대소문자를 가리지 않는다). 빈 이름은 무엇과도 같지 않다.
bool SameMaterialParameterName(StringView left, StringView right) noexcept;

// name을 Inspector의 분류·묶음·줄 이름에 쓸 수 있게 바꿔 out 뒤에 붙인다. '|'는 분류 경로를, '/'는
// 줄의 저장 이름을 가르므로 %와 두 글자로 바꾼다. 오류: 할당 실패.
Result<void> AppendEscapedMaterialName(StringBuilderBase& out, StringView name) noexcept;

// asset의 묶음 group에 쓰는 분류 이름을 out 뒤에 붙인다. 머티리얼과 묶음마다 달라서 접힘이
// 머티리얼마다 따로 남는다. 오류: 할당 실패.
Result<void> AppendMaterialParameterCategory(StringBuilderBase& out, AssetId asset,
                                             StringView group) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
