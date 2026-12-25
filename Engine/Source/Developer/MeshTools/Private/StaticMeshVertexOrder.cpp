#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <MeshTools/StaticMeshClusters.h>
#include <MeshTools/StaticMeshVertexOrder.h>

// 정적 메시 LOD의 삼각형·정점 순서(Docs/Design/MeshAnimationAssets 5.7.3절).
namespace rocks {

namespace {

namespace static_mesh_vertex_order {

// 정점 배열 하나를 새 번호로 옮긴다. 채널이 여럿이면 채널마다 정점 수만큼 이어져 있다.
template <class T>
Result<void> MoveVertices(Array<T>& values, Span<const uint32> newIndex, uint32 used,
                          uint32 channels) noexcept {
    if (values.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<T> moved(values.GetAllocator());
    if (auto resized = moved.TryResize(static_cast<usize>(used) * channels); !resized) {
        return resized;
    }

    const usize vertices = newIndex.Size();
    for (uint32 channel = 0; channel < channels; ++channel) {
        for (usize old = 0; old < vertices; ++old) {
            if (newIndex[old] != MeshVertexUnused) {
                moved[static_cast<usize>(channel) * used + newIndex[old]] =
                    values[channel * vertices + old];
            }
        }
    }

    values = Move(moved);
    return Result<void>::Success();
}

void UpdateVertexRange(MeshBuildSection& section, Span<const uint32> indices) noexcept {
    section.minVertex = 0;
    section.maxVertex = 0;
    if (indices.IsEmpty()) {
        return;
    }

    section.minVertex = NumericLimits<uint32>::Max();
    for (const uint32 index : indices) {
        section.minVertex = math::Min(section.minVertex, index);
        section.maxVertex = math::Max(section.maxVertex, index);
    }
}

} // namespace static_mesh_vertex_order

} // namespace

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

    const uint32 count = used.Value();
    const Span<const uint32> order = newIndex.View();
    using static_mesh_vertex_order::MoveVertices;
    if (!MoveVertices(built.positions, order, count, 1) ||
        !MoveVertices(built.normals, order, count, 1) ||
        !MoveVertices(built.tangents, order, count, 1) ||
        !MoveVertices(built.binormalSigns, order, count, 1) ||
        !MoveVertices(built.colors, order, count, 1) ||
        !MoveVertices(built.texCoords, order, count, built.texCoordChannels)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32& index : built.indices) {
        index = newIndex[index];
    }

    for (MeshBuildSection& section : built.sections) {
        static_mesh_vertex_order::UpdateVertexRange(section, sectionIndices(section));
    }

    return Result<void>::Success();
}

} // namespace rocks
