#pragma once

#include <Core/Math/Vector3.h>
#include <DynamicMesh/MeshIndexPair.h>
#include <DynamicMesh/MeshIndexTriple.h>

namespace rocks {

// DynamicMesh::PokeTriangle의 결과다(UE FPokeTriangleInfo).
struct MeshTrianglePoke {
    // 원래 삼각형이다. 나눈 뒤에는 [vertices[0], vertices[1], newVertex]다.
    uint32 triangle = InvalidMeshId;
    MeshIndexTriple vertices;
    // newVertex의 위치를 정한 세 정점의 무게다. 합은 1이다.
    Vec3d weights;
    uint32 newVertex = InvalidMeshId;
    // [vertices[1], vertices[2], newVertex]와 [vertices[2], vertices[0], newVertex]다.
    MeshIndexPair newTriangles;
    // vertices[i]와 newVertex를 잇는 모서리다.
    MeshIndexTriple newEdges;
};

} // namespace rocks
