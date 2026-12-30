#pragma once

#include "ControlRigFunctionRebase.h"
#include "ControlRigGraphCopy.h"
#include "ControlRigGraphTrace.h"

#include <ControlRigTools/ControlRigFunctionPinRecord.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <ControlRigTools/ControlRigFunctionConversion.h>
#include <ControlRigTools/ControlRigFunctionNodes.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks {

class ControlRigCatalog;

// 부르는 노드 하나를 접은 그래프로 바꾸는 명령을 만든다(BuildFunctionToCollapsedCommands). 한 번만
// 쓴다.
class ControlRigFunctionToCollapsed {
public:
    // 모두 참조이므로 만드는 동안만 쓴다.
    struct Source {
        // 부르는 노드가 있는 문서와 그 배치다.
        const nodegraph::GraphReadView& view;
        const nodegraph::GraphDocumentLayout* layout;
        const nodegraph::Graph& graph;
        // graph가 놓인, 접히지 않은 그래프다.
        const nodegraph::Graph& context;
        const nodegraph::GraphNode& call;
        // 함수가 든 문서와 그 배치다. 부르는 문서와 같을 수 있다.
        const nodegraph::GraphReadView& functionView;
        const nodegraph::GraphDocumentLayout* functionLayout;
        const ControlRigFunctionNodes& function;
    };

    // self는 부르는 문서의 rig이고 asset은 함수가 든 rig다.
    ControlRigFunctionToCollapsed(const ControlRigCatalog& catalog, const Source& source, Guid self,
                                  Guid asset, nodegraph::GraphIdSource& ids,
                                  nodegraph::GraphCommandList& out) noexcept;

    Result<ControlRigConversionResult> Build() noexcept;

private:
    // 함수의 핀 하나가 될 경계다. 핀의 성분에 이은 것이 있으면 그 자리에 Constant 노드를 둔다.
    struct Pin {
        explicit Pin(Allocator& allocator) noexcept : value(allocator) {
        }

        ControlRigFunctionPinRecord record;
        nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
        // 함수 핀의 문서 이름과 경계의 이름이다.
        Name key;
        Name boundary;
        // 이어지지 않았을 때의 값의 Record다.
        Array<uint8> value;
        // 접은 그래프의 안과 바깥에 두는 Constant다. 없으면 비어 있다.
        Guid inside;
        Guid outside;
        bool isInsideConnected = false;
        bool isOutsideConnected = false;
        // 함수 안의 실행 노드가 낸 값 그대로인 출력인지다.
        bool isExecuted = false;
    };

    // 함수 핀의 이름이 가리키는 핀이다.
    struct PinUse {
        Pin* pin = nullptr;
        // Constant 노드에서 같은 성분의 핀이다. 핀 전체면 비어 있다.
        Name part;
    };

    using Checked = Result<bool>;

    Checked Refuse(ControlRigConversionProblem problem, const ControlRigGraphPin& at,
                   Guid asset) noexcept;
    Checked CheckContents() noexcept;
    Checked CheckExecution() noexcept;
    Checked ReadPins() noexcept;
    Checked ReadPins(const nodegraph::GraphNode& node, StringView field, Array<Pin>& out) noexcept;
    Result<void> ReadCallValues() noexcept;
    Result<void> ReadValue(const nodegraph::GraphNode& node, Array<uint8>& preset,
                           Pin& pin) noexcept;
    Result<void> NameBoundaries() noexcept;
    Checked CheckCall() noexcept;
    // 바깥에서 출력을 읽는 차례를 본다.
    Checked CheckOrder() noexcept;
    Result<void> FindParts() noexcept;
    // 함수의 입력과 출력은 변수의 사본이지만 접은 그래프를 지나면 변수를 고친다. 그런 핀은
    // Constant를 거친다.
    Result<void> SeparateVariables() noexcept;
    // targets 가운데 from의 변수를 고치는 것이 있으면 constant에 id를 준다. 있던 것은 둔다.
    Result<void> Separate(const ControlRigGraphPin& from, Span<const ControlRigGraphPin> targets,
                          Guid& constant) noexcept;

    // side는 Constant 노드에서 성분을 찾을 핀이다("Value"나 "Result").
    Result<PinUse> Find(Array<Pin>& pins, Name key, StringView side) noexcept;
    Result<void> MarkPart(Array<Pin>& pins, Name key, bool isInside) noexcept;
    // 이은 핀 to가 실제로 값을 받는지다. 재경유나 경계의 끝에 아무것도 없으면 컴파일은 핀에 적은
    // 값을 쓴다.
    bool HasSource(const ControlRigGraphTrace& trace, const ControlRigGraphPin& to) const noexcept;
    bool HasInnerSource(const nodegraph::GraphEdge& edge) const noexcept;
    bool HasOuterSource(const nodegraph::GraphEdge& edge) const noexcept;

    Result<void> Write() noexcept;
    Result<Array<nodegraph::GraphBoundaryPin>> Boundary(const Array<Pin>& pins,
                                                        bool isInput) noexcept;
    Result<nodegraph::GraphBoundaryPin> BoundaryPin(Name key, nodegraph::PinTypeId type) noexcept;
    // 경계 노드나 접은 노드다. pins에서 이어지지 않은 것의 값을 적는다.
    Result<nodegraph::GraphNode> MakeBoundaryNode(Name type, Guid id, const Array<Pin>& pins,
                                                  bool isInside) noexcept;
    Result<void> AddConstants(const Array<Pin>& pins, bool isInside, bool holdsValue,
                              Vec2 position) noexcept;
    Result<void> ConnectInside() noexcept;
    Result<void> ConnectOutside() noexcept;
    // Constant와 경계 사이의 연결이다.
    Result<void> ConnectConstants() noexcept;
    Result<void> Connect(Guid graph, Guid from, Name fromPin, Guid to, Name toPin) noexcept;

    const ControlRigCatalog& catalog_;
    const Source source_;
    nodegraph::GraphIdSource& ids_;
    nodegraph::GraphCommandList& out_;
    Allocator& allocator_;
    // 함수가 든 rig다.
    const Guid rig_;
    ControlRigFunctionRebase rebase_;
    ControlRigGraphCopy copy_;
    // 함수 안과 부르는 노드의 둘레에서 핀을 찾는다.
    ControlRigGraphTrace trace_;
    ControlRigGraphTrace outside_;
    ControlRigConversionResult result_;
    // 속성을 함수의 지금 것으로 맞춘 부르는 노드다.
    nodegraph::GraphNode call_;
    Array<Pin> inputs_;
    Array<Pin> outputs_;
    // 실행 줄의 끝이다. Pure면 비어 있다.
    ControlRigGraphPin end_;
    bool isPure_ = false;
    // 실행 줄이 Function Output에서 끝나는지다.
    bool endsAtOutput_ = false;
    Name execute_;
    Name then_;
    Name value_;
    Name constantResult_;
    Name executeBoundary_;
    Name thenBoundary_;
    Guid input_;
    Guid output_;
};

} // namespace rocks
