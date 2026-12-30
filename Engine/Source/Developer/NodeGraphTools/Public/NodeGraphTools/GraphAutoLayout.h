#pragma once

#include <NodeGraphTools/GraphArrange.h>

// 노드 자동 배치 계산이다(Docs/Design/NodeGraph 11.4.9절 GD-V85 — UE 5.8에는 없다). 연결 흐름을
// 따라 노드를 층(열)으로 나눠 왼쪽(입력 쪽)에서 오른쪽(출력 쪽)으로 놓는다. 출력 연결이 없는
// 노드(머티리얼 결과 노드 등)가 오른쪽 끝 층이다. 문서를 모르는 순수 함수이고, 같은 입력이면 같은
// 출력이다(입력 순서와 무관).
//
// 사용 예(캔버스가 선택 노드를 다시 놓는다):
//   Array<ArrangedPosition> placed(allocator);
//   if (auto laid = ComputeAutoLayout(nodes.View(), links.View(), {}, allocator, placed); laid) {
//       /* placed마다 SetLayout, 하나의 Execute */
//   }
//
// 오류: GraphArrange.h 공통 오류와 같다. 옵션 값이 0 이하이거나 비유한이면 InvalidArgument다.
namespace rocks::nodegraph {

// 층(열) 사이 가로 간격이다(그래프 단위 — snap 격자 16의 6배).
inline constexpr float AutoLayoutLayerSpacing = 96.0f;
// 한 층 안 노드 사이 세로 간격이다(snap 격자의 2배).
inline constexpr float AutoLayoutNodeSpacing = 32.0f;
// 연결 요소(서로 이어지지 않은 노드 묶음) 사이 세로 간격이다(snap 격자의 4배).
inline constexpr float AutoLayoutComponentSpacing = 64.0f;
// 결과 위치를 맞추는 격자다(UE 노드 drag snap 기본 GridSnapSize).
inline constexpr float AutoLayoutSnap = 16.0f;

struct AutoLayoutOptions {
    float layerSpacing = AutoLayoutLayerSpacing;
    float nodeSpacing = AutoLayoutNodeSpacing;
    float componentSpacing = AutoLayoutComponentSpacing;
    float snap = AutoLayoutSnap;
};

// 노드를 다시 놓는다.
//
// - 연결 요소마다 따로 놓고, 요소는 원래 위쪽(최소 y, 최소 x, 가장 작은 id) 순으로 세로로 쌓는다.
// - 순환은 깊이 우선 back edge를 빼서 끊는다(loop 연결은 층·높이 계산에 쓰지 않는다).
// - 층 0은 출력 연결이 없는 노드다. 나머지는 1 + 출력 상대 층의 최댓값이다.
// - 층 1부터 노드마다 바라는 위쪽은 출력 연결마다 (상대 위쪽 + 상대 핀 높이 − 내 핀 높이)의
//   평균이다. 층 안 순서는 상대 핀 절대 y의 평균 순이고, 그 순서로 겹침 없이 바라는 자리에 가장
//   가깝게 놓는다.
// - 간격과 노드 크기는 options.snap 배수로 올려 쓴다(상대 위치가 모두 snap 배수 — 두 번 걸어도
//   같은 결과).
// - 결과 경계 상자 왼쪽 위는 입력 경계 상자 왼쪽 위를 snap에 반올림한 자리다.
//
// 인자: links의 두 끝은 nodes에 있어야 한다. 한 노드 안 연결은 무시한다. out은 모든 노드를 노드
// 입력 순서로 담는다(먼저 비운다). 노드가 없으면 out도 비고 성공이다.
ROCKS_NODEGRAPHTOOLS_API Result<void> ComputeAutoLayout(Span<const ArrangeNode> nodes,
                                                        Span<const ArrangeLink> links,
                                                        const AutoLayoutOptions& options,
                                                        Allocator& allocator,
                                                        Array<ArrangedPosition>& out) noexcept;

} // namespace rocks::nodegraph
