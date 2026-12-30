#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Base/Guid.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>

// 노드 정렬·분배·쌓기·곧게 펴기 계산이다(Docs/Design/NodeGraph 11.4.9절 GD-V82·GD-V83 — UE
// FAlignmentHelper·DistributeNodes·StackNodes·FConnectionAligner). 문서를 모르는 순수 함수다.
// 호출자(그래프 캔버스)가 측정한 노드 위치·크기와 핀 높이를 넣고, 바뀐 위치를 SetLayout 명령으로
// 실행한다.
//
// 사용 예(선택 노드 위쪽 맞춤):
//   Array<ArrangedPosition> moved(allocator);
//   if (auto aligned = AlignNodes(nodes.View(), GraphAlignment::Top, {}, allocator, moved);
//       aligned && !moved.IsEmpty()) { /* moved마다 SetLayout */ }
//
// 공통 오류: 같은 노드 id 둘, 비유한 위치, 비유한이거나 음수인 크기는 InvalidArgument다. 연결 끝이
// 노드 목록에 없거나 핀 높이가 비유한이면 InvalidArgument다. 할당 실패는 OutOfMemory다. 실패하면
// out은 비어 있다.
namespace rocks::nodegraph {

// 배치 입력 노드 하나다(그래프 좌표 — 위치는 왼쪽 위).
struct ArrangeNode {
    Guid node;
    Vec2 position;
    Vec2 size;
};

// 배치 입력 연결 하나다. 핀 높이는 노드 위쪽에서 연결선 끝점까지의 y 거리다.
struct ArrangeLink {
    // 출력 핀 쪽 노드다.
    Guid fromNode;
    float fromPinY = 0.0f;
    // 입력 핀 쪽 노드다.
    Guid toNode;
    float toPinY = 0.0f;
};

// 계산 결과 위치 하나다.
struct ArrangedPosition {
    Guid node;
    Vec2 position;
};

// 정렬 기준이다(UE AlignNodesTop…AlignNodesRight).
enum class GraphAlignment : uint8 {
    Top,
    Middle,
    Bottom,
    Left,
    Center,
    Right
};

// 분배·쌓기 축이다.
enum class GraphAxis : uint8 {
    Horizontal,
    Vertical
};

// 노드를 한 축에 맞춘다(UE FAlignmentHelper). 노드마다 비교값은 축 위치 + offset(Top·Left 0,
// Middle·Center 크기의 절반, Bottom·Right 크기)이다. 목표는 cardinal 노드의 비교값, 없으면
// Top·Left는 최솟값, Bottom·Right는 최댓값, Middle·Center는 평균이다. 노드가 둘 미만이면 아무것도
// 바꾸지 않는다.
//
// 인자: cardinal은 메뉴를 연 노드다(nodes에 없으면 InvalidArgument). out은 위치가 바뀐 노드만 노드
// 입력 순서로 담는다(먼저 비운다).
ROCKS_NODEGRAPHTOOLS_API Result<void> AlignNodes(Span<const ArrangeNode> nodes,
                                                 GraphAlignment alignment, Optional<Guid> cardinal,
                                                 Allocator& allocator,
                                                 Array<ArrangedPosition>& out) noexcept;

// 노드를 고른 간격으로 분배한다(UE DistributeNodes). 가운데 위치 순(같으면 노드 id 순 GuidLess)으로
// 줄 세워 처음과 마지막을 고정하고, 가운데 노드를 첫 노드 끝 + 간격부터 차례로 놓는다. 간격 =
// (마지막 시작 − 첫 끝 − 가운데 크기 합) / (노드 수 − 1)이고 음수일 수 있다. 노드가 셋 미만이면
// 아무것도 바꾸지 않는다.
ROCKS_NODEGRAPHTOOLS_API Result<void> DistributeNodes(Span<const ArrangeNode> nodes, GraphAxis axis,
                                                      Allocator& allocator,
                                                      Array<ArrangedPosition>& out) noexcept;

// 노드를 붙여 쌓는다(UE StackNodes). 축 위치 순(같으면 노드 id 순)으로 첫 노드 위치부터 끝 +
// padding 으로 놓고, 다른 축은 첫 노드에 맞춘다. 노드가 둘 미만이면 아무것도 바꾸지 않는다.
//
// 인자: padding은 0 이상 유한이다(아니면 InvalidArgument). UE는 snap 격자, 가로는 그 두 배다.
ROCKS_NODEGRAPHTOOLS_API Result<void> StackNodes(Span<const ArrangeNode> nodes, GraphAxis axis,
                                                 float padding, Allocator& allocator,
                                                 Array<ArrangedPosition>& out) noexcept;

// 연결을 곧게 편다(UE FConnectionAligner). 노드 순위는 연결 상대마다 "상대에서 1:1 연결만 따라간
// 가장 긴 사슬 + 1"의 합이다. 순위가 높은 노드(같으면 노드 id 순)부터 출력 방향, 그다음 입력
// 방향으로 상대를 옮긴다. 상대마다 핀 쌍 (내 핀 y − 상대 핀 y) 평균만큼 상대 y를 옮기고, 옮긴
// 상대에서 같은 방향으로 이어 간다. 방문한 노드는 다시 옮기지 않는다. x는 바꾸지 않는다.
//
// 인자: links의 두 끝은 nodes에 있어야 한다. 한 노드 안 연결(fromNode == toNode)은 무시한다.
// anchor가 비면 연결마다 두 끝에서 한 번씩 정의한다(선택 노드 사이 연결 — UE
// SGraphPanel::StraightenConnections()). anchor가 있으면 모든 연결이 anchor를 한 끝으로 가져야 하고
// (아니면 InvalidArgument) anchor 쪽에서만 정의한다 — anchor는 그대로, 상대만 움직인다(UE 핀 메뉴·
// 마우스 아래 핀). out은 위치가 바뀐 노드만 노드 입력 순서로 담는다.
ROCKS_NODEGRAPHTOOLS_API Result<void> StraightenConnections(Span<const ArrangeNode> nodes,
                                                            Span<const ArrangeLink> links,
                                                            Optional<Guid> anchor,
                                                            Allocator& allocator,
                                                            Array<ArrangedPosition>& out) noexcept;

} // namespace rocks::nodegraph
