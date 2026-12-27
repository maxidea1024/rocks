#pragma once

#include <DynamicMesh/MeshEdgeCollapse.h>

namespace rocks {

// DynamicMesh::MergeVertices가 고른 방법이다.
enum class MeshVertexMergeKind : uint8 {
    // 두 정점을 잇는 모서리를 접었다.
    EdgeCollapsed,
    // 두 정점이 함께 아는 정점마다 그리로 가는 두 경계 모서리를 붙였다. 한쪽 모서리가 없어진다.
    EdgesMerged,
    // 떨어진 두 부채꼴이 정점 하나를 나눠 쓴다. 한쪽에 삼각형이 없었던 경우도 이것이다.
    VerticesJoined
};

// DynamicMesh::MergeVertices의 결과다(UE FMergeVerticesInfo).
struct MeshVertexMerge {
    uint32 keptVertex = InvalidMeshId;
    uint32 removedVertex = InvalidMeshId;
    double t = 0.0;
    MeshVertexMergeKind kind = MeshVertexMergeKind::VerticesJoined;
    // kind가 EdgeCollapsed일 때만 채운다.
    MeshEdgeCollapse collapse;
};

} // namespace rocks
