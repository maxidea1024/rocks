#include "MeshVertexMove.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

namespace rocks::mesh_vertex_move {

namespace {

namespace mesh_vertex_move_file {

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

} // namespace mesh_vertex_move_file

} // namespace

Result<void> MoveMesh(StaticMeshBuildResult& mesh, Span<const uint32> newIndex,
                      uint32 used) noexcept {
    if (!MoveValues(mesh.positions, newIndex, used, 1) ||
        !MoveValues(mesh.normals, newIndex, used, 1) ||
        !MoveValues(mesh.tangents, newIndex, used, 1) ||
        !MoveValues(mesh.binormalSigns, newIndex, used, 1) ||
        !MoveValues(mesh.colors, newIndex, used, 1) ||
        !MoveValues(mesh.texCoords, newIndex, used, mesh.texCoordChannels)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32& index : mesh.indices) {
        index = newIndex[index];
    }

    for (MeshBuildSection& section : mesh.sections) {
        mesh_vertex_move_file::UpdateVertexRange(
            section, mesh.indices.View().Slice(section.firstIndex,
                                               static_cast<usize>(section.triangleCount) * 3));
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_vertex_move
