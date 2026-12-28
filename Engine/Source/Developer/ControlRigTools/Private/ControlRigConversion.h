#pragma once

#include "ControlRigGraphTrace.h"

#include <Base/Guid.h>
#include <ControlRigTools/ControlRigFunctionConversion.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeDescriptor.h>

// 접은 그래프와 함수를 서로 바꾸는 명령들이 함께 쓰는 것이다.
namespace rocks {

class ControlRigCatalog;

// scope와 그 안의 접힌 그래프를 모두 out의 끝에 더한다. 첫째가 scope다. 오류: 할당 실패.
Result<void> CollectControlRigGraphs(const nodegraph::GraphReadView& view,
                                     const nodegraph::Graph& scope,
                                     Array<const nodegraph::Graph*>& out) noexcept;

// 노드의 핀에 적은 값의 Record다. 없으면 비어 있다.
Span<const uint8> FindControlRigPinValue(const nodegraph::GraphNode& node, Name pin) noexcept;

// 이어지지 않은 입력 핀이 갖는 값의 Record다. 적은 값이거나 타입이 type일 때의 기본값이다. 성분의
// 핀이거나 핀을 알 수 없으면 비어 있다. 오류: 할당 실패.
Result<Array<uint8>> ControlRigPinValueOf(const ControlRigCatalog& catalog,
                                          const nodegraph::GraphNode& node, Name pin,
                                          nodegraph::PinTypeId type, Allocator& allocator) noexcept;

// 변수 노드가 쓰는 변수다. 글은 노드의 속성을 가리킨다.
struct ControlRigVariableUse {
    // 변수 노드가 아니거나 읽을 수 없으면 비어 있다.
    StringView name;
    bool isLocal = false;

    // 오류: 할당 실패.
    static Result<ControlRigVariableUse> Read(const ControlRigCatalog& catalog,
                                              const nodegraph::GraphNode& node,
                                              Allocator& allocator) noexcept;
};

// 배치에서 그래프와 노드를 찾는다. 없으면 nullptr이다.
const nodegraph::GraphLayout*
FindControlRigGraphLayout(const nodegraph::GraphDocumentLayout* layout, Guid graph) noexcept;
const nodegraph::NodeLayout* FindControlRigNodeLayout(const nodegraph::GraphLayout* layout,
                                                      Guid node) noexcept;

// node를 옛 노드의 배치 그대로 graph에 넣는다. placed가 없으면 원점이다. 오류: 할당 실패.
Result<void> InsertControlRigNode(Guid graph, const nodegraph::GraphNode& node,
                                  const nodegraph::NodeLayout* placed,
                                  nodegraph::GraphCommandList& out) noexcept;

inline ControlRigConversionResult ControlRigConversionFailure(ControlRigConversionProblem problem,
                                                              Guid graph, Guid node,
                                                              Name pin = Name()) noexcept {
    ControlRigConversionResult result;
    result.problem = problem;
    result.at = {Guid{}, graph, node, pin};
    return result;
}

} // namespace rocks
