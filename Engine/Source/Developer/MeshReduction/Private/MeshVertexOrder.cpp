#include <MeshReduction/MeshVertexOrder.h>

#include "MeshReductionRuntime.h"

#include <meshoptimizer.h>

namespace rocks {
namespace {

bool ValidIndexRange(Span<const uint32> indices, usize vertexCount) noexcept {
    for (const uint32 index : indices) {
        if (index >= vertexCount) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> FindSharedPositions(Span<const Vec3> positions, Span<uint32> firstVertex) noexcept {
    if (firstVertex.Size() != positions.Size() || !mesh_reduction::ValidMeshInput(positions, {})) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!positions.IsEmpty()) {
        mesh_reduction::EnsureMeshOptimizerRuntime();
        meshopt_generatePositionRemap(firstVertex.Data(), mesh_reduction::PositionData(positions),
                                      positions.Size(), sizeof(Vec3));
    }

    return Result<void>::Success();
}

Result<void> OptimizeTriangleOrder(Span<uint32> indices, uint32 vertexCount) noexcept {
    if (indices.Size() % 3 != 0 || !ValidIndexRange(indices, vertexCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!indices.IsEmpty()) {
        mesh_reduction::EnsureMeshOptimizerRuntime();
        meshopt_optimizeVertexCache(indices.Data(), indices.Data(), indices.Size(), vertexCount);
    }

    return Result<void>::Success();
}

Result<uint32> BuildVertexFetchOrder(Span<const uint32> indices, Span<uint32> newIndex) noexcept {
    if (!ValidIndexRange(indices, newIndex.Size())) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    // 라이브러리의 같은 함수는 index 수가 3의 배수이기를 바란다. 여기서는 어떤 목록이든 된다.
    for (uint32& index : newIndex) {
        index = MeshVertexUnused;
    }

    uint32 used = 0;
    for (const uint32 index : indices) {
        if (newIndex[index] == MeshVertexUnused) {
            newIndex[index] = used++;
        }
    }

    return Result<uint32>::Success(used);
}

} // namespace rocks
