#pragma once

#include <DynamicMesh/MeshIndexPair.h>

namespace rocks {

// DynamicMesh::SplitVertex의 결과다(UE FVertexSplitInfo).
struct MeshVertexSplit {
    uint32 vertex = InvalidMeshId;
    // 고른 삼각형이 이제 쓰는 정점이다. 위치는 vertex와 같다.
    uint32 newVertex = InvalidMeshId;
};

} // namespace rocks
