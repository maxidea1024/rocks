#pragma once

#include <Core/Containers/Array.h>
#include <DynamicMesh/MeshIndexPair.h>

namespace rocks {

// DynamicMesh::Compact의 번호 표다(UE FCompactMaps). 칸 번호가 옛 번호, 값이 새 번호다. 비어 있던
// 번호의 값은 InvalidMeshId다.
struct MeshCompactMap {
    explicit MeshCompactMap(Allocator& allocator) noexcept
        : vertices(allocator), edges(allocator), triangles(allocator) {
    }

    Array<uint32> vertices;
    Array<uint32> edges;
    Array<uint32> triangles;
};

} // namespace rocks
