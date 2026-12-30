#include "BakeSurfaceVertices.h"

namespace rocks::bake_surface {

Result<void> CollectBakeSurfaceVertices(const BakeGridGeometry& geometry, uint32 vertexCount,
                                        Array<uint32>& out) noexcept {
    out.Clear();
    const usize triangles = geometry.indices.Size() / 3;
    if (geometry.firstTriangle > triangles ||
        geometry.triangleCount > triangles - geometry.firstTriangle) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint8> used(out.GetAllocator());
    if (auto sized = used.TryResize(vertexCount); !sized) {
        return sized;
    }

    const usize first = static_cast<usize>(geometry.firstTriangle) * 3;
    const usize count = static_cast<usize>(geometry.triangleCount) * 3;
    for (const uint32 index : geometry.indices.Slice(first, count)) {
        if (index >= vertexCount) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        used[index] = 1;
    }

    for (uint32 vertex = 0; vertex < vertexCount; ++vertex) {
        if (used[vertex] == 0) {
            continue;
        }

        if (auto pushed = out.TryPushBack(vertex); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_surface
