#pragma once

#include "ControlRigGraphTrace.h"

#include <Base/Guid.h>
#include <ControlRigTools/ControlRigFunctionConversion.h>
#include <ControlRigTools/ControlRigFunctionNodes.h>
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
class ControlRigFunctionSource;

// scope와 그 안의 접힌 그래프를 모두 out의 끝에 더한다. 첫째가 scope다. 오류: 할당 실패.
Result<void> CollectControlRigGraphs(const nodegraph::GraphReadView& view,
                                     const nodegraph::Graph& scope,
                                     Array<const nodegraph::Graph*>& out) noexcept;

// 노드의 핀에 적은 값의 Record다. 없으면 비어 있다.
Span<const uint8> FindControlRigPinValue(const nodegraph::GraphNode& node, Name pin) noexcept;

// 값을 주는 출력 from을 target에 바로 이으면 target의 노드가 변수를 제자리에서 고치는지다: from이
// 변수를 읽는 노드이고 target이 InOut 핀이다. 오류: 할당 실패.
Result<bool> ChangesControlRigVariable(const ControlRigCatalog& catalog,
                                       const ControlRigGraphPin& from,
                                       const ControlRigGraphPin& target,
                                       Allocator& allocator) noexcept;

// graph의 연결 edge에서 moved의 반대쪽 핀이 없어진 핀이면 그것이다. 아니면 비어 있다. 그런 핀은
// 연결을 끊으면 함께 없어지므로 다시 이을 수 없다.
ControlRigGraphPin FindControlRigOrphan(const nodegraph::GraphReadView& view,
                                        const nodegraph::Graph& graph,
                                        const nodegraph::GraphEdge& edge, Guid moved) noexcept;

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

// 부르는 노드와 그것이 부르는 함수다. 문서들을 가리킨다.
struct ControlRigCalledFunction {
    const nodegraph::Graph* graph = nullptr;
    const nodegraph::GraphNode* call = nullptr;
    // 함수가 든 rig다. 부르는 문서의 함수면 비어 있다.
    Guid rig;
    // 함수를 찾지 못하면 nullptr이고 nodes는 isValid가 아니다.
    const nodegraph::GraphDocument* document = nullptr;
    ControlRigFunctionNodes nodes;

    // self는 view의 문서가 든 rig다. 오류: 없는 그래프나 부르는 노드가 아님 NotFound, 할당 실패.
    static Result<ControlRigCalledFunction> Find(const nodegraph::GraphReadView& view,
                                                 const ControlRigCatalog& catalog, Guid self,
                                                 const ControlRigFunctionSource* functions,
                                                 Guid graph, Guid call,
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
