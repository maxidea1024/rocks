#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>

// Delete and Reconnect 명령 목록 계산이다(Docs/Design/NodeGraph 11.4.8절 GD-V74 — UE
// FBlueprintEditor::ReconnectExecPins). 지울 노드를 지나던 연결의 바깥 끝끼리 다시 잇는 명령을
// 지우기와 같은 목록 하나(undo 1개)로 만든다. 명령 실행은 호출자가 한다.
//
// 사용 예:
//   GraphReconnectResult result(allocator);
//   auto built = BuildDeleteAndReconnectCommands(document, layout, registry, graph, nodes,
//                                                allocator, result);
//   if (built) { model.Execute(result.commands, title); }
namespace rocks::nodegraph {

// 다시 잇지 못한 쌍의 진단 코드다(GraphDiagnostic::code, 심각도 Info — 정상 결과다).
enum class GraphReconnectCode : uint32 {
    // schema 판정이 Make가 아니다(타입·도메인 거부, 입력 간선 한도 — ConnectDenied·EdgeLimit).
    NotMake = 1,
    // 재경유 사슬에 순환이 생긴다(GI10 RerouteCycle).
    WouldCycle,
    // 끝 핀이 현재 핀이 아니다(고아 핀·핀 없음·방향, 끝 노드가 자리 노드 — 종류·버전을 모른다.
    // RemoveNodes가 값 없는 고아 핀을 지운다).
    MissingPin,
    // 그래프 간선 수가 상한에 이르렀다(앞 끝 m개 × 뒤 끝 n개는 지운 간선 m+n개보다 많을 수 있다).
    GraphFull
};

struct ROCKS_NODEGRAPHTOOLS_API GraphReconnectResult {
    explicit GraphReconnectResult(Allocator& allocator) noexcept
        : commands(allocator), diagnostics(allocator) {
    }

    // RemoveNodes 하나 뒤에 이을 수 있는 쌍마다 Connect(requireMake) 하나다.
    GraphCommandList commands;
    // 다시 잇지 못한 쌍마다 하나다. node·pin은 아래쪽 끝(입력 핀)이고 메시지에 위쪽 끝(핀·노드)이
    // 있다.
    GraphDiagnosticList diagnostics;
};

// document의 graph에서 nodes를 지우고 그 노드를 지나던 연결을 다시 잇는 명령 목록을 out에 만든다
// (out을 먼저 비운다). 쌍 (u, d)는 u가 지울 집합 S 밖 노드의 출력 핀, d가 S 밖 노드의 입력 핀이고
// 그 사이 경로가 S 안 통과 핀 노드(GraphSchema::FindPassThroughPins — schema가 없으면
// DefaultPassThroughPins)의 통과 입력 → 통과 출력만 지나는 것이다. 쌍 순서는 S의 그래프 순서 → 위쪽
// 끝(입력 간선 순서, 깊이 우선) → 아래쪽 끝(출력 간선 순서)이고 같은 쌍은 한 번이다.
//
// 이을지는 문서 사본의 시험 실행으로 정한다(지운 뒤 상태, 앞에서 이은 간선 포함 — schema 판정
// Make만). 원래 document·layout·registry는 읽기만 한다. 같은 입력이면 같은 명령 목록이다.
//
// 인자: nodes는 호출자가 CanDelete로 거른 노드다. allocator는 결과와 임시 할당(사본 포함)에 쓴다.
// 오류: 그래프·노드가 없으면 NotFound, 시험 실행의 RemoveNodes 실패(지울 수 없는 노드·중복 id —
// 쌍이 없어도 검사한다)는 InvalidArgument, schema hook이 None 핀을 준 통과 쌍과 예상 밖 Connect
// 실패(위 진단 코드 밖 사유)는 InvalidArgument(사유를 Warning으로 남긴다), 할당·핀 수집 실패는 그
// 오류다.
ROCKS_NODEGRAPHTOOLS_API Result<void>
BuildDeleteAndReconnectCommands(const GraphDocument& document, const GraphDocumentLayout& layout,
                                const NodeTypeRegistry& registry, Guid graph,
                                Span<const Guid> nodes, Allocator& allocator,
                                GraphReconnectResult& out) noexcept;

} // namespace rocks::nodegraph
