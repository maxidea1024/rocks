#pragma once

#include "ControlRigConversion.h"
#include "ControlRigGraphTrace.h"
#include "ControlRigGraphTypes.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <ControlRigTools/ControlRigFunctionConversion.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks {

class ControlRigCatalog;

// 접은 노드 하나를 함수로 바꾸는 명령을 만든다(BuildCollapsedToFunctionCommands). 한 번만 쓴다.
class ControlRigCollapsedToFunction {
public:
    // context는 graph의 노드가 놓인, 접히지 않은 그래프다. collapsed와 child는 접은 노드와 그
    // 그래프이고, input과 output은 child의 경계 노드다. 모두 참조이므로 만드는 동안만 쓴다.
    struct Source {
        const nodegraph::Graph& context;
        const nodegraph::Graph& graph;
        const nodegraph::GraphNode& collapsed;
        const nodegraph::Graph& child;
        const nodegraph::GraphNode& input;
        const nodegraph::GraphNode& output;
    };

    ControlRigCollapsedToFunction(const nodegraph::GraphReadView& view,
                                  const nodegraph::GraphDocumentLayout* layout,
                                  const ControlRigCatalog& catalog, const Source& source,
                                  nodegraph::GraphIdSource& ids,
                                  nodegraph::GraphCommandList& out) noexcept;

    Result<ControlRigConversionResult> Build(StringView name) noexcept;

private:
    // 접힌 그래프의 경계 하나가 될 함수의 핀이다.
    struct Pin {
        explicit Pin(Allocator& allocator) noexcept : preset(allocator), written(allocator) {
        }

        Name boundary;
        // 거짓이면 함수의 핀이 되지 않는다.
        bool isKept = false;
        // 바깥에서 값을 받는 입력인지다.
        bool hasOuter = false;
        nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
        // 함수 핀의 기본값의 Record다.
        Array<uint8> preset;
        // 부르는 노드나 끝의 노드에 적을 값의 Record다.
        Array<uint8> written;
        // 안의 실행 노드가 낸 값 그대로인 출력인지다.
        bool isExecuted = false;
        // 이름을 가져올 안의 핀이다.
        ControlRigGraphPin inner;
        Guid id;
        // 화면에 보이는 이름이다.
        Name name;
        // 함수 핀의 문서 이름이다.
        Name key;
    };

    // 거짓이면 바꿀 수 없다. 까닭은 result_에 있다.
    using Checked = Result<bool>;

    Checked Refuse(ControlRigConversionProblem problem, const ControlRigGraphPin& at) noexcept;
    Checked CheckContents() noexcept;
    Checked CheckNode(const nodegraph::Graph& graph, const nodegraph::GraphNode& node) noexcept;
    // 실행 노드 node를 도는 반복이 child 안에 있는지다. 어디에서도 닿지 않으면 참이다.
    Checked IsLoopInside(ControlRigGraphPin node) noexcept;
    Checked PlanExecution() noexcept;
    Checked PlanInputs() noexcept;
    Checked PlanInput(Name boundary) noexcept;
    // targets 가운데 from의 변수를 제자리에서 고치는 것이 있는지다.
    Result<bool> IsVariableChanged(const ControlRigGraphPin& from,
                                   Span<const ControlRigGraphPin> targets) noexcept;
    // 이어지지도 적히지도 않은 입력이다. 받는 핀들의 값이 모두 같으면 남긴다.
    Result<void> PlanPreset(Span<const ControlRigGraphPin> targets, Pin& pin) noexcept;
    Checked PlanOutputs() noexcept;
    Checked PlanOutput(Name boundary) noexcept;
    // 값을 주고받는 차례가 부르는 노드로도 지켜지는지 본다.
    Checked CheckOrder() noexcept;
    // 다시 이을 연결의 반대쪽 핀이 없어진 것인지 본다.
    Checked CheckNeighbors() noexcept;
    Checked CheckNeighbor(const nodegraph::Graph& graph, const nodegraph::GraphEdge& edge,
                          Guid moved) noexcept;
    // 문서에 적힌 핀의 타입이다. 모르는 타입이면 UnresolvedPinType이다.
    Result<nodegraph::PinTypeId> WrittenType(const ControlRigGraphPin& pin) noexcept;
    Result<void> NamePins(Array<Pin>& pins, StringView prefix) noexcept;

    Result<void> Write(StringView name) noexcept;
    Result<void> ChooseName(StringView name, StringBuilder<>& out) noexcept;
    Result<Array<Array<uint8>>> PinRecords(const Array<Pin>& pins) noexcept;
    Result<nodegraph::GraphNode> MakeInput(StringView name) noexcept;
    Result<nodegraph::GraphNode> MakeOutput() noexcept;
    Result<nodegraph::GraphNode> MakeCall(const nodegraph::GraphNode& input,
                                          const nodegraph::GraphNode& output) noexcept;
    Result<void> MoveContents(StringView title) noexcept;
    Result<void> ConnectInside() noexcept;
    Result<void> ConnectOutside() noexcept;
    Result<void> Connect(Guid graph, Guid from, Name fromPin, Guid to, Name toPin) noexcept;

    const Pin* FindPin(const Array<Pin>& pins, Name boundary) const noexcept;
    bool IsKept(const Array<Pin>& pins, Name boundary) const noexcept;
    // 경계 노드의 핀이 옮겨 갈 핀이다. 없어지는 것이면 비어 있다.
    Name InputPin(Name boundary) const noexcept;
    Name OutputPin(Name boundary) const noexcept;

    const nodegraph::GraphReadView& view_;
    const nodegraph::GraphDocumentLayout* const layout_;
    const ControlRigCatalog& catalog_;
    const Source source_;
    nodegraph::GraphIdSource& ids_;
    nodegraph::GraphCommandList& out_;
    Allocator& allocator_;
    // 접힌 그래프 안과 바깥에서 핀을 찾는다.
    ControlRigGraphTrace inside_;
    ControlRigGraphTrace outside_;
    ControlRigGraphTypes types_;
    ControlRigConversionResult result_;
    Array<Pin> inputs_;
    Array<Pin> outputs_;
    // 이어진 실행 경계다. 없으면 비어 있다.
    Name executeBoundary_;
    Name thenBoundary_;
    // 실행 줄의 끝이다. 실행 입력이 있을 때만 쓴다.
    ControlRigGraphPin end_;
    Name execute_;
    Name then_;
    Name body_;
    Guid input_;
    Guid output_;
};

} // namespace rocks
