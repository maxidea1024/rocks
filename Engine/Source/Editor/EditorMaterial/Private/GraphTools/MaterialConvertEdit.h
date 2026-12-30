#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphView/GraphNodeInnerPins.h>

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphCommandList;
class GraphReadView;
struct Graph;
struct GraphNode;

} // namespace rocks::nodegraph

namespace rocks::editor {

struct MaterialGraphEditContext;

// Convert 노드의 성분을 잇는 명령이다(Docs/Design/MaterialEditor 15.9절 — UE
// SGraphNodeMaterialConvert의 FormConnection·BreakConnections·SetDefaultValue). 핀 하나의 성분은
// 타입의 폭만큼이다. 연결은 convertMappings에, 값은 핀의 defaultValue에 있다.

// node의 핀마다 성분과 값을, 그 사이의 연결을 out에 더한다. 없는 핀이나 성분을 가리키는 연결은
// 뺀다. 오류: Convert가 아니면 Unsupported, 속성 Record나 핀 목록의 오류, 할당 실패.
Result<void>
ReadMaterialConvertPins(Allocator& allocator, const material::MaterialNodeCatalog& catalog,
                        const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                        const nodegraph::GraphNode& node, GraphInnerPinSet& out) noexcept;

// link를 잇는다. 같은 출력 성분의 앞 연결은 지운다. 이미 있으면 명령이 없다. 오류: 없는 노드나 핀,
// 성분 NotFound, 그 밖은 ReadMaterialConvertPins와 같다.
//
// 사용 예:
//   GraphCommandList list(allocator);
//   if (BuildConnectMaterialConvert(context, node, {x, 0, out, 1}, list)) {
//       model.Execute(list, title);
//   }
Result<void> BuildConnectMaterialConvert(const MaterialGraphEditContext& context, Guid node,
                                         const GraphInnerLink& link,
                                         nodegraph::GraphCommandList& commands) noexcept;

// pin에 닿은 연결을 모두 끊는다. 연결이 없으면 명령이 없다. 오류는 BuildConnectMaterialConvert와
// 같다.
Result<void> BuildBreakMaterialConvert(const MaterialGraphEditContext& context, Guid node,
                                       const GraphInnerPinRef& pin,
                                       nodegraph::GraphCommandList& commands) noexcept;

// 연결이 없을 때 쓰는 값을 바꾼다. 값이 같으면 명령이 없다. 오류는 BuildConnectMaterialConvert와
// 같다.
Result<void> BuildMaterialConvertValue(const MaterialGraphEditContext& context, Guid node,
                                       const GraphInnerPinRef& pin, float value,
                                       nodegraph::GraphCommandList& commands) noexcept;

} // namespace rocks::editor
