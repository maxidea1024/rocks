#pragma once

namespace rocks {

// DynamicMesh::MergeVertices의 옵션이다(UE FMergeVerticesOptions).
struct MeshVertexMergeOptions {
    // 경계에 닿지 않는 정점도 떨어진 정점과 합쳐 나비 넥타이를 만든다.
    bool allowInteriorBowties = false;
};

} // namespace rocks
