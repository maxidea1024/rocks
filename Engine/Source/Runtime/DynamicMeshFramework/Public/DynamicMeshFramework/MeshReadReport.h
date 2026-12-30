#pragma once

#include <Base/Types.h>
#include <DynamicMesh/MeshIndexPair.h>

namespace rocks {

// ReadMeshSource가 원본 그대로 담지 못한 것의 수다.
struct MeshReadReport {
    // 같은 정점을 두 번 써서 뺀 삼각형이다.
    uint32 removedTriangles = 0;
    // 이미 두 삼각형이 붙은 모서리를 쓰려 해서 정점을 복제해 붙인 삼각형이다.
    uint32 splitTriangles = 0;
    // 그때 복제한 정점이다. 번호는 원본의 정점 수부터다.
    uint32 duplicatedVertices = 0;
    // 유한하지 않아 고친 값이다. 원본의 요소마다 층 하나에 한 번씩 센다.
    uint32 fixedValues = 0;
    // 다각형 번호를 담은 묶음 층이다. 청하지 않았으면 InvalidMeshId다.
    uint32 polygonLayer = InvalidMeshId;
};

} // namespace rocks
