#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>

// 하위 그래프(Graph.Collapsed) 평탄화다(Docs/Design/MaterialSystem 6.12절 개정 56 — UE Composite는
// 표시 구조일 뿐 의미가 없다). 번역이 함수 펼치기 전에 주 그래프와 함수 그래프를 평탄하게 만든다.
namespace rocks::material {

// 평탄화가 번역 오류로 보고할 문서 문제다(번역이 노드 위치로 진단한다 — 조용히 넘기지 않는다).
enum class FlattenProblemKind : uint8 {
    None,
    // 접힌 노드가 비활성이다(NodeGraph가 허용하지 않는 상태 — Collapsed에는 AllowDisable이 없다).
    Disabled,
    // 경계 입력 하나에 간선이 둘 이상 들어온다(머티리얼 입력 핀은 간선 하나다).
    MultipleEdges,
    // 중첩이 문서 그래프 수를 넘는다(GI16이 순환을 막으므로 손상 문서다).
    TooDeep
};

struct FlattenProblem {
    FlattenProblemKind kind = FlattenProblemKind::None;
    // 문제의 접힌 노드다.
    Guid node{};
};

// 하위 그래프에서 옮긴 노드와 그 원래 그래프다(진단 위치 — 편집기가 하위 그래프 안 노드를 찾는다).
struct FlattenedNodeOwner {
    Guid node{};
    Guid graph{};
};

// main(document의 그래프)에 Graph.Collapsed 노드가 있으면 out에 평탄한 사본을 만들고 true다: 접힌
// 노드마다 ownerNode가 그 노드인 하위 그래프의 경계 아닌 노드를 붙이고(owners에 원래 그래프를
// 더한다) 경계(Graph.Input·Graph.Output)를 지나는 간선을 다시 잇는다(중첩도 같은 반복이 만난다).
// 연결 없는 경계 핀의 기본값(접힌 노드 입력·Graph.Output 입력의 inputDefaults)은 받는 쪽 입력의
// 기본값이 된다. 하위 그래프를 찾지 못한 접힌 노드는 그대로 둔다(번역이 모르는 노드로 진단한다).
// 비활성·간선 여럿·깊이 초과는 problem에 남기고 그 자리에서 멈춘다(false — out은 쓰다 만 것). 접힌
// 노드가 없으면 out을 쓰지 않고 false다. 오류: 할당 실패.
Result<bool> FlattenCollapsedGraphs(const nodegraph::GraphDocument& document,
                                    const nodegraph::Graph& main, NamePool& names,
                                    nodegraph::Graph& out, Array<FlattenedNodeOwner>& owners,
                                    FlattenProblem& problem) noexcept;

} // namespace rocks::material
