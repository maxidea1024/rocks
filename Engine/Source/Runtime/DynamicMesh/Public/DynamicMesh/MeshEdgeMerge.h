#pragma once

#include <DynamicMesh/MeshIndexPair.h>

namespace rocks {

// DynamicMesh::MergeEdges의 결과다(UE FMergeEdgesInfo). 붙인 뒤 같은 두 정점을 잇게 된 경계
// 모서리도 하나로 합쳐진다. 그렇게 없어진 모서리는 IsEdge로 안다.
struct MeshEdgeMerge {
    uint32 keptEdge = InvalidMeshId;
    uint32 removedEdge = InvalidMeshId;
    // 남은 두 정점이다. keptEdge의 삼각형이 돌던 차례다.
    MeshIndexPair keptVertices;
    // keptVertices로 들어간 정점이다. 처음부터 같은 정점이었으면 InvalidMeshId다.
    MeshIndexPair removedVertices;
    // 남은 정점의 위치는 남는 쪽에서 없어지는 쪽으로 t만큼 간 자리다.
    double t = 0.0;
};

} // namespace rocks
