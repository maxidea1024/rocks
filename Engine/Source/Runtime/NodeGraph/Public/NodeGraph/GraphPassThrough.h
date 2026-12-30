#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeDescriptor.h>

// Delete and Reconnect의 통과 핀 기본 규칙이다(Docs/Design/NodeGraph 11.4.8절 GD-V73 — UE
// FBlueprintEditor::ReconnectExecPins의 Knot·Exec/then 한 쌍). GraphSchema::FindPassThroughPins의
// 기본 구현이 부르고, schema가 없는 도메인도 이 함수를 쓴다.
namespace rocks::nodegraph {

// node가 지워질 때 들어오는 연결과 나가는 연결을 이을 핀 한 쌍을 찾는다. 재경유(Graph.Reroute)면
// 그 입력·출력 핀, 그 밖은 현재 핀 가운데 Flow 입력이 정확히 하나이고 Flow 출력이 정확히 하나면 그
// 둘이다. Flow 핀이 여럿이거나 없으면, 종류가 등록되지 않은 자리 노드(핀을 모른다)면 없음이다.
//
// 사용 예:
//   PassThroughPair pins;
//   auto found = DefaultPassThroughPins(view, *graph, *node, scratch, pins);
//   if (found && found.Value()) { /* pins.input → pins.output */ }
//
// 인자: scratch는 핀 목록 임시 할당이다(반환 전에 놓는다). 반환: 있으면 true와 out, 없으면
// false(out은 그대로). 오류: 핀 수집의 NotFound 밖 오류(할당·동적 핀 함수 실패).
ROCKS_NODEGRAPH_API Result<bool> DefaultPassThroughPins(const GraphReadView& view,
                                                        const Graph& graph, const GraphNode& node,
                                                        Allocator& scratch,
                                                        PassThroughPair& out) noexcept;

} // namespace rocks::nodegraph
