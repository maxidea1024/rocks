#pragma once

#include <ControlRigTools/ControlRigCatalog.h>
#include <Core/Containers/Span.h>
#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks {

// 키가 key인 문서의 노드를 만든다. properties를 비우면 기본 속성이다. 문서에 더하는 것은 부르는
// 쪽이다.
//
// 사용 예:
//   auto node = MakeControlRigNode(catalog, ControlRigBranchNodeKey, id, {}, allocator);
//   if (!node) { return Result<void>::Failure(node.Error()); }
//   return graph.nodes.TryPushBack(Move(node.Value()));
//
// 오류: 등록되지 않은 종류 NotFound, 할당 실패.
ROCKS_CONTROLRIGTOOLS_API Result<nodegraph::GraphNode>
MakeControlRigNode(const ControlRigCatalog& catalog, StringView key, Guid id,
                   Span<const uint8> properties, Allocator& allocator) noexcept;

// node의 입력 pin에 값을 적는다. value는 WriteControlRigValueRecord가 만든 것이다. 적힌 값이 없는
// 핀에만 쓴다. 오류: 할당 실패.
ROCKS_CONTROLRIGTOOLS_API Result<void> AddControlRigPinValue(nodegraph::GraphNode& node, Name pin,
                                                             Span<const uint8> value) noexcept;

} // namespace rocks
