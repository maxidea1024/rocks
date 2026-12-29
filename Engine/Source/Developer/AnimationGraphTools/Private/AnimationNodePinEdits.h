#pragma once

#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraph/AnimationPinType.h>
#include <AnimationGraphTools/AnimationGraphNodeEdits.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <NodeGraph/GraphDocument.h>

// 노드의 핀을 고치는 함수들이 함께 쓰는 읽기다(Docs/Design/AnimationGraph 24.8.1절).
namespace rocks::animation_graph_node_edits {

using nodegraph::Graph;
using nodegraph::GraphEdge;
using nodegraph::GraphNode;

// 문서에서 찾은 노드다.
struct Located {
    const Graph* graph = nullptr;
    const GraphNode* node = nullptr;
    const AnimationNodeType* type = nullptr;
};

// 간선과 견줄 수 있게 이름으로 바꾼 핀이다.
struct NamedPin {
    Name key;
    AnimationPinType type = AnimationPinType::Float;
    bool isInput = true;
};

// 오류: 그래프나 노드가 없거나 모르는 종류임 NotFound.
Result<Located> Locate(const AnimationGraphNodeContext& context,
                       const AnimationGraphMemberNode& place) noexcept;

// type 노드가 properties일 때의 핀을 out 끝에 더한다. 고정 핀이 앞이고 속성에서 나온 핀이 뒤다.
//
// 오류: 속성을 읽을 수 없음, 이름과 할당의 오류.
Result<void> CollectPins(const AnimationGraphNodeContext& context, const AnimationNodeType& type,
                         Span<const uint8> properties, Array<NamedPin>& out) noexcept;

// 키가 key인 핀이다. 없으면 nullptr이다.
const NamedPin* FindPin(Span<const NamedPin> pins, Name key) noexcept;

// pins에 같은 키, 방향, 타입의 핀이 있는지다.
bool HasSamePin(Span<const NamedPin> pins, const NamedPin& pin) noexcept;

// edge가 node의 이 핀에 닿는지다.
bool Touches(const GraphEdge& edge, Guid node, Name key, bool isInput) noexcept;

// 핀에 적힌 값이다. 없으면 nullptr이다.
const nodegraph::PinValueEntry* FindValue(const GraphNode& node, Name key) noexcept;

} // namespace rocks::animation_graph_node_edits
