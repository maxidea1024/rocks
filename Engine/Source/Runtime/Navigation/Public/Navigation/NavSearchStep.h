#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <World/Navigation/NavPolyRef.h>

namespace rocks {

// 경로 탐색 node 하나다(Docs/Design/Navigation 10.3.1절 — UE FRecastDebugPathfindingNode). tile
// 경계의 다각형은 들어온 쪽마다 node가 따로 있다.
struct NavSearchNode {
    NavPolyRef poly = InvalidNavPolyRef;
    // 부모의 NavSearchStep::nodes 번호다. 시작 node는 −1이다.
    int32 parent = -1;
    // 이 다각형에 들어온 자리다. 시작 node는 투영한 시작점이다.
    Vec3d position;
    // 시작부터 이 node까지의 비용이다.
    double cost = 0.0;
    // cost에 끝까지의 heuristic을 더한 값이다. 탐색은 이 값이 작은 node부터 꺼낸다.
    double totalCost = 0.0;
    // 다각형의 꼭짓점은 NavSearchStep::vertices의 이 자리부터다. off-mesh link는 두 끝점이다.
    uint32 firstVertex = 0;
    uint32 vertexCount = 0;
    // 열린 집합이다. 아니면 닫힌 집합이다.
    bool open = false;
    // 가장 좋은 node에서 시작까지의 길 위다.
    bool bestPath = false;
    // 앞 단계에 없었거나 값이 바뀌었다.
    bool changed = false;
    // off-mesh link 다각형이다.
    bool link = false;
};

// 경로 탐색의 한 단계다(UE FRecastDebugPathfindingData). NavMesh::InspectSearch가 채운다. 위치는
// 월드 좌표(cm)다.
//
// 사용 예(다섯째 단계에서 열린 다각형):
//   NavSearchStep found(allocator);
//   if (navMesh.InspectSearch(query, 4, found)) {
//       for (const NavSearchNode& node : found.nodes) {
//           if (node.open) { Draw(found.VerticesOf(node)); }
//       }
//   }
struct NavSearchStep {
    explicit NavSearchStep(Allocator& allocator) noexcept : nodes(allocator), vertices(allocator) {
    }

    void Clear() noexcept {
        stepCount = 0;
        step = 0;
        best = -1;
        nodes.Clear();
        vertices.Clear();
    }

    // node의 다각형 둘레다. node는 이 객체의 것이어야 한다.
    Span<const Vec3d> VerticesOf(const NavSearchNode& node) const noexcept {
        return vertices.View().Slice(node.firstVertex, node.vertexCount);
    }

    // 탐색 전체의 단계 수다. 두 끝을 투영하지 못했거나 두 끝이 한 다각형이면 0이다.
    uint32 stepCount = 0;
    // 담은 단계다. nodes가 비어 있으면 뜻이 없다.
    uint32 step = 0;
    // 끝에 가장 가까이 간 node의 번호다. 없으면 −1이다. 마지막 단계에서는 FindPath가 내는 통로의
    // 끝이다.
    int32 best = -1;
    // 처음 닿은 차례다.
    Array<NavSearchNode> nodes;
    Array<Vec3d> vertices;
};

} // namespace rocks
