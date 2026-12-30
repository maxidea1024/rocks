#pragma once

#include "ControlRigGraphLinks.h"

#include <ControlRigTools/ControlRigAnyType.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

class ControlRigCatalog;

// graph의 노드 start가 속한 묶음의 Any 핀의 타입을 구한다. pending이 있으면 이은 뒤의 모습으로
// 구한다. start에 Any 핀이 없으면 Unknown이고 묶음은 start 하나다. 핀을 알 수 없는 노드와 접힌
// 그래프의 경계는 없는 것으로 본다. 컴파일러는 그래프를 편 뒤에 부른다.
//
// 오류: 할당 실패.
Result<void> ResolveControlRigAnyType(const nodegraph::GraphReadView& view,
                                      const nodegraph::Graph& graph,
                                      const ControlRigCatalog& catalog, Guid start,
                                      const Optional<ControlRigPendingEdge>& pending,
                                      Allocator& scratch, ControlRigAnyType& out) noexcept;

} // namespace rocks
