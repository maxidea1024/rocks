#pragma once

#include <Base/Guid.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigFunctionNodes.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks {

// graph의 node의 속성을 properties로 바꾸는 명령을 더한다. 바이트가 같으면 더하지 않는다. 핀의 목록
// pinsField에서 타입이 달라진 핀에 적은 값은 뜻이 달라지므로 먼저 지운다. 없어진 핀의 값과 연결은
// 고아 핀으로 남는다.
//
// 오류: 읽을 수 없는 속성, 할당 실패.
Result<void> AddControlRigPinOwnerUpdate(const ControlRigCatalog& catalog, Guid graph,
                                         const nodegraph::GraphNode& node, StringView pinsField,
                                         Span<const uint8> properties,
                                         nodegraph::GraphCommandList& out) noexcept;

// 부르는 노드 call을 function의 지금 핀에 맞추는 명령을 더한다. 이미 맞거나 읽을 수 없는 노드면
// 더하지 않는다. function은 isValid인 것이다. 오류: 할당 실패.
Result<void> AddControlRigCallUpdate(const ControlRigCatalog& catalog, Guid graph,
                                     const nodegraph::GraphNode& call,
                                     const ControlRigFunctionNodes& function,
                                     nodegraph::GraphCommandList& out) noexcept;

} // namespace rocks
