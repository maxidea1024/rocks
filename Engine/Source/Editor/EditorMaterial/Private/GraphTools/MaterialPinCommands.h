#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::nodegraph {

class GraphCommandList;

} // namespace rocks::nodegraph

namespace rocks::editor {

struct MaterialGraphEditContext;

// 핀 메뉴의 머티리얼 명령을 만든다(Docs/Design/MaterialEditor 13.4절 MED68). 실패하면 commands에
// 이미 더한 명령이 남을 수 있으므로 호출자는 목록을 버린다.

// node의 입력 pin을 파라미터로 만들 때 생기는 노드 종류다(UE GetOnPromoteToParameterClass). 만들 수
// 없는 핀이면 빈 글이다. 연결이 있는지는 보지 않는다.
StringView MaterialPromotedType(const MaterialGraphEditContext& context,
                                const nodegraph::GraphNode& node,
                                const nodegraph::PinDescriptor& pin) noexcept;

// 입력 pin에 이어진 새 파라미터를 그 노드의 왼쪽에 만들고 새 노드를 준다. 이름은 name이고 겹치면
// "_1"·"_2"…를 붙인다. name이 비었으면 그 종류의 기본 이름이다.
// 오류: 노드나 핀이 없으면 NotFound, 만들 수 없는 핀이면 Unsupported, 노드 만들기와 할당의 오류.
//
// 사용 예:
//   GraphCommandList list(allocator);
//   const auto made = BuildPromotePin(context, {node, pin}, "Metallic", list);
//   if (made) { model.Execute(list, title); }
Result<Guid> BuildPromotePin(const MaterialGraphEditContext& context, const nodegraph::PinRef& pin,
                             StringView name, nodegraph::GraphCommandList& commands) noexcept;

// 지울 수 있는 핀인지다: Convert의 핀과, 연산에 필요한 수보다 많은 Operator의 입력이다.
bool CanDeleteMaterialPin(const MaterialGraphEditContext& context, const nodegraph::PinRef& pin,
                          nodegraph::PinDirection direction) noexcept;

// 핀을 지운다. 그 핀의 연결은 끊고 뒤 핀의 연결은 제 핀을 따라 옮긴다.
// 오류: CanDeleteMaterialPin이 아니면 Unsupported, 속성을 읽거나 쓰지 못한 오류, 할당 실패.
Result<void> BuildDeleteMaterialPin(const MaterialGraphEditContext& context,
                                    const nodegraph::PinRef& pin, nodegraph::PinDirection direction,
                                    nodegraph::GraphCommandList& commands) noexcept;

} // namespace rocks::editor
