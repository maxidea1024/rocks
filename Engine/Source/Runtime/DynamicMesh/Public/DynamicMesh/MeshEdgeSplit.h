#pragma once

#include <DynamicMesh/MeshIndexPair.h>

namespace rocks {

// DynamicMesh::SplitEdge의 결과다(UE FEdgeSplitInfo). 옆면마다의 값은 원래 모서리의
// EdgeTriangles 차례다. 경계 모서리면 둘째가 InvalidMeshId다.
struct MeshEdgeSplit {
    // 나눈 모서리다. 나눈 뒤에는 vertices[0]과 newVertex를 잇는다.
    uint32 edge = InvalidMeshId;
    // 나누기 전의 두 정점이다. t는 vertices[0]에서 잰다.
    MeshIndexPair vertices;
    double t = 0.0;
    uint32 newVertex = InvalidMeshId;
    // newVertex와 vertices[1]을 잇는 새 모서리다.
    uint32 newEdge = InvalidMeshId;
    // 두 삼각형과 모서리 건너편 정점이다. 나눈 뒤의 triangles는 vertices[0] 쪽 반이다.
    MeshIndexPair triangles;
    MeshIndexPair opposingVertices;
    // vertices[1] 쪽 반이다.
    MeshIndexPair newTriangles;
    // newVertex와 opposingVertices를 잇는 새 모서리다.
    MeshIndexPair newSpokes;
};

} // namespace rocks
