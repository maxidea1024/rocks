#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::nodegraph {

class GraphReadView;
struct Graph;
struct GraphNode;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 핀 하나가 갖는 안쪽 핀의 상한이다(벡터의 성분 R·G·B·A).
inline constexpr uint32 MaxGraphInnerPins = 4;

// 노드의 안쪽 핀 하나다.
struct GraphInnerPinRef {
    Name pin;
    nodegraph::PinDirection direction = nodegraph::PinDirection::Input;
    uint8 component = 0;

    bool operator==(const GraphInnerPinRef&) const noexcept = default;
};

// 핀 하나의 안쪽 핀들이다. values는 연결이 없을 때 쓰는 값이다.
struct GraphInnerPinRow {
    Name pin;
    nodegraph::PinDirection direction = nodegraph::PinDirection::Input;
    uint32 count = 0;
    float values[MaxGraphInnerPins] = {0.0f, 0.0f, 0.0f, 0.0f};
};

// 입력 성분에서 출력 성분으로 가는 노드 안의 연결이다.
struct GraphInnerLink {
    Name input;
    uint8 inputComponent = 0;
    Name output;
    uint8 outputComponent = 0;

    bool operator==(const GraphInnerLink&) const noexcept = default;

    bool Touches(const GraphInnerPinRef& pin) const noexcept {
        return pin.direction == nodegraph::PinDirection::Input
                   ? pin.pin == input && pin.component == inputComponent
                   : pin.pin == output && pin.component == outputComponent;
    }
};

struct GraphInnerPinSet {
    explicit GraphInnerPinSet(Allocator& allocator) noexcept : rows(allocator), links(allocator) {
    }

    Array<GraphInnerPinRow> rows;
    Array<GraphInnerLink> links;
};

// 노드 안에서 입력의 성분을 출력의 성분에 잇는 편집기 처리기다(Docs/Design/NodeGraph 11.4.19절 —
// UE SConvertInnerPin). GraphCanvas::SetNodeInnerPins가 건다. 캔버스는 핀마다 성분 수만큼 작은 핀을
// 그리고, 끌어 잇기, Alt+클릭과 메뉴로 끊기, 값 칸을 맡는다. 처리기는 무엇이 있는지 답하고 문서를
// 고친다. 출력 성분 하나에는 연결이 하나다. 소유 스레드에서 불린다.
//
// 사용 예:
//   canvas->SetNodeInnerPins(innerPins);
//   ...
//   canvas->SetNodeInnerPins({});   // 처리기가 쓰는 재료보다 먼저
class GraphNodeInnerPins {
public:
    virtual ~GraphNodeInnerPins() noexcept = default;

    // node에 안쪽 핀이 있을 수 있는지다. 거짓이면 ReadInnerPins를 묻지 않는다.
    virtual bool HasInnerPins(const nodegraph::GraphNode& node) const noexcept = 0;

    // graph에 있는 node의 안쪽 핀과 연결을 out에 더한다. 지금 핀 목록에 없는 핀은 무시한다. 부르는
    // 동안 문서를 고치지 않는다. 실패하면 캔버스가 Warning을 남기고 안쪽 핀 없이 그린다.
    virtual Result<void> ReadInnerPins(const nodegraph::GraphReadView& view,
                                       const nodegraph::Graph& graph,
                                       const nodegraph::GraphNode& node,
                                       GraphInnerPinSet& out) const noexcept = 0;

    // link를 잇는다. 같은 출력 성분의 앞 연결은 사라진다.
    virtual void Connect(Guid node, const GraphInnerLink& link) noexcept = 0;

    // pin에 닿은 연결을 모두 끊는다.
    virtual void Break(Guid node, const GraphInnerPinRef& pin) noexcept = 0;

    // pin의 값을 바꾼다. 받지 않으면 거짓이고, 값 칸은 앞 값으로 돌아간다.
    virtual bool SetValue(Guid node, const GraphInnerPinRef& pin, float value) noexcept = 0;
};

} // namespace rocks::editor
