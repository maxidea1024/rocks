#include <MeshReduction/MeshVertexOrder.h>
#include <MeshTools/StaticMeshClusters.h>
#include <MeshTools/StaticMeshVertexOrder.h>

#include "MeshVertexMove.h"

// 정적 메시 LOD의 삼각형·정점 순서(Docs/Design/MeshAnimationAssets 5.7.3절).
namespace rocks {

Result<void> OptimizeStaticMeshOrder(StaticMeshBuildResult& built, Allocator& scratch) noexcept {
    const usize vertices = built.positions.Size();
    if (built.normals.Size() != vertices || built.tangents.Size() != vertices ||
        built.binormalSigns.Size() != vertices ||
        built.texCoords.Size() != vertices * built.texCoordChannels ||
        (!built.colors.IsEmpty() && built.colors.Size() != vertices)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto sectionIndices = [&](const MeshBuildSection& section) noexcept {
        return built.indices.View().Slice(section.firstIndex,
                                          static_cast<usize>(section.triangleCount) * 3);
    };
    for (const MeshBuildSection& section : built.sections) {
        if (static_cast<uint64>(section.firstIndex) +
                static_cast<uint64>(section.triangleCount) * 3 >
            built.indices.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto ordered =
                OptimizeTriangleOrder(sectionIndices(section), static_cast<uint32>(vertices));
            !ordered) {
            return ordered;
        }
    }

    // 묶음 안에서는 앞에서 정한 순서가 남는다. 묶음이 순서를 바꾸므로 정점은 그 뒤에 놓는다.
    if (auto clustered = OrderStaticMeshClusters(built, scratch); !clustered) {
        return clustered;
    }

    Array<uint32> newIndex(scratch);
    if (auto resized = newIndex.TryResize(vertices); !resized) {
        return resized;
    }

    auto used = BuildVertexFetchOrder(built.indices.View(), newIndex.View());
    if (!used) {
        return Result<void>::Failure(used.Error());
    }

    return mesh_vertex_move::MoveMesh(built, newIndex.View(), used.Value());
}

} // namespace rocks
