#pragma once

#include <Core/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <GraphView/GraphNodePinValue.h>
#include <GraphView/GraphPinValueWriter.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeDescriptor.h>

// 입력 핀 하나의 값 편집기 내용을 읽는다. 노드 위의 칸(GraphNodeContentBuilder)과 Details의
// 칸(GraphPinValueField)이 함께 쓴다(Docs/Design/NodeGraph 11.4.22절).
namespace rocks::editor {

// 값을 읽을 노드다.
struct GraphPinValueSource {
    const nodegraph::GraphReadView& view;
    Guid graph;
    const nodegraph::GraphNode& node;
};

// 핀 하나의 지금 상태다. 값을 보일 수 없으면 value.info.kind가 None이다.
struct GraphPinValueShown {
    GraphNodePinValue value{};
    bool isConnected = false;
};

// 값을 보일 수 있는 핀인지다(입력, Data, 정책이 Hidden이 아님).
inline bool ShowsGraphPinValue(const nodegraph::PinDescriptor& pin) noexcept {
    return pin.direction == nodegraph::PinDirection::Input &&
           pin.kind == nodegraph::PinKind::Data &&
           pin.valuePolicy != nodegraph::PinValuePolicy::Hidden;
}

// 입력 핀의 저장 값 Record다(없으면 null).
const nodegraph::PropertyRecord* FindStoredGraphPinValue(const nodegraph::GraphNode& node,
                                                         Name pin) noexcept;

// 값 편집기 내용을 채운다(11.4.7절 GD-V51·GD-V52). descriptor가 null이면 고아 핀이다(type은
// lastType). stored가 null이면 저장 값이 없다. 서술 실패는 kind None과 error, 해석 실패는
// corrupt와 기본값이다 — 오류로 올리는 것은 할당 실패뿐이다.
Result<void> FillGraphPinValue(const GraphPinValueSource& source,
                               const nodegraph::GraphSchema& schema, Allocator& allocator,
                               const nodegraph::PinDescriptor* descriptor, Name key,
                               nodegraph::PinTypeId type, const nodegraph::PropertyRecord* stored,
                               bool editable, GraphNodePinValue& out) noexcept;

// place의 지금 값과 이어졌는지다. 노드나 핀이 없으면 값이 없는 상태다. 오류는 할당 실패다.
Result<void> ReadGraphPinValue(Allocator& allocator, const nodegraph::GraphReadView& view,
                               const GraphPinValuePlace& place, bool readOnly,
                               GraphPinValueShown& out) noexcept;

} // namespace rocks::editor
