#pragma once

#include <DynamicMesh/MeshIndexPair.h>

namespace rocks {

// DynamicMesh::CollapseEdge의 결과다(UE FEdgeCollapseInfo).
struct MeshEdgeCollapse {
    uint32 keptVertex = InvalidMeshId;
    uint32 removedVertex = InvalidMeshId;
    // 남은 정점의 위치는 keptVertex에서 removedVertex로 t만큼 간 자리다.
    double t = 0.0;
    uint32 removedEdge = InvalidMeshId;
    // 없어진 삼각형이다. 경계 모서리면 둘째가 InvalidMeshId다.
    MeshIndexPair removedTriangles;
    // 없어진 삼각형의 셋째 정점이다. 다른 삼각형이 쓰지 않으면 함께 없어진다
    // (allowBoundaryBridge를 켰을 때만 생긴다).
    MeshIndexPair opposingVertices;
    // keptVertex와 opposingVertices를 잇는 모서리다. 양쪽이 모두 경계였으면 남지 않는다.
    MeshIndexPair keptEdges;
};

} // namespace rocks
