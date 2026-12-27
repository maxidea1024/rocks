#pragma once

#include <DynamicMesh/MeshIndexPair.h>

namespace rocks {

// DynamicMesh::FlipEdge의 결과다(UE FEdgeFlipInfo).
struct MeshEdgeFlip {
    uint32 edge = InvalidMeshId;
    // 이어져 있던 두 정점이다. triangles[0]이 돌던 차례다.
    MeshIndexPair oldVertices;
    // 이제 이어진 두 정점이다. oldVertices를 잇던 때 triangles의 건너편 정점이다.
    MeshIndexPair newVertices;
    MeshIndexPair triangles;
};

} // namespace rocks
