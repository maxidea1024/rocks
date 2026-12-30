#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::material {

class MaterialNodeCatalog;
enum class ConvertValueType : uint8;
enum class OperatorKind : uint8;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphCommandList;
struct GraphNode;

} // namespace rocks::nodegraph

namespace rocks::editor {

struct GraphNodePropertyChange;
struct MaterialGraphEditContext;

// Operator와 Convert 노드의 핀 수를 바꾸는 명령이다(Docs/Design/MaterialEditor 15.9절 — UE
// UMaterialExpressionOperator·UMaterialExpressionConvert). 핀 지우기는 BuildDeleteMaterialPin이다.

inline constexpr StringView MaterialOperatorNodeType = "Material.Operator";
inline constexpr StringView MaterialConvertNodeType = "Material.Convert";

// Operator 노드의 연산이다. 오류: 속성 Record 오류.
Result<material::OperatorKind>
ReadMaterialOperatorKind(Allocator& allocator, const material::MaterialNodeCatalog& catalog,
                         const nodegraph::GraphNode& node) noexcept;

// direction 쪽에 핀을 더할 수 있는지다: 입력을 더 둘 수 있는 연산(Add·Multiply)의 입력과 Convert의
// 두 쪽이다. 핀이 가장 많은 노드(MaxPinsPerNode)와 읽지 못하는 노드는 거짓이다.
bool CanAddMaterialPin(Allocator& allocator, const material::MaterialNodeCatalog& catalog,
                       const nodegraph::GraphNode& node,
                       nodegraph::PinDirection direction) noexcept;

// node의 direction 쪽 끝에 처음 값인 핀을 하나 더한다. type은 Convert의 핀 타입이다(Operator는 보지
// 않는다). 오류: 없는 노드 NotFound, CanAddMaterialPin이 아니면 Unsupported, 속성 Record 오류, 할당
// 실패.
//
// 사용 예:
//   GraphCommandList list(allocator);
//   if (BuildAddMaterialPin(context, node, PinDirection::Input, ConvertValueType::Vector3, list)) {
//       model.Execute(list, title);
//   }
Result<void> BuildAddMaterialPin(const MaterialGraphEditContext& context, Guid node,
                                 nodegraph::PinDirection direction, material::ConvertValueType type,
                                 nodegraph::GraphCommandList& commands) noexcept;

// Operator 노드의 연산을 kind로 바꾸고 입력 수를 맞춘다. 두 연산이 다 입력을 더 둘 수 있거나 입력
// 수가 같으면 입력은 그대로다. 아니면 kind에 필요한 수로 늘리거나 줄인다. 줄어든 입력에 있던 연결은
// 사라진 핀의 연결로 남아 빨갛게 보인다. 이미 kind면 명령이 없다. 오류: 없는 노드 NotFound,
// Operator가 아니면 Unsupported, 속성 Record 오류, 할당 실패.
Result<void> BuildMaterialOperatorKind(const MaterialGraphEditContext& context, Guid node,
                                       material::OperatorKind kind,
                                       nodegraph::GraphCommandList& commands) noexcept;

// Details에서 연산을 바꾼 편집의 입력 수를 BuildMaterialOperatorKind처럼 맞춘다. 연산을 바꾸지 않은
// 편집과 다른 노드는 그대로다. 오류: 속성 Record 오류, 할당 실패.
Result<void> FitMaterialOperatorInputs(Allocator& allocator,
                                       const material::MaterialNodeCatalog& catalog,
                                       GraphNodePropertyChange& change) noexcept;

} // namespace rocks::editor
