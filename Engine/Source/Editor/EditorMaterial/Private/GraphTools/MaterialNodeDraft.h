#pragma once

#include <Base/Guid.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::material {

class MaterialNodeCatalog;
struct MaterialNodeDefinition;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphCommandList;
class GraphIdSource;
class GraphReadView;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 그래프 하나를 고치는 명령을 만드는 재료다. 명령을 만드는 동안만 쓴다.
struct MaterialGraphEditContext {
    const nodegraph::GraphReadView& view;
    const nodegraph::GraphDocumentLayout& layout;
    const material::MaterialNodeCatalog& catalog;
    nodegraph::GraphIdSource& ids;
    Allocator& allocator;
    Guid graph{};
};

// 아직 그래프에 넣지 않은 새 노드다.
struct MaterialNodeDraft {
    explicit MaterialNodeDraft(Allocator& allocator) noexcept : node(allocator), layout(allocator) {
    }

    nodegraph::GraphNode node;
    nodegraph::NodeLayout layout;
    // 재경유 같은 공통 종류면 null이다.
    const material::MaterialNodeDefinition* definition = nullptr;
};

// 종류가 type인 새 노드를 position에 만든다. id와 처음 속성(파라미터 이름·id 포함)까지 채운다.
// 오류: 등록되지 않은 종류 NotFound, schema와 id 공급자의 오류, 할당 실패.
//
// 사용 예:
//   MaterialNodeDraft draft(context.allocator);
//   if (!MakeMaterialNodeDraft(context, "Material.Constant", place, draft)) { ... }
//   commands.InsertNode(context.graph, draft.node, draft.layout);
Result<void> MakeMaterialNodeDraft(const MaterialGraphEditContext& context, StringView type,
                                   Vec2 position, MaterialNodeDraft& out) noexcept;

// node의 카탈로그 정의다(재경유 같은 공통 종류와 모르는 종류는 null).
const material::MaterialNodeDefinition*
FindMaterialNodeDefinition(const MaterialGraphEditContext& context, Guid node) noexcept;

// context의 그래프에 있는 node다(없으면 null).
const nodegraph::GraphNode* FindMaterialNode(const MaterialGraphEditContext& context,
                                             Guid node) noexcept;

// node의 자리다(배치가 없으면 원점).
Vec2 MaterialNodePosition(const MaterialGraphEditContext& context, Guid node) noexcept;

} // namespace rocks::editor
